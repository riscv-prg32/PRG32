"""Audio output gaps while the save store compacts (Phase F increment 4).

The firmware's audio task measures the time between two buffers handed to
I2S (output_gap_max_us, output_starved, output_starved_us in
prg32_audio_stats_t and /api/runtime), and the store erases a bank one erase
unit at a time. `save-audio` reads those counters around save writes and
compactions. These checks cover:

* the test against a model board whose audio runs dry during compactions
  (fails, naming the compactions), during every write, or never (passes);
* firmware without the gap counters, and a board whose audio is off;
* a stored cartridge running throughout (increment 7): reloaded, with a
  song that stands still, or none loaded fails; --stress excludes it;
* the firmware sources: the gap counters measured after every I2S write,
  reported by /api/runtime, and the store's erase loop.

See docs/software/save_abi.md#audio-during-a-compaction and
docs/software/audio_engine.md#output-gaps.
"""

import re
import unittest
from pathlib import Path

from prg32.esp32c6 import save_audio_esp32c6 as sa
from prg32.esp32c6 import save_faults_esp32c6 as sf
from test_save_faults import SMALL, model_board

ROOT = Path(__file__).resolve().parents[1]
AUDIO = ROOT / "components" / "prg32_audio"
I2S_C = (AUDIO / "audio_i2s.c").read_text(encoding="utf-8")
STATS_H = (AUDIO / "include" / "prg32_audio_stats.h").read_text(encoding="utf-8")
AUDIO_C = (AUDIO / "audio.c").read_text(encoding="utf-8")
HTTP = (ROOT / "components" / "prg32" / "prg32_http_games.c").read_text(encoding="utf-8")
SAVE_C = (ROOT / "components" / "prg32" / "prg32_save.c").read_text(encoding="utf-8")


class ModelAudio:
    """The audio object of /api/runtime for a model board. A write that
    compacts runs the output dry ``compaction_ms`` once, any other write
    ``write_ms``."""

    def __init__(self, store, compaction_ms: int = 0, write_ms: int = 0, running: bool = True) -> None:
        self.store = store
        self.compaction_ms = compaction_ms
        self.write_ms = write_ms
        self.running = running
        self.seen = (store.compactions, store.appends)
        self.counters = {"underruns": 0, "output_buffers": 0, "output_starved": 0, "output_starved_us": 0,
                         "engine_frames": 0, "output_gap_max_us": 5800}

    def __call__(self) -> dict:
        compactions, appends = self.store.compactions, self.store.appends
        dry_ms = 0
        if compactions > self.seen[0]:
            dry_ms = self.compaction_ms
        elif appends > self.seen[1]:
            dry_ms = self.write_ms
        self.seen = (compactions, appends)
        c = self.counters
        c["output_buffers"] += 100
        c["engine_frames"] += 12800
        if dry_ms:
            c["output_starved"] += 1
            c["output_starved_us"] += dry_ms * 1000
            c["underruns"] += 1
            c["output_gap_max_us"] = max(c["output_gap_max_us"], dry_ms * 1000 + 23219)
        return {"running": self.running, "output_rate": 22050, **c}


def run_model(**audio_args):
    board, store, saves = model_board()
    faults = sf.SaveFaultTest(board, size=SMALL, log=lambda _line: None)
    store.BANK = 8192                      # small saves compact every few writes
    store.end = store.BANK - 2000          # and the first writes already do
    audio = ModelAudio(store, **audio_args)
    test = sa.SaveAudioTest(faults, audio, compactions=2, idle_s=0, sleep=lambda _s: None,
                            log=lambda _line: None)
    return test.run(), store


