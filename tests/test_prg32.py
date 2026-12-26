from __future__ import annotations

import argparse
import io
import json
from pathlib import Path
import contextlib
import tempfile
import unittest
from unittest import mock

from prg32.utilities import partition_handler, runtime_handler, env_variables
from prg32.cartridge import build_cartridge
from prg32.store import metadata as store_metadata
from prg32.qemu import upload_qemu
from prg32.esp32c6 import upload_esp32c6
from prg32.utilities.environment_check import doctor
from prg32.abi.abi_generated import (
    ABI_HASH,
    COMPATIBLE_ABI_HASHES,
    FEATURE_BITS,
    IMPORT_NAMES,
)
from prg32.abi.abi_gen import abi_hash
from prg32.prg32 import main as prg32_main
from prg32.debug import debugger_request

ROOT = Path(__file__).resolve().parents[1]


class DebuggerClientTests(unittest.TestCase):
    @mock.patch("prg32.debug.urllib.request.urlopen")
    def test_debugger_request_posts_command_json(self, urlopen) -> None:
        response = mock.MagicMock()
        response.__enter__.return_value = io.BytesIO(b'{"ok":true,"pc":1082130432}')
        urlopen.return_value = response

        state = debugger_request("http://prg32.local:8080/", "speed", speed=0.25)

        request = urlopen.call_args.args[0]
        self.assertEqual(request.full_url, "http://prg32.local:8080/api/debug")
        self.assertEqual(json.loads(request.data), {"command": "speed", "speed": 0.25})
        self.assertEqual(state["pc"], 1082130432)

class PortableBuildPolicyTests(unittest.TestCase):
    def test_firmware_specific_build_is_rejected_before_toolchain_runs(self) -> None:
        with self.assertRaisesRegex(SystemExit, "firmware-specific cartridge builds"):
            build_cartridge.build_cartridge_core(
                source="unused.S",
                out="unused.prg32",
                entry_prefix="unused",
                tool_prefix="riscv32-esp-elf-",
                march="rv32imc_zicsr_zifencei",
                mabi="ilp32",
                portable=False,
            )

class PartitionParsingTests(unittest.TestCase):
    def test_parse_partition_size_units(self) -> None:
        self.assertEqual(partition_handler.parse_partition_size("512K"), 512 * 1024)
        self.assertEqual(partition_handler.parse_partition_size("2M"), 2 * 1024 * 1024)
        self.assertEqual(partition_handler.parse_partition_size("0x210000"), 0x210000)

    def test_read_partition_slot(self) -> None:
        offset, size = partition_handler.read_partition_slot(
            ROOT / "profiles/partitions_prg32.csv",
            "cart0",
        )
        self.assertEqual(offset, 0x210000)
        self.assertEqual(size, 128 * 1024)


class CartridgeSizeCompatibilityTests(unittest.TestCase):
    def test_legacy_32_kib_cartridge_remains_accepted(self) -> None:
        runtime_handler.ensure_cart_max_size(b"\0" * (32 * 1024))

    def test_64_kib_cartridge_remains_accepted(self) -> None:
        runtime_handler.ensure_cart_max_size(b"\0" * (64 * 1024))

    def test_128_kib_limit_is_inclusive(self) -> None:
        runtime_handler.ensure_cart_max_size(b"\0" * (128 * 1024))

        with self.assertRaises(SystemExit):
            runtime_handler.ensure_cart_max_size(b"\0" * (128 * 1024 + 1))

class SymbolParsingTests(unittest.TestCase):
    def test_parse_nm_ignores_non_symbol_lines(self) -> None:
        symbols = runtime_handler.parse_nm(
            """
00000000 T prg32_ticks_ms
not-a-symbol
00000010 D prg32_cart_exec
"""
        )
        self.assertEqual(symbols["prg32_ticks_ms"], 0)
        self.assertEqual(symbols["prg32_cart_exec"], 0x10)

    def test_imports_include_platform_tile_helpers(self) -> None:
        self.assertIn("prg32_playfield_draw_dual", IMPORT_NAMES)
        self.assertIn("prg32_platform_actor_step", IMPORT_NAMES)
        self.assertIn("prg32_platform_camera_follow", IMPORT_NAMES)

    def test_imports_include_audio_plus_helpers(self) -> None:
        self.assertIn("prg32_audio_play_sample_pan", IMPORT_NAMES)
        self.assertIn("prg32_audio_note_on_pan", IMPORT_NAMES)
        self.assertIn("prg32_audio_get_mode", IMPORT_NAMES)

    def test_imports_include_splash_helpers(self) -> None:
        self.assertIn("prg32_splash_draw", IMPORT_NAMES)
        self.assertIn("prg32_splash_show", IMPORT_NAMES)
        self.assertIn("prg32_splash_show_default", IMPORT_NAMES)

    def test_detect_entries_accepts_c_prefix(self) -> None:
        entries = build_cartridge.detect_entries(
            {
                "platformer_c_init": 0,
                "platformer_c_update": 4,
                "platformer_c_draw": 8,
            },
            "platformer_c",
        )
        self.assertEqual(
            entries,
            ("platformer_c_init", "platformer_c_update", "platformer_c_draw"),
        )

def before_retirement(abi: dict) -> dict:
    """The ABI as it was before entries were retired (their slot as an ordinary function)."""
    functions = []
    for fn in abi["functions"]:
        fn = dict(fn)
        fn.pop("retired", None)
        functions.append(fn)
    return {**abi, "functions": functions}


