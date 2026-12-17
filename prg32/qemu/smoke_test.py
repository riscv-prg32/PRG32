#!/usr/bin/env python3
"""QEMU smoke test: build the firmware, boot it, and talk to it.

The test needs no terminal, so it also runs from scripts and agent shells.
QEMU is started directly (not through ``idf.py qemu monitor``, whose monitor
refuses to start without a terminal) with an SDL display, because the virtual
display blocks the firmware when no display backend runs. The test then checks
that the firmware answers HELLO on the device protocol, runs a cartridge
uploaded through it, and keeps running that cartridge's frames. Every failed
step stops the test with exit code 1.

`--chip esp32c6` runs the same test on the ESP32-C6 machine, which needs the
patched QEMU named by $PRG32_QEMU (docs/usage/qemu.md). `prg32 test` runs the
default ESP32-C3 machine. The test refuses an Espressif QEMU release older than
esp-develop-9.2.2-20260417, which drops interrupts (prg32/qemu/qemu_release.py).
"""
import argparse
import socket
import subprocess
import sys
import time
from pathlib import Path

# The script is started as a file, so make the repository importable.
ROOT = Path(__file__).resolve().parents[2]
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))

from prg32.utilities.logging import log_ok, step, die
from prg32.utilities.env_variables import QEMU_DEFAULT_CHIP, QEMU_TARGETS, qemu_binary, qemu_target
from prg32.utilities.environment_check import enable_ccache
from prg32.usb_protocol import ProtocolClient, open_stream, hello, key_press, upload_cartridge
from prg32.qemu.launch_qemu import qemu_machine_args
from prg32.qemu import qemu_release

CARTRIDGE_SLOT = "cart0"
PROTOCOL_HOST = "127.0.0.1"
PROTOCOL_PORT = 5555
BOOT_TIMEOUT_S = 60.0

# The machine under test and its files; select_chip() changes them.
TARGET = qemu_target(QEMU_DEFAULT_CHIP)
CARTRIDGE = f"{TARGET['build_dir']}/pong.prg32"
QEMU_LOG = f"{TARGET['build_dir']}/smoke_qemu.log"


def select_chip(chip):
    """Test the QEMU machine of chip, with the files of its own build."""
    global TARGET, CARTRIDGE, QEMU_LOG
    TARGET = qemu_target(chip)
    CARTRIDGE = f"{TARGET['build_dir']}/pong.prg32"
    QEMU_LOG = f"{TARGET['build_dir']}/smoke_qemu.log"


def require_cmd(cmd, hint):
    from shutil import which
    if not which(cmd):
        die(f"{cmd} not found. {hint}")


def run_step(name, *cmd):
    """Run one command; a failure stops the whole smoke test."""
    try:
        subprocess.check_call(list(cmd))
    except (subprocess.CalledProcessError, FileNotFoundError) as exc:
        die(f"{name} failed: {exc}")
    log_ok(name)


def protocol_port_is_free():
    """Return True when nothing is listening on the device protocol port."""
    try:
        with socket.create_connection((PROTOCOL_HOST, PROTOCOL_PORT), timeout=0.5):
            return False
    except OSError:
        return True


def start_qemu():
    """Start QEMU without a monitor, its log written to QEMU_LOG."""
    cmd = [
        qemu_binary(),
        *qemu_machine_args(TARGET["chip"], TARGET["image"], TARGET["efuse"]),
        "-nic", "user,model=open_eth",
        "-display", "sdl",
        "-monitor", "none",
        "-serial", f"tcp:{PROTOCOL_HOST}:{PROTOCOL_PORT},server=on,wait=off,nodelay=on",
    ]
    log_file = open(QEMU_LOG, "wb")
    return subprocess.Popen(cmd, stdin=subprocess.DEVNULL, stdout=log_file, stderr=subprocess.STDOUT)


def stop_qemu(process):
    if process.poll() is None:
        process.terminate()
        try:
            process.wait(timeout=5)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait()


def wait_for_hello(process):
    """Connect to the device protocol and return the first HELLO reply.

    The firmware answers only once it has booted, so connection and HELLO are
    retried until BOOT_TIMEOUT_S has passed.
    """
    deadline = time.monotonic() + BOOT_TIMEOUT_S
    last_error = "no answer"
    while time.monotonic() < deadline:
        if process.poll() is not None:
            die(f"QEMU exited with code {process.returncode} during boot; see {QEMU_LOG}")
        client = None
        try:
            client = ProtocolClient(open_stream(f"socket://{PROTOCOL_HOST}:{PROTOCOL_PORT}", 115200, 2.0), timeout=3.0)
            return client, hello(client)
        except (OSError, SystemExit) as exc:
            last_error = str(exc)
            if client is not None:
                client.close()
            time.sleep(1.0)
    die(f"firmware did not answer HELLO within {BOOT_TIMEOUT_S:.0f} s ({last_error}); see {QEMU_LOG}")