class SaveAudioModelTests(unittest.TestCase):
    def test_quiet_audio_passes(self):
        record, store = run_model()
        self.assertTrue(record["passed"], record["problems"])
        self.assertEqual(record["summary"]["compaction"]["windows"], 2)
        self.assertEqual(record["summary"]["idle"]["windows"], 1)
        self.assertGreater(record["summary"]["write"]["windows"], 0)
        self.assertEqual(record["others"], 1)
        # The test saves are gone; the other application's save stays.
        self.assertEqual(list(store.saves), [("name:Other", 4)])

    def test_dry_compactions_fail_and_are_named(self):
        record, _store = run_model(compaction_ms=270)
        self.assertFalse(record["passed"])
        self.assertEqual(record["summary"]["compaction"]["starved_us"], 2 * 270_000)
        self.assertEqual(record["summary"]["write"]["starved"], 0)
        self.assertTrue(any(p.startswith("compaction:") for p in record["problems"]), record["problems"])

    def test_dry_plain_writes_fail_too(self):
        record, _store = run_model(write_ms=10)
        self.assertFalse(record["passed"])
        self.assertTrue(any(p.startswith("write:") for p in record["problems"]), record["problems"])

    def test_old_firmware_and_silent_board_are_named(self):
        board, store, _saves = model_board()
        faults = sf.SaveFaultTest(board, size=SMALL, log=lambda _line: None)
        old = sa.SaveAudioTest(faults, lambda: {"running": True, "underruns": 0}, log=lambda _line: None)
        with self.assertRaisesRegex(SystemExit, "increment 4 firmware"):
            old.run()
        silent = sa.SaveAudioTest(faults, ModelAudio(store, running=False), log=lambda _line: None)
        with self.assertRaisesRegex(SystemExit, "not running"):
            silent.run()


class ModelCartridge:
    """The cartridge object of /api/runtime, with the MOD position, for a
    model board running MODDemo. ``reload_at`` reloads it on that read;
    ``song`` False keeps the song still."""

    def __init__(self, reload_at: int = 0, song: bool = True, name: str = "MODDemo") -> None:
        self.reads = 0
        self.reload_at = reload_at
        self.song = song
        self.name = name

    def __call__(self) -> dict:
        self.reads += 1
        generation = 2 if self.reload_at and self.reads >= self.reload_at else 1
        position = self.reads if self.song else 3
        return {"loaded": bool(self.name), "name": self.name, "generation": generation,
                "mod_position": position}


def run_cartridge(cartridge):
    board, store, _saves = model_board()
    faults = sf.SaveFaultTest(board, size=SMALL, log=lambda _line: None)
    store.BANK = 8192
    store.end = store.BANK - 2000
    test = sa.SaveAudioTest(faults, ModelAudio(store), compactions=2, idle_s=0, sleep=lambda _s: None,
                            log=lambda _line: None, cartridge=cartridge)
    return test.run()


class SaveAudioCartridgeTests(unittest.TestCase):
    """--cartridge runs a stored cartridge during the test (increment 7)."""

    def test_a_cartridge_that_plays_throughout_passes(self):
        record = run_cartridge(ModelCartridge())
        self.assertTrue(record["passed"], record["problems"])
        self.assertEqual(record["cartridge"]["first"]["name"], "MODDemo")

    def test_a_reloaded_cartridge_fails(self):
        record = run_cartridge(ModelCartridge(reload_at=2))
        self.assertFalse(record["passed"])
        self.assertTrue(any("did not run throughout" in p for p in record["problems"]), record["problems"])

    def test_a_still_song_fails_and_no_cartridge_is_named(self):
        record = run_cartridge(ModelCartridge(song=False))
        self.assertTrue(any("MOD song did not move" in p for p in record["problems"]), record["problems"])
        record = run_cartridge(ModelCartridge(name=""))
        self.assertTrue(any("no cartridge was loaded" in p for p in record["problems"]), record["problems"])

    def test_stress_and_cartridge_exclude_each_other(self):
        import contextlib, io
        from prg32 import prg32 as cli
        for board in ("esp32c6", "esp32p4"):
            with contextlib.redirect_stderr(io.StringIO()), self.assertRaises(SystemExit) as caught:
                cli.main([board, "save-audio", "--url", "http://x", "--stress", "--cartridge", "MODDemo"])
            self.assertEqual(caught.exception.code, 2)     # argparse: not allowed together
        args = type("Args", (), {"compactions": 3, "idle": 5, "cartridge": "MODDemo", "slot": None,
                                 "stress": True, "url": "http://x", "timeout": 1})()
        with self.assertRaisesRegex(SystemExit, "exclude each other"):
            sa.save_audio_cli(args)