class PortableHeaderTests(unittest.TestCase):
    def test_compatible_hashes_describe_unchanged_abi_prefixes(self) -> None:
        abi = before_retirement(json.loads((ROOT / "prg32/abi/prg32_abi.json").read_text()))
        # Before ABI 1.8 the JSON recorded the first 124 entries as void(void).
        # Restoring that record must reproduce every compatible hash, which
        # shows the names, order, and features of those prefixes are unchanged.
        recorded = [
            {**fn, "return": "void", "args": []} if index < 124 else fn
            for index, fn in enumerate(abi["functions"])
        ]
        for hash_value, count, minor in (
            (0x006427C2, 133, 5), (0x6BE6E8D0, 138, 5), (0x260F6136, 139, 6),
            (0xB3845925, 140, 7),
        ):
            prior = {**abi, "minor": minor, "functions": recorded[:count]}
            self.assertEqual(abi_hash(prior), hash_value)
        # ABI 1.8 already recorded real prototypes: its 144 entries hash as is.
        prior = {**abi, "minor": 8, "functions": abi["functions"][:144]}
        self.assertEqual(abi_hash(prior), 0x71B93E23)
        # ABI 1.9 (saves): its 151 entries are the unchanged prefix of 1.10.
        prior = {**abi, "minor": 9, "functions": abi["functions"][:151]}
        self.assertEqual(abi_hash(prior), 0x37657DE4)
        # ABI 1.10 (audio buses): its 155 entries are the unchanged prefix of 1.11.
        prior = {**abi, "minor": 10, "functions": abi["functions"][:155]}
        self.assertEqual(abi_hash(prior), 0x0C8E97EA)

        # ABI 1.17: its 182 entries, with the buzzer slots as they were before 1.18.
        prior = {**abi, "minor": 17, "functions": abi["functions"][:182]}
        self.assertEqual(abi_hash(prior), 0xFE1F7DA3)

    def test_retired_buzzer_slots_keep_their_index_and_lose_their_name(self) -> None:
        abi = json.loads((ROOT / "prg32/abi/prg32_abi.json").read_text())
        retired = {index: fn["name"] for index, fn in enumerate(abi["functions"]) if fn.get("retired")}
        self.assertEqual(retired, {5: "prg32_buzzer_tone", 7: "prg32_buzzer_play_notes", 8: "prg32_buzzer_sample_u8"})
        self.assertEqual(abi["major"], 1)
        self.assertGreaterEqual(abi["minor"], 18)
        for index in retired:
            self.assertIsNone(IMPORT_NAMES[index])
        self.assertEqual(IMPORT_NAMES[6], "prg32_audio_note")
        # 182 entries up to ABI 1.18; ABI 1.19 appended the nine microSD calls
        # ABI 1.20 prg32_sd_eof, ABI 1.21 the card cartridge and web calls,
        # and ABI 1.22 prg32_cart_icon_read.
        self.assertEqual(len(IMPORT_NAMES), 202)
        self.assertFalse(any(name and "buzzer" in name for name in IMPORT_NAMES))
        table = (ROOT / "components/prg32/prg32_abi_table.c").read_text()
        for index in retired:
            self.assertIn(f"[PRG32_ABI_FN_RETIRED_{index}] = (const void *)prg32_abi_retired_silent,", table)
        self.assertNotIn("buzzer", table)

    def test_no_public_header_or_portable_stub_offers_the_buzzer(self) -> None:
        for header in sorted((ROOT / "components/prg32/include").glob("*.h")):
            text = header.read_text()
            self.assertNotRegex(text, r"\bprg32_buzzer_\w+\s*\(", header.name)
            self.assertNotIn("prg32_note_t", text, header.name)
        with tempfile.TemporaryDirectory() as tmp:
            stubs = Path(tmp) / "stubs.S"
            build_cartridge.write_portable_stubs(stubs, "g_init", "g_update", "g_draw")
            text = stubs.read_text()
        self.assertNotIn("buzzer", text)
        # Every other entry keeps its offset: prg32_audio_note (index 6) is at 20 + 6 * 4.
        self.assertIn("prg32_audio_note:\n    la t0, __prg32_abi\n    lw t0, 0(t0)\n    lw t1, 44(t0)", text)

    def test_runtime_rejects_old_hashes_with_reassigned_audio_slots(self) -> None:
        self.assertEqual(COMPATIBLE_ABI_HASHES,
                         [0x006427C2, 0x6BE6E8D0, 0x260F6136, 0xB3845925, 0x71B93E23,
                          0x37657DE4, 0x0C8E97EA, 0xA54883E7, 0x544D8242, 0x22F1DAAE,
                          0xE9738F6C, 0x202D7587, 0x61CD4735, 0xFE1F7DA3,
                          0x09996DC8, 0x23D9DDA4, 0x5AA3DFDD, 0xE87FA0C4])
        payload = b"\0\0\0\0"
        for old_hash in (0xEC21EFE2, 0x5626CB8A):
            header = env_variables.CART_HEADER_V2.pack(
                env_variables.CART_MAGIC,
                env_variables.CART_ABI_MAJOR,
                1,
                env_variables.CART_HEADER_V2.size,
                env_variables.PRG32_CART_FLAG_ABI_TABLE,
                env_variables.FALLBACK_CART_LOAD_ADDR,
                len(payload), len(payload), 0, 0, 0, 0,
                b"old" + b"\0" * 29,
                old_hash,
                0, 0, 0, 0, 0,
                env_variables.PRG32_IMPORT_MODEL_ABI_TABLE,
            )
            with self.assertRaisesRegex(SystemExit, "portable ABI hash"):
                runtime_handler.validate_cartridge_contract(header + payload)

    def test_runtime_accepts_older_append_only_portable_cartridges(self) -> None:
        payload = b"\0\0\0\0"
        for old_hash in COMPATIBLE_ABI_HASHES:
            header = env_variables.CART_HEADER_V2.pack(
                env_variables.CART_MAGIC,
                env_variables.CART_ABI_MAJOR,
                1,
                env_variables.CART_HEADER_V2.size,
                env_variables.PRG32_CART_FLAG_ABI_TABLE,
                env_variables.FALLBACK_CART_LOAD_ADDR,
                len(payload), len(payload), 0, 0, 0, 0,
                b"old" + b"\0" * 29,
                old_hash,
                0, 0, 0, 0, 0,
                env_variables.PRG32_IMPORT_MODEL_ABI_TABLE,
            )
            runtime_handler.validate_cartridge_contract(header + payload)
            runtime_handler.validate_cartridge_contract(
                header + payload,
                runtime={"cart_abi_hash": ABI_HASH},
            )

    def test_current_cartridge_is_rejected_by_an_older_runtime(self) -> None:
        payload = b"\0\0\0\0"
        header = env_variables.CART_HEADER_V2.pack(
            env_variables.CART_MAGIC,
            env_variables.CART_ABI_MAJOR,
            1,
            env_variables.CART_HEADER_V2.size,
            env_variables.PRG32_CART_FLAG_ABI_TABLE,
            env_variables.FALLBACK_CART_LOAD_ADDR,
            len(payload), len(payload), 0, 0, 0, 0,
            b"new" + b"\0" * 29,
            ABI_HASH,
            0, 0, 0, 0, 0,
            env_variables.PRG32_IMPORT_MODEL_ABI_TABLE,
        )
        with self.assertRaisesRegex(SystemExit, "portable ABI hash"):
            runtime_handler.validate_cartridge_contract(
                header + payload,
                runtime={"cart_abi_hash": 0x6BE6E8D0},
            )

    def test_performance_abi_is_appended_after_indexed_graphics(self) -> None:
        self.assertEqual(IMPORT_NAMES[122], "prg32_sprite_draw_indexed")
        self.assertEqual(IMPORT_NAMES[123], "prg32_sprite_draw_bitplanes")
        self.assertEqual(
            IMPORT_NAMES[124:133],
            [
                "prg32_perf_now_us", "prg32_perf_begin",
                "prg32_perf_case_begin", "prg32_perf_record",
                "prg32_perf_case_end", "prg32_perf_end",
                "prg32_perf_abort", "prg32_perf_get_state",
                "prg32_perf_get_summary",
            ],
        )
        self.assertEqual(
            IMPORT_NAMES[133:138],
            [
                "prg32_palette_set", "prg32_palette_get",
                "prg32_gfx_pixel_indexed", "prg32_gfx_rect_indexed",
                "prg32_gfx_clear_indexed",
            ],
        )
        self.assertEqual(IMPORT_NAMES[138], "prg32_random_number")

    def test_portable_build_uses_position_tolerant_riscv_flags(self) -> None:
        # We look in build_cartridge.py now
        TOOL_PATH = ROOT / "prg32" / "cartridge" / "build_cartridge.py"
        text = TOOL_PATH.read_text(encoding="utf-8")

        self.assertIn('"-mcmodel=medany"', text)
        self.assertIn('"-msmall-data-limit=0"', text)

    def test_v2_header_records_abi_table_import_model(self) -> None:
        header = env_variables.CART_HEADER_V2.pack(
            env_variables.CART_MAGIC,
            env_variables.CART_ABI_MAJOR,
            env_variables.CART_ABI_MINOR,
            env_variables.CART_HEADER_V2.size,
            env_variables.PRG32_CART_FLAG_ABI_TABLE,
            env_variables.FALLBACK_CART_LOAD_ADDR,
            4,
            4,
            0,
            0,
            0,
            0,
            b"test" + b"\0" * 28,
            ABI_HASH,
            FEATURE_BITS["audio"],
            FEATURE_BITS["sprites"],
            0,
            0,
            0,
            env_variables.PRG32_IMPORT_MODEL_ABI_TABLE,
        )
        with tempfile.TemporaryDirectory() as tmp:
            cart = Path(tmp) / "portable.prg32"
            cart.write_bytes(header + b"\0\0\0\0")
            buf = io.StringIO()
            args = argparse.Namespace(cartridge=str(cart))
            with contextlib.redirect_stdout(buf):
                store_metadata.inspect_metadata(args)
        text = buf.getvalue()
        self.assertIn('"import_model": "abi-table"', text)
        self.assertIn(f'"abi_hash": "0x{ABI_HASH:08x}"', text)


