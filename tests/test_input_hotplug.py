"""USB hotplug on the ESP32-P4 (Phase E increment 11).

`prg32 esp32p4 input-hotplug` asks a person to unplug a USB device while a
button is held and to plug it back in, and checks what the input trace
cartridge recorded and what the firmware counted. These checks run the
command's steps against a simulated board and person (the release at the
unplug, a release missing or extra, a button let go too early, a device that
comes back different, a failed open, old firmware), and check the firmware's
side: the counters and interface list in /api/input/latency and the guard
for a device unplugged while it is opened. The board run is in
evidence/usb-hotplug-2026-12-06/. See docs/hardware/usb_keyboard_mouse.md#hotplug.
"""

import unittest
from collections import Counter
from pathlib import Path

from prg32 import input_trace as it
from prg32.esp32p4 import input_hotplug as hp

ROOT = Path(__file__).resolve().parents[1]
USB = (ROOT / "components" / "prg32" / "prg32_usb_hid.c").read_text(encoding="utf-8")

PAD = [{"address": 1, "interface": 0, "controller": True, "keyboard": False, "mouse": False}]
A = it.Event(it.EVENT_INPUT, 0, 0x010, 0, 0)
LEFT = it.Event(it.EVENT_INPUT, 0, 0x001, -127, 0)
NONE = it.Event(it.EVENT_INPUT, 0, 0, 0, 0)


def function_body(source: str, signature: str) -> str:
    start = source.index(signature)
    return source[start:source.index("\n}\n", start) + 3]


class Simulation:
    """A board and the person at it, who does what each prompt says."""

    def __init__(self, release_at_unplug=True, extra_at_unplug=False, let_go_early=0,
                 replug=PAD, fail_open=False, old_firmware=False) -> None:
        self.events: list[it.Event] = []
        self.interfaces = list(PAD)
        self.connects = 1
        self.disconnects = 0
        self.failed = 0
        self.release_at_unplug = release_at_unplug
        self.extra_at_unplug = extra_at_unplug
        self.let_go_early = let_go_early
        self.replug = replug
        self.fail_open = fail_open
        self.old_firmware = old_firmware
        self.restarts = 0
        self.prompts: list[str] = []
        self.now = 0.0

    def status(self) -> dict:
        status = {"usb_hid": True, "devices": len(self.interfaces), "connects": self.connects,
                  "disconnects": self.disconnects, "ignored": 0, "failed": self.failed,
                  "interfaces": self.interfaces}
        if self.old_firmware:
            del status["interfaces"]
        return status

    def record(self) -> it.Record:
        return it.Record(len(self.events), list(self.events), it.GameState())

    def restart(self) -> None:
        self.restarts += 1
        self.events = []

    def say(self, text: str) -> None:
        self.prompts.append(text)
        if "hold a button" in text:
            self.events.append(LEFT)
        elif "unplug the device" in text:
            if self.let_go_early:
                self.let_go_early -= 1
                self.events.append(NONE)
                return
            self.interfaces = []
            self.disconnects += 1
            if self.extra_at_unplug:
                self.events.append(A)
            if self.release_at_unplug:
                self.events.append(NONE)
        elif "plug the device back in" in text:
            self.interfaces = list(self.replug)
            self.connects += 1
            if self.fail_open:
                self.failed += 1
        elif "press a button and release it" in text:
            self.events += [A, NONE]

    def board(self) -> hp.Board:
        def sleep(seconds: float) -> None:
            self.now += seconds

        return hp.Board(status=self.status, record=self.record, restart=self.restart,
                        say=self.say, step_seconds=5.0, poll=0.1, sleep=sleep,
                        clock=lambda: self.now)


