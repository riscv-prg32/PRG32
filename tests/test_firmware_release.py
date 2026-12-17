"""Tests for the firmware release packager and the stand-alone flasher.

No network and no board: the packager runs on a fake ESP-IDF build directory,
and the flasher reads the manifest it produced from a local directory.
"""

import importlib.util
import io
import json
import sys
import tempfile
import unittest
from contextlib import redirect_stdout
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def load_tool(name):
    spec = importlib.util.spec_from_file_location(name, ROOT / "tools" / f"{name}.py")
    module = importlib.util.module_from_spec(spec)
    sys.modules[name] = module
    spec.loader.exec_module(module)
    return module


release = load_tool("prg32_firmware_release")
flasher = load_tool("prg32_flash_release")


# What ESP-IDF 5.4 and 5.5.6 write in flasher_args.json for each chip (checked
# on the pcb1 and p4devkit1_ili9341 builds): the ESP32-P4 bootloader sits at
# 0x2000 and the DEV-KIT has 16 MB of flash.
CHIP_FLASH = {
    "esp32c6": ({"flash_mode": "dio", "flash_size": "4MB", "flash_freq": "80m"}, "0x0"),
    "esp32p4": ({"flash_mode": "dio", "flash_size": "16MB", "flash_freq": "80m"}, "0x2000"),
}


def fake_build(directory: Path, version: str, app_bytes: bytes, chip: str = "esp32c6") -> None:
    flash, boot_offset = CHIP_FLASH[chip]
    (directory / "bootloader").mkdir(parents=True)
    (directory / "partition_table").mkdir()
    (directory / "bootloader" / "bootloader.bin").write_bytes(b"boot")
    (directory / "partition_table" / "partition-table.bin").write_bytes(b"table")
    (directory / "PRG32.bin").write_bytes(app_bytes)
    (directory / "flasher_args.json").write_text(json.dumps({
        "flash_settings": flash,
        "bootloader": {"offset": boot_offset, "file": "bootloader/bootloader.bin"},
        "app": {"offset": "0x10000", "file": "PRG32.bin"},
        "partition-table": {"offset": "0x8000", "file": "partition_table/partition-table.bin"},
        "extra_esptool_args": {"chip": chip},
    }))
    (directory / "project_description.json").write_text(json.dumps({"project_version": version}))


class FirmwareReleaseTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = Path(self.tmp.name)
        self.out = self.root / "assets"
        self.lock = self.root / "dependencies.lock"
        self.lock.write_text("target: esp32p4\n")
        with redirect_stdout(io.StringIO()):
            for profile, chip in (("prg32_breadboard1_esp32c6devkit_ili9341_max98357a", "esp32c6"), ("prg32_pcb1_esp32c6devkit_ili9341_max98357a", "esp32c6"),
                                  ("waveshare_none_esp32p4devkit_ili9341_es8311", "esp32p4")):
                build = self.root / f"build-{profile}"
                fake_build(build, "v9.9.9", f"app-{profile}".encode(), chip)
                extra = ["--dependencies-lock", str(self.lock)] if chip == "esp32p4" else []
                release.main(["package", "--build-dir", str(build), "--profile", profile,
                              "--version", "v9.9.9", "--out-dir", str(self.out), *extra])
            release.main(["manifest", "--out-dir", str(self.out), "--commit", "abc123",
                          "--esp-idf", "v5.5.6",
                          "--abi-header", str(ROOT / "components/prg32/include/prg32_abi_hash.h")])
        self.manifest = json.loads((self.out / release.MANIFEST_NAME).read_text())
        self.manifest_1_1 = json.loads((self.out / release.MANIFEST_1_1_NAME).read_text())

    def tearDown(self):
        self.tmp.cleanup()

    def test_manifest_lists_every_profile_with_three_parts_in_offset_order(self):
        self.assertEqual(self.manifest["format"], "prg32-firmware-release-1.0")
        self.assertEqual([p["name"] for p in self.manifest["profiles"]], ["prg32_breadboard1_esp32c6devkit_ili9341_max98357a", "prg32_pcb1_esp32c6devkit_ili9341_max98357a"])
        for profile in self.manifest["profiles"]:
            self.assertEqual([part["offset"] for part in profile["parts"]], ["0x0", "0x8000", "0x10000"])
        self.assertIn("warning", self.manifest["profiles"][1])
        self.assertEqual(self.manifest["abi"]["major"], 1)
        self.assertTrue(self.manifest["abi"]["hash"].startswith("0x"))

    def test_format_1_0_manifest_keeps_only_the_esp32c6_profiles(self):
        # Hosts written for 1.0 (older flashers, the web flashers) must never
        # be offered a chip they cannot flash.
        self.assertEqual(self.manifest["chip"], "esp32c6")
        self.assertEqual(self.manifest["flash"]["flash_size"], "4MB")
        for profile in self.manifest["profiles"]:
            self.assertNotIn("chip", profile)
            self.assertNotIn("note", profile)

    def test_format_1_1_manifest_lists_every_profile_with_its_chip_and_flash(self):
        m = self.manifest_1_1
        self.assertEqual(m["format"], "prg32-firmware-release-1.1")
        self.assertEqual(m["chips"], ["esp32c6", "esp32p4"])
        self.assertEqual(m["version"], self.manifest["version"])
        self.assertEqual(m["abi"], self.manifest["abi"])
        by_name = {p["name"]: p for p in m["profiles"]}
        self.assertEqual(sorted(by_name), ["prg32_breadboard1_esp32c6devkit_ili9341_max98357a", "prg32_pcb1_esp32c6devkit_ili9341_max98357a", "waveshare_none_esp32p4devkit_ili9341_es8311"])
        p4 = by_name["waveshare_none_esp32p4devkit_ili9341_es8311"]
        self.assertEqual(p4["chip"], "esp32p4")
        self.assertEqual(p4["flash"]["flash_size"], "16MB")
        self.assertEqual([part["offset"] for part in p4["parts"]], ["0x2000", "0x8000", "0x10000"])
        self.assertIn("--port", p4["note"])
        self.assertTrue(p4["parts"][0]["file"].startswith("prg32-firmware-v9.9.9-esp32p4-waveshare_none_esp32p4devkit_ili9341_es8311-"))
        self.assertEqual(by_name["prg32_pcb1_esp32c6devkit_ili9341_max98357a"]["chip"], "esp32c6")
        self.assertIn("warning", by_name["prg32_pcb1_esp32c6devkit_ili9341_max98357a"])

    def test_the_esp32p4_dependencies_lock_is_published(self):
        name = "prg32-firmware-v9.9.9-esp32p4-waveshare_none_esp32p4devkit_ili9341_es8311-dependencies.lock"
        self.assertEqual((self.out / name).read_text(), "target: esp32p4\n")

    def test_manifest_refuses_a_release_without_esp32c6(self):
        out = self.root / "p4-only"
        build = self.root / "build-p4-only"
        fake_build(build, "v9.9.9", b"app", "esp32p4")
        with redirect_stdout(io.StringIO()):
            release.main(["package", "--build-dir", str(build), "--profile", "waveshare_none_esp32p4devkit_ili9341_es8311",
                          "--version", "v9.9.9", "--out-dir", str(out)])
        with self.assertRaises(SystemExit):
            release.main(["manifest", "--out-dir", str(out),
                          "--abi-header", str(ROOT / "components/prg32/include/prg32_abi_hash.h")])

    def test_nvs_and_cartridge_slots_are_never_written(self):
        self.assertIn("nvs", self.manifest["preserves"])
        self.assertIn("cart7", self.manifest["preserves"])
        self.assertEqual(self.manifest_1_1["preserves"], self.manifest["preserves"])
        for profile in self.manifest["profiles"] + self.manifest_1_1["profiles"]:
            for part in profile["parts"]:
                # NVS starts at 0x9000: no part may begin inside 0x9000..0xffff.
                self.assertFalse(0x9000 <= int(part["offset"], 0) < 0x10000)

    def test_checksums_cover_every_asset(self):
        names = {line.split()[1] for line in (self.out / "SHA256SUMS").read_text().splitlines()}
        self.assertIn(release.MANIFEST_NAME, names)
        self.assertIn(release.MANIFEST_1_1_NAME, names)
        # two manifests, three parts for each of three profiles, the P4 lock
        self.assertEqual(len(names), 2 + 3 * 3 + 1)
        self.assertFalse(list(self.out.glob("profile-*.json")))

    def test_package_refuses_a_dirty_or_wrong_version(self):
        build = self.root / "build-dirty"
        fake_build(build, "v9.9.9-dirty", b"app")
        with self.assertRaises(SystemExit):
            release.main(["package", "--build-dir", str(build), "--profile", "prg32_breadboard2_esp32c6devkit_ili9341_max98357a",
                          "--version", "v9.9.9", "--out-dir", str(self.root / "other")])

    def test_flasher_accepts_the_manifest_and_verifies_parts(self):
        flasher.validate_manifest(self.manifest)
        profile = flasher.select_profile(self.manifest, "breadboard1")
        cache = self.root / "cache"
        paths = [flasher.fetch_part(part, str(self.out), cache) for part in profile["parts"]]
        self.assertTrue(all(path.exists() for path in paths))

        broken = dict(profile["parts"][2], sha256="0" * 64)
        with self.assertRaises(flasher.FlashError):
            flasher.fetch_part(broken, str(self.out), cache)

    def test_flasher_finds_a_profile_by_its_id_and_former_names(self):
        # Releases up to v1.9.x name it p4devkit1, later ones p4devkit1_ili9341,
        # and releases since 2026-12-17 the ID waveshare_none_esp32p4devkit_ili9341_es8311.
        for name in ("p4devkit1", "p4devkit1_ili9341", "waveshare_none_esp32p4devkit_ili9341_es8311"):
            self.assertEqual(flasher.select_profile(self.manifest_1_1, name)["name"], "waveshare_none_esp32p4devkit_ili9341_es8311")
        self.assertEqual(flasher.select_profile(self.manifest_1_1, "pcb1")["name"], "prg32_pcb1_esp32c6devkit_ili9341_max98357a")
        for old_name in ("p4devkit1", "p4devkit1_ili9341"):
            old_manifest = json.loads(json.dumps(self.manifest_1_1))
            for profile in old_manifest["profiles"]:
                if profile["name"] == "waveshare_none_esp32p4devkit_ili9341_es8311":
                    profile["name"] = old_name
            old = flasher.select_profile(old_manifest, "waveshare_none_esp32p4devkit_ili9341_es8311")
            self.assertEqual(old["name"], old_name)
        with self.assertRaises(flasher.FlashError):
            flasher.select_profile(self.manifest_1_1, "p4devkit2")

    def test_flasher_accepts_the_1_1_manifest_and_flashes_the_p4_as_esp32p4(self):
        flasher.validate_manifest(self.manifest_1_1)
        profile = flasher.select_profile(self.manifest_1_1, "p4devkit1_ili9341")
        files = [(part["offset"], Path(part["file"])) for part in profile["parts"]]
        command = flasher.esptool_command("python", "/dev/cu.usbmodem1", 460800, self.manifest_1_1, files, profile)
        self.assertEqual(command[command.index("--chip") + 1], "esp32p4")
        self.assertEqual(command[command.index("--flash_size") + 1], "16MB")
        self.assertEqual(command[-6], "0x2000")
        c6 = flasher.select_profile(self.manifest_1_1, "breadboard1")
        command = flasher.esptool_command("python", "/dev/ttyACM0", 460800, self.manifest_1_1, [], c6)
        self.assertEqual(command[command.index("--chip") + 1], "esp32c6")
        self.assertEqual(command[command.index("--flash_size") + 1], "4MB")

    def test_flasher_rejects_a_1_1_profile_of_an_unknown_chip(self):
        broken = json.loads(json.dumps(self.manifest_1_1))
        broken["profiles"][0]["chip"] = "esp32s3"
        with self.assertRaises(flasher.FlashError):
            flasher.validate_manifest(broken)

    def test_the_p4_port_must_be_given(self):
        original = flasher.list_serial_ports
        flasher.list_serial_ports = lambda python: [["/dev/cu.usbmodem5A1", 0x1A86, 0x55D3]]
        try:
            with self.assertRaises(flasher.FlashError) as caught:
                flasher.find_board_port("python", "esp32p4")
            self.assertIn("--port", str(caught.exception))
            self.assertIn("/dev/cu.usbmodem5A1", str(caught.exception))
        finally:
            flasher.list_serial_ports = original

    def test_dry_run_of_the_p4_from_the_1_1_manifest(self):
        output = io.StringIO()
        with redirect_stdout(output):
            code = flasher.main(["--manifest", str(self.out / release.MANIFEST_1_1_NAME), "--profile",
                                 "p4devkit1_ili9341", "--port", "/dev/cu.usbmodem1", "--dry-run",
                                 "--cache-dir", str(self.root / "cache")])
        self.assertEqual(code, 0)
        text = output.getvalue()
        self.assertIn("--chip esp32p4", text)
        self.assertIn("NOTE:", text)

    def test_releases_prefer_the_1_1_manifest(self):
        both = {"assets": {release.MANIFEST_NAME: "u/old.json", release.MANIFEST_1_1_NAME: "u/new.json"}}
        old = {"assets": {release.MANIFEST_NAME: "u/old.json"}}
        self.assertEqual(flasher.manifest_url_of(both), "u/new.json")
        self.assertEqual(flasher.manifest_url_of(old), "u/old.json")

    def test_flasher_rejects_unknown_formats_and_profiles(self):
        with self.assertRaises(flasher.FlashError):
            flasher.validate_manifest(dict(self.manifest, format="prg32-firmware-release-2.0"))
        with self.assertRaises(flasher.FlashError):
            flasher.select_profile(self.manifest, "breadboard9")

    def test_esptool_command_writes_each_part_at_its_offset(self):
        files = [("0x0", Path("b.bin")), ("0x8000", Path("t.bin")), ("0x10000", Path("a.bin"))]
        command = flasher.esptool_command("python", "/dev/ttyACM0", 460800, self.manifest, files)
        self.assertEqual(command[:3], ["python", "-m", "esptool"])
        self.assertIn("write_flash", command)
        self.assertNotIn("erase_flash", command)
        self.assertEqual(command[-6:], ["0x0", "b.bin", "0x8000", "t.bin", "0x10000", "a.bin"])

    def test_dry_run_from_a_local_manifest_needs_no_network(self):
        output = io.StringIO()
        with redirect_stdout(output):
            code = flasher.main(["--manifest", str(self.out / release.MANIFEST_NAME), "--profile",
                                 "breadboard1", "--port", "/dev/ttyACM0", "--dry-run",
                                 "--cache-dir", str(self.root / "cache")])
        self.assertEqual(code, 0)
        self.assertIn("write_flash", output.getvalue())

    def test_select_release_picks_newest_or_named_tag(self):
        releases = [{"tag": "v2.0.0"}, {"tag": "v1.8.0"}]
        self.assertEqual(flasher.select_release(releases, None)["tag"], "v2.0.0")
        self.assertEqual(flasher.select_release(releases, "v1.8.0")["tag"], "v1.8.0")
        with self.assertRaises(flasher.FlashError):
            flasher.select_release(releases, "v0.0.1")