class QemuUploadTests(unittest.TestCase):
    def test_upload_qemu_stages_cartridge_at_partition_offset(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            flash = tmp_path / "qemu_flash.bin"
            cart = tmp_path / "game.prg32"
            partitions = tmp_path / "partitions.csv"

            payload = b"\0\0\0\0"
            header = env_variables.CART_HEADER_V2.pack(
                env_variables.CART_MAGIC,
                env_variables.CART_ABI_MAJOR,
                env_variables.CART_ABI_MINOR,
                env_variables.CART_HEADER_V2.size,
                env_variables.PRG32_CART_FLAG_ABI_TABLE,
                env_variables.FALLBACK_CART_LOAD_ADDR,
                len(payload),
                len(payload),
                0,
                0,
                0,
                0,
                b"test" + b"\0" * 28,
                ABI_HASH,
                0,
                0,
                0,
                0,
                0,
                env_variables.PRG32_IMPORT_MODEL_ABI_TABLE,
            )
            flash.write_bytes(b"\x00" * 256)
            cart.write_bytes(header + payload)
            partitions.write_text(
                "cart0, data, 0x40, 0x10, 128,\n",
                encoding="utf-8",
            )

            args = argparse.Namespace(
                flash=str(flash),
                cartridge=str(cart),
                partitions=str(partitions),
                slot="cart0",
            )
            upload_qemu.upload_qemu(args)

            data = flash.read_bytes()
            self.assertEqual(data[0x10:0x14], b"PRG2")
            erased = data[0x10 + len(header) + len(payload):0x10 + 128]
            self.assertEqual(erased, b"\xff" * len(erased))


class Esp32c6UsbUploadTests(unittest.TestCase):
    @mock.patch("prg32.esp32c6.upload_esp32c6.upload_cartridge")
    @mock.patch("prg32.esp32c6.upload_esp32c6.ProtocolClient")
    @mock.patch("prg32.esp32c6.upload_esp32c6.open_stream")
    def test_usb_upload_uses_runtime_protocol(self, open_stream, client_type, upload) -> None:
        client = client_type.return_value
        client.request_json.return_value = {
            "ok": True,
            "runtime": {"cart_ram_size": 65536},
        }
        upload.return_value = {"ok": True, "name": "usb"}
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            cart = tmp_path / "game.prg32"
            partitions = tmp_path / "partitions.csv"
            payload = b"\0\0\0\0"
            header = env_variables.CART_HEADER_V2.pack(
                env_variables.CART_MAGIC,
                env_variables.CART_ABI_MAJOR,
                env_variables.CART_ABI_MINOR,
                env_variables.CART_HEADER_V2.size,
                env_variables.PRG32_CART_FLAG_ABI_TABLE,
                env_variables.FALLBACK_CART_LOAD_ADDR,
                len(payload), len(payload), 0, 0, 0, 0,
                b"usb" + b"\0" * 29,
                ABI_HASH, 0, 0, 0, 0, 0,
                env_variables.PRG32_IMPORT_MODEL_ABI_TABLE,
            )
            data = header + payload
            cart.write_bytes(data)
            partitions.write_text(
                "cart2, data, 0x42, 0x250000, 128,\n",
                encoding="utf-8",
            )
            args = argparse.Namespace(
                cartridge=str(cart), port="/dev/test", url=None,
                baud="115200", partitions=str(partitions), slot="cart2",
                cart_ram_kib=64, timeout=10.0, chunk_size=1024,
                command="run",
            )

            upload_esp32c6.upload_esp32c6(args)

            open_stream.assert_called_once_with("/dev/test", 115200, 10.0)
            upload.assert_called_once_with(
                client, str(cart), data, "cart2", command="run", chunk_size=1024,
                progress=mock.ANY,
            )
            client.close.assert_called_once()

    @mock.patch("prg32.esp32c6.upload_esp32c6.upload_cartridge")
    @mock.patch("prg32.esp32c6.upload_esp32c6.ProtocolClient")
    @mock.patch("prg32.esp32c6.upload_esp32c6.open_stream")
    def test_usb_debug_is_refused_before_upload_when_unsupported(self, open_stream, client_type, upload) -> None:
        client = client_type.return_value
        client.request_json.return_value = {
            "ok": True,
            "debug_supported": False,
            "runtime": {"cart_ram_size": 65536},
        }
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            partitions = tmp_path / "partitions.csv"
            partitions.write_text("cart2, data, 0x42, 0x250000, 128K,\n", encoding="utf-8")
            args = argparse.Namespace(
                cartridge="game.prg32", port="/dev/test", url=None,
                baud="115200", partitions=str(partitions), slot="cart2",
                cart_ram_kib=64, timeout=10.0, chunk_size=1024,
                command="debug",
            )
            with mock.patch(
                "prg32.esp32c6.upload_esp32c6.validate_cartridge_contract"
            ), self.assertRaises(SystemExit):
                upload_esp32c6.upload_esp32c6_usb(args, b"PRG2" + b"\0" * 100)
        upload.assert_not_called()
        client.close.assert_called_once()

    def test_upload_cli_accepts_at_most_one_transport(self) -> None:
        # Without --url or --port the board is found by USB ID (test_find_port).
        with self.assertRaises(SystemExit):
            prg32_main([
                "esp32c6", "upload", "game.prg32",
                "--url", "http://device", "--port", "/dev/test",
            ])


def portable_header(mem_size: int, code_size: int = 4) -> bytes:
    """Pack a minimal portable v2 header that declares mem_size bytes of RAM."""
    return env_variables.CART_HEADER_V2.pack(
        env_variables.CART_MAGIC,
        env_variables.CART_ABI_MAJOR,
        env_variables.CART_ABI_MINOR,
        env_variables.CART_HEADER_V2.size,
        env_variables.PRG32_CART_FLAG_ABI_TABLE,
        env_variables.FALLBACK_CART_LOAD_ADDR,
        code_size, mem_size, 0, 0, 0, 0,
        b"ram" + b"\0" * 29,
        ABI_HASH,
        0, 0, 0, 0, 0,
        env_variables.PRG32_IMPORT_MODEL_ABI_TABLE,
    )


class CartRamProfileTests(unittest.TestCase):
    # A cartridge that fits the 64 KiB extended profile but not the
    # 32 KiB classroom profile.
    MEM_SIZE_40_KIB = 40 * 1024
    # A cartridge that fits only the default 128 KiB large profile.
    MEM_SIZE_96_KIB = 96 * 1024

    def test_fallback_matches_default_firmware_profile(self) -> None:
        self.assertEqual(env_variables.DEFAULT_CART_RAM_KIB, 128)
        self.assertEqual(env_variables.FALLBACK_CART_RAM_SIZE, 128 * 1024)
        self.assertEqual(env_variables.FALLBACK_CART_MAX_SIZE, 128 * 1024)
        for defaults in ("profiles/sdkconfig.defaults", "profiles/sdkconfig.defaults.qemu"):
            text = (ROOT / defaults).read_text(encoding="utf-8")
            self.assertIn("CONFIG_PRG32_CART_RAM_LARGE_128=y", text, defaults)
            self.assertIn("CONFIG_PRG32_CART_MAX_KIB=128", text, defaults)
            self.assertNotIn("CONFIG_PRG32_CART_RAM_EXTENDED=y", text, defaults)
        kconfig = (ROOT / "components/prg32/Kconfig").read_text(encoding="utf-8")
        self.assertIn("default PRG32_CART_RAM_LARGE_128\n", kconfig)
        # The smaller window stays available as an optional fragment.
        text = (ROOT / "profiles/sdkconfig.defaults.cart_64k").read_text(encoding="utf-8")
        self.assertIn("CONFIG_PRG32_CART_RAM_EXTENDED=y", text)
        self.assertIn("CONFIG_PRG32_CART_MAX_KIB=64", text)

    def test_esp32c6_profile_keeps_heap_saving_options(self) -> None:
        # These options free internal SRAM for the heap; see
        # docs/hardware/memory.md#maximizing-free-heap.
        text = (ROOT / "profiles/sdkconfig.defaults.esp32c6").read_text(encoding="utf-8")
        for line in (
            "# CONFIG_ESP_WIFI_IRAM_OPT is not set",
            "# CONFIG_ESP_WIFI_RX_IRAM_OPT is not set",
            "CONFIG_ESP_WIFI_STATIC_RX_BUFFER_NUM=4",
            "CONFIG_ESP_WIFI_RX_MGMT_BUF_NUM_DEF=3",
            "CONFIG_MDNS_TASK_STACK_SIZE=2560",
            "CONFIG_LWIP_TCPIP_TASK_STACK_SIZE=2560",
            "CONFIG_RINGBUF_PLACE_FUNCTIONS_INTO_FLASH=y",
            "# CONFIG_SPI_MASTER_ISR_IN_IRAM is not set",
        ):
            self.assertIn(line, text)
        # Moving FreeRTOS to flash shifts prg32_cart_exec, the address legacy
        # cartridges are linked against (docs/agents/cartridge_abi_compatibility.md).
        self.assertNotIn("CONFIG_FREERTOS_PLACE_FUNCTIONS_INTO_FLASH=y", text)

    def test_contract_uses_128_kib_without_runtime_info(self) -> None:
        data = portable_header(self.MEM_SIZE_96_KIB) + b"\0\0\0\0"
        runtime_handler.validate_cartridge_contract(data)
        with self.assertRaisesRegex(SystemExit, "executable RAM"):
            runtime_handler.validate_cartridge_contract(
                data,
                runtime={"cart_ram_size": 64 * 1024},
            )
        with self.assertRaisesRegex(SystemExit, "executable RAM"):
            runtime_handler.validate_cartridge_contract(
                portable_header(self.MEM_SIZE_40_KIB) + b"\0\0\0\0",
                runtime={"cart_ram_size": 32 * 1024},
            )

    def test_cartridges_built_for_smaller_profiles_stay_accepted(self) -> None:
        # Portable cartridges built before the window grew are not rebuilt.
        for mem_size in (32 * 1024, 64 * 1024):
            runtime_handler.validate_cartridge_contract(
                portable_header(mem_size) + b"\0\0\0\0",
                runtime={"cart_ram_size": 128 * 1024, "cart_max_size": 128 * 1024},
            )

    def test_parse_cart_ram_kib_uses_kconfig_range(self) -> None:
        self.assertEqual(runtime_handler.parse_cart_ram_kib("32"), 32)
        self.assertEqual(runtime_handler.parse_cart_ram_kib("128"), 128)
        for bad in ("8", "256", "big"):
            with self.assertRaises(argparse.ArgumentTypeError):
                runtime_handler.parse_cart_ram_kib(bad)

    def test_resolve_prefers_option_then_sdkconfig_then_default(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            sdkconfig = Path(tmp) / "sdkconfig"
            self.assertEqual(
                runtime_handler.resolve_cart_ram_size(None, sdkconfig)[0],
                128 * 1024,
            )
            sdkconfig.write_text(
                "CONFIG_PRG32_CART_RAM_CLASSROOM=y\n"
                "CONFIG_PRG32_CART_RAM_KIB=32\n",
                encoding="utf-8",
            )
            self.assertEqual(
                runtime_handler.resolve_cart_ram_size(None, sdkconfig),
                (32 * 1024, str(sdkconfig)),
            )
            self.assertEqual(
                runtime_handler.resolve_cart_ram_size(128, sdkconfig)[0],
                128 * 1024,
            )

    def _stage(self, tmp_path: Path, cart_ram_kib: int | None) -> None:
        flash = tmp_path / "qemu_flash.bin"
        cart = tmp_path / "big.prg32"
        partitions = tmp_path / "partitions.csv"
        flash.write_bytes(b"\x00" * 512)
        cart.write_bytes(portable_header(self.MEM_SIZE_40_KIB) + b"\0\0\0\0")
        partitions.write_text("cart0, data, 0x40, 0x10, 256,\n", encoding="utf-8")
        upload_qemu.upload_qemu(argparse.Namespace(
            flash=str(flash),
            cartridge=str(cart),
            partitions=str(partitions),
            slot="cart0",
            cart_ram_kib=cart_ram_kib,
        ))

    def test_qemu_upload_accepts_extended_cartridge_by_default(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            self._stage(Path(tmp), None)

    def test_qemu_upload_honours_classroom_option_and_sdkconfig(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            with self.assertRaisesRegex(SystemExit, "executable RAM"):
                self._stage(Path(tmp), 32)
        with tempfile.TemporaryDirectory() as tmp:
            (Path(tmp) / "sdkconfig").write_text(
                "CONFIG_PRG32_CART_RAM_KIB=32\n", encoding="utf-8"
            )
            with self.assertRaisesRegex(SystemExit, "executable RAM"):
                self._stage(Path(tmp), None)
            # An explicit option overrides the sdkconfig profile.
            self._stage(Path(tmp), 64)


class ModuleImportTests(unittest.TestCase):
    def test_every_prg32_module_imports(self) -> None:
        # Catches stale imports left behind by tooling refactors, such as
        # helpers importing names that env_variables no longer defines.
        import importlib
        import pkgutil
        import prg32

        for module in pkgutil.walk_packages(prg32.__path__, "prg32."):
            with self.subTest(module=module.name):
                importlib.import_module(module.name)

    def test_inject_cartridge_is_shared_by_qemu_helpers(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            flash = tmp_path / "qemu_flash.bin"
            cart = tmp_path / "game.prg32"
            partitions = tmp_path / "partitions.csv"
            flash.write_bytes(b"\x00" * 256)
            cart.write_bytes(portable_header(4) + b"\0\0\0\0")
            partitions.write_text("cart0, data, 0x40, 0x10, 128,\n", encoding="utf-8")
            upload_qemu.inject_cartridge(
                str(cart),
                flash=str(flash),
                partitions=str(partitions),
            )
            self.assertEqual(flash.read_bytes()[0x10:0x14], b"PRG2")


class DoctorTests(unittest.TestCase):
    def test_host_only_doctor_does_not_require_esp_idf(self) -> None:
        rc = prg32_main(["doctor", "--host-only", "--partitions", str(ROOT / "profiles/partitions_prg32.csv")])
        self.assertEqual(rc, 0)


class PinProfileTests(unittest.TestCase):
    def test_discover_breadboard1_pin_profile(self) -> None:
        from prg32.utilities.pin_profiles import list_pin_profiles, resolve_pin_profile
        profiles = list_pin_profiles()
        # Listed by its ID; the former name still finds it.
        self.assertIn("prg32_breadboard1_esp32c6devkit_ili9341_max98357a", profiles)
        path = resolve_pin_profile("breadboard1")
        self.assertTrue(path.exists())
        self.assertEqual(path, profiles["prg32_breadboard1_esp32c6devkit_ili9341_max98357a"])

    def test_discover_breadboard2_pin_profile(self) -> None:
        from prg32.utilities.pin_profiles import list_pin_profiles, resolve_pin_profile
        profiles = list_pin_profiles()
        # Listed by its ID; the former name still finds it.
        self.assertIn("prg32_breadboard2_esp32c6devkit_ili9341_max98357a", profiles)
        path = resolve_pin_profile("breadboard2")
        self.assertTrue(path.exists())
        self.assertEqual(path, profiles["prg32_breadboard2_esp32c6devkit_ili9341_max98357a"])

    def test_discover_pcb1_pin_profile(self) -> None:
        from prg32.utilities.pin_profiles import list_pin_profiles, resolve_pin_profile
        profiles = list_pin_profiles()
        # Listed by its ID; the former name still finds it.
        self.assertIn("prg32_pcb1_esp32c6devkit_ili9341_max98357a", profiles)
        path = resolve_pin_profile("pcb1")
        self.assertTrue(path.exists())
        self.assertEqual(path, profiles["prg32_pcb1_esp32c6devkit_ili9341_max98357a"])
        self.assertIn("CONFIG_PRG32_PIN_BTN_DOWN=13", path.read_text(encoding="utf-8"))

    def test_discover_prg32_pad_pin_profile(self) -> None:
        from prg32.utilities.pin_profiles import list_pin_profiles, resolve_pin_profile
        profiles = list_pin_profiles()
        self.assertIn("prg32_pad_esp32c6devkit_ili9341_max98357a", profiles)
        text = resolve_pin_profile("prg32-pad").read_text(encoding="utf-8")
        # Same GPIO ABI as breadboard2, plus the dedicated RGB LED on GPIO8.
        breadboard2 = resolve_pin_profile("breadboard2").read_text(encoding="utf-8")
        for line in breadboard2.splitlines():
            if line.startswith("CONFIG_PRG32_PIN_") and "PROFILE" not in line and "RGB_LED" not in line:
                self.assertIn(line, text)
        self.assertIn("CONFIG_PRG32_PIN_RGB_LED=8", text)
        self.assertIn('CONFIG_PRG32_PIN_PROFILE_NAME="prg32_pad_esp32c6devkit_ili9341_max98357a"', text)

    def test_unknown_pin_profile_raises_value_error(self) -> None:
        from prg32.utilities.pin_profiles import resolve_pin_profile
        with self.assertRaises(ValueError) as ctx:
            resolve_pin_profile("non_existent_profile_xyz")
        self.assertIn("Available pin profiles", str(ctx.exception))

    def test_dynamic_profile_discovery_in_custom_dir(self) -> None:
        from prg32.utilities.pin_profiles import list_pin_profiles, resolve_pin_profile
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            (tmp_path / "sdkconfig.pins.custom_board").write_text("CONFIG_PRG32_PINS_CONFIGURED=y\n", encoding="utf-8")
            profiles = list_pin_profiles(tmp_path)
            self.assertIn("custom_board", profiles)
            resolved = resolve_pin_profile("custom_board", tmp_path)
            self.assertEqual(resolved, tmp_path / "sdkconfig.pins.custom_board")

    def test_get_esp32c6_sdkconfig_defaults_includes_pin_profile(self) -> None:
        from prg32.esp32c6.build_esp32c6 import get_esp32c6_sdkconfig_defaults
        args = argparse.Namespace(pin_profile="breadboard1", debug=False)
        defaults = get_esp32c6_sdkconfig_defaults(args)
        self.assertIn("sdkconfig.pins.prg32_breadboard1_esp32c6devkit_ili9341_max98357a", defaults)

    def test_get_esp32c6_sdkconfig_defaults_without_pin_profile_fails(self) -> None:
        from prg32.esp32c6.build_esp32c6 import get_esp32c6_sdkconfig_defaults
        with tempfile.TemporaryDirectory() as tmp:
            tmp_sdk = Path(tmp) / "non_existent_sdkconfig"
            with mock.patch("prg32.esp32c6.build_esp32c6.ESP32C6_SDKCONFIG", str(tmp_sdk)):
                with mock.patch("prg32.esp32c6.build_esp32c6.ROOT_DIR", Path(tmp)):
                    args = argparse.Namespace(pin_profile="", debug=False)
                    with self.assertRaises(SystemExit):
                        get_esp32c6_sdkconfig_defaults(args)

    def test_cli_esp32c6_pins(self) -> None:
        buf = io.StringIO()
        with contextlib.redirect_stdout(buf):
            rc = prg32_main(["esp32c6", "pins"])
        self.assertEqual(rc, 0)
        self.assertIn("prg32_breadboard1_esp32c6devkit_ili9341_max98357a", buf.getvalue())
        self.assertIn("prg32_breadboard2_esp32c6devkit_ili9341_max98357a", buf.getvalue())
        self.assertIn("(former name: breadboard1)", buf.getvalue())

    def test_cli_pins(self) -> None:
        buf = io.StringIO()
        with contextlib.redirect_stdout(buf):
            rc = prg32_main(["pins"])
        self.assertEqual(rc, 0)
        self.assertIn("prg32_breadboard1_esp32c6devkit_ili9341_max98357a", buf.getvalue())
        self.assertIn("prg32_breadboard2_esp32c6devkit_ili9341_max98357a", buf.getvalue())
        self.assertIn("(former name: breadboard1)", buf.getvalue())

    def test_get_esp32c6_sdkconfig_defaults_from_sdkconfig_profile(self) -> None:
        from prg32.esp32c6.build_esp32c6 import get_esp32c6_sdkconfig_defaults
        with tempfile.TemporaryDirectory() as tmp:
            tmp_sdk = Path(tmp) / "sdkconfig"
            tmp_sdk.write_text("CONFIG_PRG32_DEFAULT_PIN_PROFILE=\"breadboard1\"\n", encoding="utf-8")
            with mock.patch("prg32.esp32c6.build_esp32c6.ESP32C6_SDKCONFIG", str(tmp_sdk)):
                args = argparse.Namespace(pin_profile="", debug=False)
                defaults = get_esp32c6_sdkconfig_defaults(args)
                # An sdkconfig written before 2026-12-17 names the old profile.
                self.assertIn("sdkconfig.pins.prg32_breadboard1_esp32c6devkit_ili9341_max98357a", defaults)

    def test_get_esp32c6_sdkconfig_defaults_from_sdkconfig_pcb1_choice(self) -> None:
        from prg32.esp32c6.build_esp32c6 import get_esp32c6_sdkconfig_defaults
        with tempfile.TemporaryDirectory() as tmp:
            tmp_sdk = Path(tmp) / "sdkconfig"
            tmp_sdk.write_text("CONFIG_PRG32_PIN_PROFILE_PCB1=y\n", encoding="utf-8")
            with mock.patch("prg32.esp32c6.build_esp32c6.ESP32C6_SDKCONFIG", str(tmp_sdk)):
                with mock.patch("prg32.esp32c6.build_esp32c6.ROOT_DIR", Path(tmp)):
                    args = argparse.Namespace(pin_profile="", debug=False)
                    defaults = get_esp32c6_sdkconfig_defaults(args)
                    self.assertIn("sdkconfig.pins.prg32_pcb1_esp32c6devkit_ili9341_max98357a", defaults)

    def test_get_esp32c6_sdkconfig_defaults_from_sdkconfig_prg32_pad_choice(self) -> None:
        from prg32.esp32c6.build_esp32c6 import get_esp32c6_sdkconfig_defaults
        with tempfile.TemporaryDirectory() as tmp:
            tmp_sdk = Path(tmp) / "sdkconfig"
            tmp_sdk.write_text("CONFIG_PRG32_PIN_PROFILE_PRG32_PAD=y\n", encoding="utf-8")
            with mock.patch("prg32.esp32c6.build_esp32c6.ESP32C6_SDKCONFIG", str(tmp_sdk)):
                with mock.patch("prg32.esp32c6.build_esp32c6.ROOT_DIR", Path(tmp)):
                    args = argparse.Namespace(pin_profile="", debug=False)
                    defaults = get_esp32c6_sdkconfig_defaults(args)
                    self.assertIn("sdkconfig.pins.prg32_pad_esp32c6devkit_ili9341_max98357a", defaults)

    def test_get_esp32c6_sdkconfig_defaults_from_sdkconfig_profile_id(self) -> None:
        from prg32.esp32c6.build_esp32c6 import get_esp32c6_sdkconfig_defaults
        with tempfile.TemporaryDirectory() as tmp:
            tmp_sdk = Path(tmp) / "sdkconfig"
            tmp_sdk.write_text('CONFIG_PRG32_DEFAULT_PIN_PROFILE="prg32_pcb1_esp32c6devkit_ili9341_uda1334a"\n',
                               encoding="utf-8")
            with mock.patch("prg32.esp32c6.build_esp32c6.ESP32C6_SDKCONFIG", str(tmp_sdk)):
                with mock.patch("prg32.esp32c6.build_esp32c6.ROOT_DIR", Path(tmp)):
                    args = argparse.Namespace(pin_profile="", debug=False)
                    defaults = get_esp32c6_sdkconfig_defaults(args)
                    self.assertIn("sdkconfig.pins.prg32_pcb1_esp32c6devkit_ili9341_uda1334a", defaults)

    def test_get_esp32c6_sdkconfig_defaults_custom_profile(self) -> None:
        from prg32.esp32c6.build_esp32c6 import get_esp32c6_sdkconfig_defaults
        with tempfile.TemporaryDirectory() as tmp:
            tmp_sdk = Path(tmp) / "sdkconfig"
            tmp_sdk.write_text("CONFIG_PRG32_PIN_PROFILE_CUSTOM=y\n", encoding="utf-8")
            with mock.patch("prg32.esp32c6.build_esp32c6.ESP32C6_SDKCONFIG", str(tmp_sdk)):
                args = argparse.Namespace(pin_profile="", debug=False)
                defaults = get_esp32c6_sdkconfig_defaults(args)
                self.assertNotIn("sdkconfig.pins.", defaults)
    def test_cli_test_unit_only_skips_qemu_smoke_test(self) -> None:
        from prg32.prg32 import main
        with mock.patch("prg32.prg32.run_tests") as mock_run:
            main(["test", "--unit-only"])
            self.assertTrue(mock_run.call_args[0][0].unit_only)
        with mock.patch("prg32.utilities.tests_runner.subprocess.check_call") as check_call, \
             mock.patch("prg32.utilities.tests_runner.log_ok"), \
             mock.patch("prg32.utilities.tests_runner.log_info"), \
             mock.patch("prg32.utilities.tests_runner.step"):
            from prg32.utilities.tests_runner import run_tests
            run_tests(argparse.Namespace(unit_only=True))
            self.assertEqual(check_call.call_count, 1)
            self.assertIn("unittest", check_call.call_args[0][0])

    def test_qemu_smoke_step_failure_stops_the_test(self) -> None:
        import sys
        from prg32.qemu import smoke_test
        with mock.patch("prg32.qemu.smoke_test.die", side_effect=SystemExit(1)) as die:
            with self.assertRaises(SystemExit):
                smoke_test.run_step("failing", sys.executable, "-c", "raise SystemExit(3)")
            self.assertIn("failing failed", die.call_args[0][0])

    def test_qemu_smoke_stops_when_qemu_exits_during_boot(self) -> None:
        from prg32.qemu import smoke_test
        process = mock.Mock(returncode=1)
        process.poll.return_value = 1
        with mock.patch("prg32.qemu.smoke_test.die", side_effect=SystemExit(1)) as die:
            with self.assertRaises(SystemExit):
                smoke_test.wait_for_hello(process)
            self.assertIn("QEMU exited with code 1", die.call_args[0][0])

    def test_enable_ccache_respects_an_explicit_choice(self) -> None:
        from prg32.utilities.environment_check import enable_ccache
        with mock.patch.dict("os.environ", {"IDF_CCACHE_ENABLE": "0"}), \
             mock.patch("prg32.utilities.environment_check.shutil.which", return_value="/usr/bin/ccache"):
            enable_ccache()
            import os
            self.assertEqual(os.environ["IDF_CCACHE_ENABLE"], "0")
        with mock.patch.dict("os.environ", {}, clear=True), \
             mock.patch("prg32.utilities.environment_check.shutil.which", return_value=None):
            enable_ccache()
            import os
            self.assertNotIn("IDF_CCACHE_ENABLE", os.environ)

    def test_cli_build_flags_and_order(self) -> None:
        from prg32.prg32 import main
        with mock.patch("prg32.prg32.build_esp32c6") as mock_build:
            main(["esp32c6", "build", "-s", "-p", "breadboard1", "-d", "-e"])
            mock_build.assert_called_once()
            args = mock_build.call_args[0][0]
            self.assertTrue(args.skip_target)
            self.assertEqual(args.pin_profile, "breadboard1")
            self.assertTrue(args.debug)
            self.assertTrue(args.enable_heap_tracking)

        with mock.patch("prg32.prg32.build_and_flash_qemu") as mock_qemu:
            main(["qemu", "build", "-s", "-d", "-k"])
            mock_qemu.assert_called_once()
            args = mock_qemu.call_args[0][0]
            self.assertTrue(args.skip_target)
            self.assertTrue(args.debug)
            self.assertTrue(args.no_erase_sdkconfig)

        with mock.patch("prg32.prg32.build_esp32c6") as mock_build:
            main(["esp32c6", "build", "--keep-sdkconfig"])
            mock_build.assert_called_once()
            args = mock_build.call_args[0][0]
            self.assertTrue(args.no_erase_sdkconfig)

        with mock.patch("prg32.prg32.reset_esp32c6") as mock_reset:
            main(["esp32c6", "reset", "--no-erase-sdkconfig"])
            mock_reset.assert_called_once()
            args = mock_reset.call_args[0][0]
            self.assertTrue(args.no_erase_sdkconfig)

        with mock.patch("prg32.prg32.prepare_firmware_esp32c6") as mock_prep:
            main(["esp32c6", "prepare-firmware", "-k"])
            mock_prep.assert_called_once()
            args = mock_prep.call_args[0][0]
            self.assertTrue(args.no_erase_sdkconfig)

    def test_erase_sdkconfigs(self) -> None:
        from prg32.utilities.local_config import erase_sdkconfigs
        with tempfile.TemporaryDirectory() as tmp:
            tmp_root = Path(tmp)
            (tmp_root / "build-esp32c6").mkdir()
            (tmp_root / "build-qemu").mkdir()

            root_sdk = tmp_root / "sdkconfig"
            c6_sdk = tmp_root / "build-esp32c6" / "sdkconfig"
            qemu_sdk = tmp_root / "build-qemu" / "sdkconfig"

            with mock.patch("prg32.utilities.local_config.ROOT_DIR", tmp_root):
                root_sdk.write_text("test")
                c6_sdk.write_text("test")
                qemu_sdk.write_text("test")

                erase_sdkconfigs("esp32c6")
                self.assertFalse(root_sdk.exists())
                self.assertFalse(c6_sdk.exists())
                self.assertTrue(qemu_sdk.exists())

                root_sdk.write_text("test")
                erase_sdkconfigs("qemu")
                self.assertFalse(root_sdk.exists())
                self.assertFalse(qemu_sdk.exists())

    def test_keep_sdkconfig_disables_erasure(self) -> None:
        from prg32.qemu.build_qemu import build_qemu
        import argparse
        with mock.patch("prg32.qemu.build_qemu.erase_sdkconfigs") as mock_erase:
            with mock.patch("prg32.qemu.build_qemu.set_target_qemu"):
                with mock.patch("prg32.qemu.build_qemu.apply_local_config_to_sdkconfig"):
                    with mock.patch("subprocess.check_call"):
                        with mock.patch("pathlib.Path.exists", return_value=True):
                            args = argparse.Namespace(skip_target=False, debug=False, no_erase_sdkconfig=True)
                            build_qemu(args)
                            mock_erase.assert_not_called()

                            args_normal = argparse.Namespace(skip_target=False, debug=False, no_erase_sdkconfig=False)
                            build_qemu(args_normal)
                            mock_erase.assert_called_once_with("qemu")

    def test_qemu_chip_option_selects_the_machine_build(self) -> None:
        from prg32.prg32 import main
        with mock.patch("prg32.prg32.build_and_flash_qemu") as mock_qemu:
            main(["qemu", "build"])
            self.assertEqual(mock_qemu.call_args[0][0].chip, "esp32c3")
        with mock.patch("prg32.prg32.build_and_flash_qemu") as mock_qemu:
            main(["qemu", "build", "--chip", "esp32c6", "-s", "-k"])
            args = mock_qemu.call_args[0][0]
            self.assertEqual(args.chip, "esp32c6")
            self.assertTrue(args.skip_target)
        with mock.patch("prg32.prg32.launch_qemu") as mock_run:
            main(["qemu", "run", "--chip", "esp32c6", "--no-audio"])
            self.assertEqual(mock_run.call_args[0][0].chip, "esp32c6")
        with mock.patch("prg32.prg32.upload_qemu") as mock_upload:
            main(["qemu", "upload", "game.prg32", "--chip", "esp32c6"])
            args = mock_upload.call_args[0][0]
            self.assertEqual(args.chip, "esp32c6")
            self.assertIsNone(args.flash)

    def test_qemu_targets_keep_each_chip_in_its_own_build(self) -> None:
        from prg32.utilities.env_variables import QEMU_IMAGE, QEMU_SDKCONFIG_DEFAULTS, qemu_target
        c3 = qemu_target("esp32c3")
        c6 = qemu_target("esp32c6")
        # The ESP32-C3 machine keeps the paths every existing script uses.
        self.assertEqual(c3["image"], QEMU_IMAGE)
        self.assertEqual(c3["sdkconfig_defaults"], QEMU_SDKCONFIG_DEFAULTS)
        self.assertEqual(c6["build_dir"], "build-qemu-esp32c6")
        self.assertEqual(c6["image"], "build-qemu-esp32c6/qemu_flash.bin")
        self.assertEqual(c6["sdkconfig_defaults"].split(";"), [
            "profiles/sdkconfig.defaults",
            "profiles/sdkconfig.defaults.esp32c6",
            "profiles/sdkconfig.defaults.qemu",
        ])
        with self.assertRaises(SystemExit):
            qemu_target("esp32p4")

    def test_qemu_binary_comes_from_prg32_qemu(self) -> None:
        from prg32.utilities.env_variables import qemu_binary
        with mock.patch.dict("os.environ", {}, clear=True):
            self.assertEqual(qemu_binary(), "qemu-system-riscv32")
        with mock.patch.dict("os.environ", {"PRG32_QEMU": "/opt/qemu/bin/qemu-system-riscv32"}):
            self.assertEqual(qemu_binary(), "/opt/qemu/bin/qemu-system-riscv32")

    def test_qemu_machine_args_per_chip(self) -> None:
        from prg32.qemu.launch_qemu import qemu_machine_args
        c3 = qemu_machine_args("esp32c3", "flash.bin", "efuse.bin")
        self.assertEqual(c3[:2], ["-M", "esp32c3"])
        self.assertIn("driver=nvram.esp32c3.efuse,property=drive,value=efuse", c3)
        self.assertIn("driver=timer.esp32c3.timg,property=wdt_disable,value=true", c3)
        # The ESP32-C6 machine boots without an eFuse image, watchdogs on.
        c6 = qemu_machine_args("esp32c6", "flash.bin", "efuse.bin")
        self.assertEqual(c6, ["-M", "esp32c6", "-m", "4M", "-drive", "file=flash.bin,if=mtd,format=raw"])

    def test_erase_sdkconfigs_for_the_qemu_esp32c6_build(self) -> None:
        from prg32.utilities.local_config import erase_sdkconfigs
        with tempfile.TemporaryDirectory() as tmp:
            tmp_root = Path(tmp)
            for name in ("build-qemu", "build-qemu-esp32c6"):
                (tmp_root / name).mkdir()
                (tmp_root / name / "sdkconfig").write_text("test")
            with mock.patch("prg32.utilities.local_config.ROOT_DIR", tmp_root):
                erase_sdkconfigs("qemu-esp32c6")
            self.assertFalse((tmp_root / "build-qemu-esp32c6" / "sdkconfig").exists())
            self.assertTrue((tmp_root / "build-qemu" / "sdkconfig").exists())


if __name__ == "__main__":
    unittest.main()