class CheckTests(unittest.TestCase):
    def test_three_cycles_pass(self) -> None:
        sim = Simulation()
        summary = hp.run_check(sim.board(), 3)
        self.assertEqual(summary["cycles"], 3)
        self.assertEqual(summary["disconnects"], 3)
        self.assertEqual(summary["connects"], 3)
        self.assertEqual(summary["failed"], 0)
        self.assertEqual(summary["interfaces"], {"controller": 1})
        self.assertEqual(sim.restarts, 3)  # the cartridge starts again every cycle
        self.assertIn("released at the unplug", "\n".join(sim.prompts))

    def test_a_mouse_nudge_is_not_a_press(self) -> None:
        # The board's first run: mouse movement came and went on its own and
        # was taken for a key let go before the unplug.
        sim = Simulation()
        board = sim.board()
        sim.events = [it.Event(it.EVENT_INPUT, 0, 0x005, -127, -84), NONE]
        self.assertIsNone(hp.steady_press(board))
        sim.events.append(LEFT)
        self.assertIsNone(hp.steady_press(board))  # just pressed
        sim.now += 0.5
        self.assertIsNone(hp.steady_press(board))
        sim.now += 0.6
        self.assertEqual(hp.steady_press(board)[-1], LEFT)
        sim.events.append(NONE)
        self.assertIsNone(hp.steady_press(board))

    def test_no_release_at_unplug_fails(self) -> None:
        with self.assertRaisesRegex(hp.HotplugError, "no release recorded"):
            hp.run_check(Simulation(release_at_unplug=False).board(), 1)

    def test_extra_change_at_unplug_fails(self) -> None:
        with self.assertRaisesRegex(hp.HotplugError, "expected the release only"):
            hp.run_check(Simulation(extra_at_unplug=True).board(), 1)

    def test_let_go_too_early_repeats_the_cycle(self) -> None:
        sim = Simulation(let_go_early=1)
        summary = hp.run_check(sim.board(), 2)
        self.assertEqual((summary["cycles"], summary["repeated"]), (2, 1))
        self.assertIn("starts again", "\n".join(sim.prompts))

    def test_a_different_device_back_times_out(self) -> None:
        mouse = [{"address": 2, "interface": 0, "controller": False, "keyboard": False,
                  "mouse": True}]
        with self.assertRaisesRegex(hp.HotplugError, "same interfaces to open again"):
            hp.run_check(Simulation(replug=mouse).board(), 1)

    def test_new_usb_address_is_the_same_device(self) -> None:
        moved = [dict(PAD[0], address=5)]
        self.assertEqual(hp.run_check(Simulation(replug=moved).board(), 1)["cycles"], 1)

    def test_failed_open_fails(self) -> None:
        with self.assertRaisesRegex(hp.HotplugError, "open or start failure"):
            hp.run_check(Simulation(fail_open=True).board(), 1)

    def test_old_firmware_is_named(self) -> None:
        with self.assertRaisesRegex(hp.HotplugError, "before Phase E increment 11"):
            hp.run_check(Simulation(old_firmware=True).board(), 1)

    def test_too_many_events(self) -> None:
        sim = Simulation()
        sim.events = [LEFT, NONE] * 65
        with self.assertRaisesRegex(hp.HotplugError, "do not move a mouse"):
            sim.board().events()

    def test_a_full_record_restarts_while_waiting_for_the_press(self) -> None:
        sim = Simulation()
        sim.events = [LEFT, NONE] * 65
        self.assertIsNone(hp.steady_press(sim.board()))
        self.assertEqual((sim.restarts, sim.events), (1, []))

    def test_interface_kinds(self) -> None:
        receiver = {"interfaces": [
            {"address": 1, "interface": 0, "controller": False, "keyboard": True, "mouse": False},
            {"address": 1, "interface": 1, "controller": False, "keyboard": True, "mouse": True},
            {"address": 1, "interface": 2, "controller": False, "keyboard": False, "mouse": True}]}
        self.assertEqual(hp.interface_kinds(receiver),
                         Counter({"keyboard": 1, "keyboard+mouse": 1, "mouse": 1}))