class FirmwareSourceTests(unittest.TestCase):
    def test_gap_counters_measured_and_reported(self):
        for name in sa.GAP_FIELDS:
            self.assertIn(f"uint32_t {name};", STATS_H)
            self.assertIn(f'\\"{name}\\":%lu', HTTP)
            self.assertIn(f"audio.{name}", HTTP)
        write = I2S_C[I2S_C.index("int prg32_audio_i2s_write("):]
        self.assertIn("note_output_gap();", write)
        self.assertIn("prg32_audio_i2s_gaps(&stats->output_gap_max_us", AUDIO_C)
        # The queue is the DMA queue the channel gets, and the counters follow
        # the sound queued, not the time between two writes (increment 5).
        self.assertIn("g_queue_us = g_buffer_us * (uint32_t)chan_cfg.dma_desc_num;", I2S_C)
        gap = I2S_C[I2S_C.index("static void note_output_gap("):]
        gap = gap[:gap.index("\n}\n")]
        self.assertIn("now > g_sound_end_us", gap)
        self.assertIn("g_sound_end_us += g_buffer_us;", gap)
        self.assertIn("g_sound_end_us = now + g_queue_us;", gap)

    def test_sound_end_model(self):
        """The rule of note_output_gap(), written apart: a stall, one write,
        and a second stall run the queue dry though no single gap outlasts it."""
        buffer_us, queue_us = 2666, 24 * 2666
        end, dry = 0, 0
        def write(now):
            nonlocal end, dry
            if end and now > end:
                dry += now - end
            end = max(end, now) + buffer_us
            end = min(end, now + queue_us)
        now = 0
        for _ in range(30):                 # writes back to back fill the queue
            write(now)
        for _ in range(10):                 # then one write per buffer played
            now += buffer_us
            write(now)
        self.assertEqual(dry, 0)
        now += 45_000                       # one sector erase: fits in 64 ms
        write(now)
        self.assertEqual(dry, 0)
        now += 45_000                       # a second one, one buffer later
        write(now)
        self.assertGreater(dry, 20_000)     # 90 ms of stall, 64 + 2.7 ms of sound

    def test_the_store_erases_one_unit_at_a_time(self):
        body = SAVE_C[SAVE_C.index("static int erase_bank("):]
        body = body[:body.index("\n}\n")]
        self.assertIn("prg32_storage_saves_erase_unit()", body)
        self.assertRegex(body, r"for \(.*offset < g_bank_size")
        # A tick between sectors lets the audio task refill its queue (increment 5).
        self.assertIn("vTaskDelay(1);", body)
        # Every target erases sectors (increment 5 removed the whole-bank option):
        # the ESP32-P4, whose sector erase outlasts the default queue, deepens
        # its audio queue instead (tests/test_prg32_audio_p4_rate.py).
        self.assertNotIn("CONFIG_", body)
        kconfig = (ROOT / "components" / "prg32" / "Kconfig").read_text(encoding="utf-8")
        self.assertNotIn("ERASE_WHOLE_BANK", kconfig)
        p4 = (ROOT / "profiles" / "sdkconfig.defaults.esp32p4").read_text(encoding="utf-8")
        self.assertRegex(p4, r"(?m)^CONFIG_PRG32_AUDIO_QUEUE_MIN_MS=64$")


if __name__ == "__main__":
    unittest.main()