def check_frames_advance(client):
    """Check that the cartridge's frames run, not only the protocol task.

    The device answers HELLO and uploads from its own task, so those replies
    come back even when the main loop is stuck. A remote key is released only
    after two controller reads, which the main loop makes once per frame: if
    LEFT is still down a second later, no frame ran. This QEMU has no audio
    port, the case that froze every cartridge in firmware c53c491.
    """
    key_press(client, ["LEFT"], 50)
    time.sleep(1.0)
    reply = key_press(client, ["RIGHT"], 50)
    if "LEFT" in reply.get("active", []):
        die(f"the cartridge's frames do not advance: LEFT was never read ({reply}); see {QEMU_LOG}")
    log_ok("qemu-frames-advance")


def check_running_firmware():
    """Boot QEMU, check HELLO, run the demo cartridge over the protocol."""
    if not protocol_port_is_free():
        die(f"port {PROTOCOL_PORT} is already in use; close the running QEMU first")
    process = start_qemu()
    client = None
    try:
        client, info = wait_for_hello(process)
        if info.get("protocol") != "prg32-io-1.0":
            die(f"unexpected protocol in HELLO: {info.get('protocol')!r}")
        if info.get("target") != TARGET["chip"]:
            die(f"HELLO reports target {info.get('target')!r}, expected {TARGET['chip']!r}")
        # The profile the firmware was built for (HELLO `profile`, 2026-12-17).
        if info.get("profile") != "qemu":
            die(f"HELLO reports profile {info.get('profile')!r}, expected 'qemu'")
        log_ok(f"qemu-hello (target {info.get('target')}, firmware {info.get('firmware')}, "
               f"profile {info.get('profile')})")

        data = Path(CARTRIDGE).read_bytes()
        reply = upload_cartridge(client, CARTRIDGE, data, CARTRIDGE_SLOT, "run")
        if not reply.get("running"):
            die(f"uploaded cartridge is not running: {reply}")
        time.sleep(2.0)
        if process.poll() is not None:
            die(f"QEMU exited with code {process.returncode} while the cartridge ran; see {QEMU_LOG}")
        log_ok(f"qemu-upload-run ({reply.get('name')} in {reply.get('slot')})")
        check_frames_advance(client)
    finally:
        if client is not None:
            client.close()
        stop_qemu(process)


def main(argv=None):
    import os
    parser = argparse.ArgumentParser(description="PRG32 QEMU smoke test")
    parser.add_argument("--chip", choices=list(QEMU_TARGETS), default=QEMU_DEFAULT_CHIP,
                        help="QEMU machine to test (default: esp32c3)")
    chip = parser.parse_args(argv).chip
    select_chip(chip)
    os.chdir(ROOT)
    enable_ccache()
    require_cmd("idf.py", "Run: . $HOME/esp-idf/export.sh")
    require_cmd(qemu_binary(), "Install the ESP-IDF QEMU tools: python $IDF_PATH/tools/idf_tools.py install qemu-riscv32"
                if chip == QEMU_DEFAULT_CHIP else
                "Set PRG32_QEMU to a QEMU built with tools/qemu/ (docs/usage/qemu.md)")
    # A QEMU that drops interrupts fails this test at random; say so up front.
    issue = qemu_release.problem(qemu_binary())
    if issue:
        die(issue)
    run_step("doctor", sys.executable, "-m", "prg32", "doctor")

    # The same build as `prg32 qemu build`: the full defaults (including the
    # cartridge partition table), a fresh flash image and the eFuse file.
    run_step("build-firmware", sys.executable, "-m", "prg32", "qemu", "build", "--chip", chip)
    if not Path(TARGET["elf"]).exists():
        die(f"build-firmware (missing {TARGET['elf']})")
    log_ok("firmware-artifact")

    run_step("build-demo-cartridge", sys.executable, "-m", "prg32", "cartridge", "build", "examples/games/pong/graphics/game.S", "--portable", "--entry-prefix", "pong_graphics", "--name", "pong", "--out", CARTRIDGE)
    if not Path(CARTRIDGE).exists():
        die(f"build-demo-cartridge (missing {CARTRIDGE})")
    log_ok("cartridge-artifact")

    run_step("stage-cartridge-qemu", sys.executable, "-m", "prg32", "qemu", "upload", CARTRIDGE, "--flash", TARGET["image"])

    step("Booting QEMU and checking the device protocol")
    check_running_firmware()
    log_ok("smoke-test-complete")
    print("=== SMOKE TEST PASSED ===")


if __name__ == "__main__":
    main()