class FirmwareTests(unittest.TestCase):
    def test_counters_and_interfaces_are_served(self) -> None:
        body = function_body(USB, "char *prg32_usb_hid_latency_json(void)")
        for name in ("connects", "disconnects", "ignored", "failed", "interfaces"):
            self.assertIn(f'"{name}"', body, name)
        for name in ("address", "interface", "controller", "keyboard", "mouse"):
            self.assertIn(f'"{name}"', body, name)

    def test_disconnect_releases_and_counts(self) -> None:
        body = function_body(USB, "static void interface_event(")
        case = body[body.index("case HID_HOST_INTERFACE_EVENT_DISCONNECTED:"):]
        case = case[:case.index("break;")]
        self.assertLess(case.index("clear_slot(slot);"), case.index("g_timing.disconnects++;"))

    def test_open_leaves_a_slot_cleared_by_an_unplug(self) -> None:
        body = function_body(USB, "static void open_device(hid_host_device_handle_t handle)")
        # The handle is the slot's before the open, so a disconnection finds it.
        self.assertLess(body.index("slot->handle = handle;"), body.index("hid_host_device_open("))
        self.assertIn("if (!slot_owns(slot, handle)) {", body)
        # Started only while the slot still holds this interface.
        self.assertIn("if (!slot->in_use || slot->handle != handle) {", body)
        self.assertLess(body.index("if (!slot->in_use || slot->handle != handle) {"),
                        body.index("slot->started = 1;"))
        # Never closed twice: failures go through give_up_slot.
        self.assertEqual(body.count("hid_host_device_close("), 0)
        self.assertIn("slot_owns(slot, handle)", function_body(USB, "static void give_up_slot("))

    def test_transfer_error_releases_and_restarts(self) -> None:
        # usb_host_hid does not resubmit the IN transfer after an error: the
        # firmware releases the interface's input and restarts it, a bounded
        # number of times, from usb_hid_task (never on the driver's task).
        self.assertIn('"transfer_errors"', function_body(USB, "char *prg32_usb_hid_latency_json(void)"))
        self.assertIn('"restarts"', function_body(USB, "char *prg32_usb_hid_latency_json(void)"))
        self.assertIn('"lost_events"', function_body(USB, "char *prg32_usb_hid_latency_json(void)"))
        body = function_body(USB, "static void interface_event(")
        case = body[body.index("case HID_HOST_INTERFACE_EVENT_TRANSFER_ERROR:"):]
        case = case[:case.index("break;")]
        self.assertLess(case.index("release_input_locked(slot);"), case.index("post_message(&message);"))
        self.assertIn("USB_HID_MSG_RESTART", case)
        self.assertNotIn("hid_host_device_start(", case)
        restart = function_body(USB, "static void restart_device(")
        self.assertIn("PRG32_USB_HID_MAX_RESTARTS", restart)
        self.assertLess(restart.index("hid_host_device_stop(handle)"),
                        restart.index("hid_host_device_start(handle)"))
        self.assertIn("give_up_slot(slot, handle);", restart)
        self.assertEqual(restart.count("hid_host_device_close("), 0)
        # A good report ends a run of restarts.
        report = body[body.index("case HID_HOST_INTERFACE_EVENT_INPUT_REPORT:"):]
        report = report[:report.index("case HID_HOST_INTERFACE_EVENT_DISCONNECTED:")]
        self.assertIn("slot->restarts_in_row = 0;", report)
        # The release lets go of buttons, keys, axes and mouse buttons.
        release = function_body(USB, "static void release_input_locked(")
        for field in ("slot->state", "slot->keyboard_buttons", "slot->mouse_state"):
            self.assertIn(field, release)

    def test_stub_build_has_no_usb_hid(self) -> None:
        stub = USB[USB.index("#else /* !CONFIG_PRG32_USB_HID"):]
        self.assertIn('{\\"usb_hid\\":false}', stub)


if __name__ == "__main__":
    unittest.main()