# Pin profiles the release does not carry yet; CI still builds the ESP32-P4
# ones. The DEV-KIT's LT8912B profiles are contributed and have no board test
# (docs/usage/esp32p4.md#support-status), no UDA1334A firmware has been heard
# on a board (evidence/uda1334-2026-12-16/checks.txt), and the MAYpad32
# profile was not checked on a MAYpad32 (docs/hardware/profiles/maypad32.md).
UNRELEASED_PROFILES = {
    "waveshare_none_esp32p4devkit_lt8912b_es8311",
    "waveshare_none_esp32p4devkit_lt8912b_uda1334a",
    "waveshare_none_esp32p4devkit_ili9341_uda1334a",
    "prg32_breadboard1_esp32c6devkit_ili9341_uda1334a",
    "prg32_breadboard2_esp32c6devkit_ili9341_uda1334a",
    "prg32_pcb1_esp32c6devkit_ili9341_uda1334a",
    "prg32_pad_esp32c6devkit_ili9341_uda1334a",
    "may_maypad32_esp32c6devkit_ili9341_max98357a",
}


class WorkflowProfileTests(unittest.TestCase):
    """The release matrix and CI follow the pin profiles in profiles/."""

    def setUp(self):
        self.profiles = sorted(path.name.removeprefix("sdkconfig.pins.")
                               for path in (ROOT / "profiles").glob("sdkconfig.pins.*"))
        workflows = ROOT / ".github" / "workflows"
        self.release_yml = (workflows / "release.yml").read_text()
        self.ci_yml = (workflows / "ci.yml").read_text()

    def release_matrix(self):
        import re
        return re.findall(r"\{ target: (\w+), profile: ([\w-]+) \}", self.release_yml)

    def test_release_matrix_lists_every_released_profile_once_for_its_chip(self):
        sys.path.insert(0, str(ROOT))
        from prg32.utilities.pin_profiles import pin_profile_target
        matrix = self.release_matrix()
        names = [profile for _, profile in matrix]
        self.assertEqual(len(names), len(set(names)))
        self.assertEqual(sorted(names), sorted(set(self.profiles) - UNRELEASED_PROFILES))
        for target, profile in matrix:
            self.assertEqual(target, pin_profile_target(profile), profile)

    def test_every_released_profile_has_a_description(self):
        for target, profile in self.release_matrix():
            self.assertIn(profile, release.PROFILE_DESCRIPTIONS)
            if target == "esp32p4":
                self.assertIn(profile, release.PROFILE_NOTES)
        # Every profile, released or not, has one for the flasher's list.
        self.assertEqual(sorted(release.PROFILE_DESCRIPTIONS), self.profiles)

    def test_ci_builds_every_esp32p4_profile(self):
        sys.path.insert(0, str(ROOT))
        from prg32.utilities.pin_profiles import pin_profile_target
        for profile in self.profiles:
            if pin_profile_target(profile) == "esp32p4":
                self.assertIn(profile, self.ci_yml)


if __name__ == "__main__":
    unittest.main()
