"""The microSD card (ESP32-P4, 2026-12-13, docs/hardware/sd_card.md).

No card is needed: the name rules are compiled and run on the host with
sanitizers, and the rest are source and configuration checks. The card is
built into every ESP32-P4 pin profile and no other, it is never formatted, a
cartridge's files close when another cartridge loads, the nine ABI calls are
wired on every target, and setup, the Store and the HTTP API reach it.
"""

import re
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

from prg32.utilities.pin_profiles import PIN_PROFILE_TARGETS

ROOT = Path(__file__).resolve().parents[1]
FIRMWARE = ROOT / "components" / "prg32"
PROFILES = ROOT / "profiles"
SD_C = (FIRMWARE / "prg32_sd.c").read_text(encoding="utf-8")


def function_body(source: str, signature: str) -> str:
    start = source.index(signature)
    depth = 0
    for i in range(source.index("{", start), len(source)):
        if source[i] == "{":
            depth += 1
        elif source[i] == "}":
            depth -= 1
            if depth == 0:
                return source[start:i + 1]
    raise AssertionError(f"unbalanced body: {signature}")


def settings(name: str) -> dict[str, str]:
    values = {}
    for line in (PROFILES / name).read_text(encoding="utf-8").splitlines():
        unset = re.match(r"#\s*(CONFIG_\w+) is not set", line)
        if unset:
            values[unset.group(1)] = "n"
        elif line.startswith("CONFIG_"):
            key, _, value = line.partition("=")
            values[key] = value
    return values


class NameRulesTest(unittest.TestCase):
    """tests/sd_names/sd_names_test.c against prg32_sd_names.c."""

    def test_name_rules_on_the_host(self) -> None:
        cc = shutil.which("cc")
        if not cc:
            self.skipTest("no C compiler")
        flags = ["-std=c11", "-Wall", "-Wextra", "-Werror", "-pedantic",
                 "-Wconversion", "-Wsign-conversion"]
        with tempfile.TemporaryDirectory() as tmp:
            binary = Path(tmp) / "sd_names_test"
            sources = [str(ROOT / "tests" / "sd_names" / "sd_names_test.c"),
                       str(FIRMWARE / "prg32_sd_names.c")]
            build = [cc, *flags, "-fsanitize=address,undefined", f"-I{FIRMWARE}",
                     *sources, "-o", str(binary)]
            if subprocess.run(build, capture_output=True).returncode != 0:
                # Some hosts have no sanitizer runtime: build plainly then.
                build = [cc, *flags, f"-I{FIRMWARE}", *sources, "-o", str(binary)]
                result = subprocess.run(build, capture_output=True, text=True)
                self.assertEqual(result.returncode, 0, result.stderr)
            run = subprocess.run([str(binary)], capture_output=True, text=True)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)


class ConfigurationTest(unittest.TestCase):
    def test_every_p4_profile_and_no_other_builds_the_card(self) -> None:
        p4_profiles = sorted(name for name, chip in PIN_PROFILE_TARGETS.items() if chip == "esp32p4")
        self.assertIn("waveshare_none_esp32p4devkit_ili9341_es8311", p4_profiles)
        self.assertIn("waveshare_none_esp32p4devkit_lt8912b_es8311", p4_profiles)
        reference = None
        for profile in p4_profiles:
            p4 = settings(f"sdkconfig.pins.{profile}")
            self.assertEqual(p4.get("CONFIG_PRG32_SD_CARD"), "y", profile)
            # SDMMC slot 0: the P4's own pins (slot 1 belongs to ESP-Hosted).
            self.assertEqual(p4.get("CONFIG_PRG32_SD_SLOT"), "0", profile)
            self.assertEqual(p4.get("CONFIG_PRG32_SD_LDO_CHANNEL"), "4", profile)
            # The DEV-KIT has one socket: its profiles set it up alike. Other
            # boards (the Olimex ESP32-P4-PC switches the card's supply on
            # GPIO45) differ only where their schematic does.
            if "_esp32p4devkit_" not in profile:
                continue
            card = {key: value for key, value in p4.items() if key.startswith("CONFIG_PRG32_SD_")}
            if reference is None:
                reference = card
            self.assertEqual(card, reference, profile)
        for name in sorted(PROFILES.glob("sdkconfig.pins.*")):
            if name.name.removeprefix("sdkconfig.pins.") not in p4_profiles:
                self.assertNotEqual(settings(name.name).get("CONFIG_PRG32_SD_CARD"), "y", name)
        kconfig = (FIRMWARE / "Kconfig").read_text(encoding="utf-8")
        block = kconfig[kconfig.index("config PRG32_SD_CARD\n"):]
        block = block[:block.index("\nconfig ", 1)]
        self.assertIn("depends on SOC_SDMMC_HOST_SUPPORTED", block)
        self.assertIn("default n", block)

    def test_fat_names_are_long_and_utf8_on_the_p4(self) -> None:
        p4 = settings("sdkconfig.defaults.esp32p4")
        self.assertEqual(p4.get("CONFIG_FATFS_LFN_HEAP"), "y")
        self.assertEqual(p4.get("CONFIG_FATFS_API_ENCODING_UTF_8"), "y")
        self.assertGreater(int(p4.get("CONFIG_FATFS_FS_LOCK", "0")), 0)

    def test_releasing_the_card_never_stops_the_shared_controller(self) -> None:
        # ESP-Hosted's Wi-Fi shares the SDMMC controller; ESP-IDF's default
        # release stops it when it counts no other slot (a boot loop on the
        # P4 with an empty socket, 2026-12-13).
        self.assertIn("host.deinit_p = release_slot_keep_host;", SD_C)
        hook = function_body(SD_C, "static esp_err_t release_slot_keep_host(")
        self.assertIn("state.num_of_init_slots <= 1", hook)
        self.assertLess(hook.index("return ESP_OK;"), hook.index("sdmmc_host_deinit_slot(slot)"))
        self.assertNotIn("sdmmc_host_deinit()", SD_C)

    def test_the_card_is_never_formatted(self) -> None:
        self.assertIn(".format_if_mount_failed = false", SD_C)
        self.assertNotIn("esp_vfs_fat_sdcard_format", SD_C)
        self.assertNotIn("f_mkfs", SD_C)


class FirmwareTest(unittest.TestCase):
    def test_both_builds_define_every_abi_call(self) -> None:
        public = (FIRMWARE / "include" / "prg32.h").read_text(encoding="utf-8")
        exports = (FIRMWARE / "prg32_abi_exports.c").read_text(encoding="utf-8")
        card, stubs = SD_C.split("#else /* !CONFIG_PRG32_SD_CARD", 1)
        for name in ("available", "open", "read", "write", "seek", "close",
                     "size", "delete", "list"):
            call = f"prg32_sd_{name}("
            self.assertIn(call, public)
            self.assertIn(f"prg32_sd_{name}", exports)
            self.assertRegex(card, rf"\bint prg32_sd_{name}\(")
            self.assertRegex(stubs, rf"\bint prg32_sd_{name}\(")
        self.assertIn("PRG32_SD_ERR_UNAVAILABLE", stubs)

    def test_a_cartridges_files_close_when_another_loads(self) -> None:
        cart = (FIRMWARE / "prg32_cart.c").read_text(encoding="utf-8")
        self.assertIn("prg32_sd_files_close_all();", function_body(cart, "static int load_image_locked("))
        self.assertIn("prg32_sd_files_close_all();", function_body(cart, "void prg32_cart_unload("))

    def test_files_stay_in_the_cartridges_folder(self) -> None:
        # Every call that takes a name builds its path with app_file(), which
        # checks the name and puts it in PRG32/DATA/<the cartridge's folder>.
        app_file = function_body(SD_C, "static int app_file(")
        self.assertIn("prg32_sd_name_valid(", app_file)
        self.assertIn("app_dir(", app_file)
        for call in ("open", "size", "delete"):
            self.assertIn("app_file(name", function_body(SD_C, f"int prg32_sd_{call}(const char *name"))

    def test_the_card_lock_is_not_held_while_a_cartridge_runs(self) -> None:
        # prg32_sd_cart_load() takes and releases the lock; running comes after.
        load = function_body(SD_C, "int prg32_sd_cart_load(")
        self.assertEqual(load.count("lock_sd()") - load.count("unlock_sd()"), 1)
        self.assertGreater(load.rindex("unlock_sd();"), load.rindex("close_cart_locked("))
        run = function_body(SD_C, "int prg32_sd_cart_run(")
        self.assertNotIn("lock_sd(", run)
        self.assertLess(run.index("prg32_sd_cart_load("), run.index("prg32_cart_run_owned_image("))

    def test_a_cartridge_starts_one_of_the_card_after_it_returns(self) -> None:
        cart = (FIRMWARE / "prg32_cart.c").read_text(encoding="utf-8")
        body = function_body(cart, "int prg32_cart_card_run(")
        # Checked before the caller hears that it worked, and not loaded over
        # the code that is making the call.
        self.assertLess(body.index("prg32_cart_check_image("), body.index("g_entry_task =="))
        self.assertLess(body.index("g_switch_image = image;"), body.index("prg32_cart_run_owned_image("))
        entry = function_body(cart, "static int call_entry(")
        self.assertLess(entry.index("unlock_cart();\n    if (g_switch_image)"),
                        entry.index("prg32_cart_run_owned_image("))

    def test_boot_mounts_the_card_after_the_saves(self) -> None:
        system = (FIRMWARE / "prg32_system.c").read_text(encoding="utf-8")
        init = function_body(system, "void prg32_init(")
        self.assertLess(init.index("prg32_save_init();"), init.index("prg32_sd_init();"))


class UserInterfaceTest(unittest.TestCase):
    def test_setup_lists_the_card_only_when_built(self) -> None:
        system = (FIRMWARE / "prg32_system.c").read_text(encoding="utf-8")
        self.assertRegex(system, r"if \(prg32_sd_built\(\)\) \{\s*options\[option_count\+\+\] = \(setup_option_t\)\{\s*SETUP_OPTION_SD_CARD")
        menu = function_body(system, "static int sd_card_menu(")
        for text in ("UNMOUNT CARD", "BACK", "prg32_sd_cart_run(", "free(entries);"):
            self.assertIn(text, menu)
        actions = function_body(system, "static cart_action_result_t sd_cart_menu(")
        for text in ("RUN FROM CARD", "COPY TO SLOT", "DELETE FROM CARD", "setup_confirm("):
            self.assertIn(text, actions)

    def test_the_store_downloads_to_the_card(self) -> None:
        store = (FIRMWARE / "prg32_setup_store.c").read_text(encoding="utf-8")
        download = function_body(store, "static int stream_download_blocking(")
        self.assertIn("prg32_sd_cart_save(", download)
        # The card gets the image only after the whole download arrived.
        self.assertLess(download.index("validate_download_header("), download.index("prg32_sd_cart_save("))
        detail = function_body(store, "static int run_detail(")
        self.assertIn("prg32_sd_built() ? 1 : 0", detail)

    def test_http_routes(self) -> None:
        http = (FIRMWARE / "prg32_http_games.c").read_text(encoding="utf-8")
        self.assertRegex(http, r'\.uri = "/api/sd",\s*\.method = HTTP_GET,\s*\.handler = get_sd')
        self.assertRegex(http, r'\.uri = "/api/sd",\s*\.method = HTTP_POST,\s*\.handler = post_sd')
        post = function_body(http, "static esp_err_t post_sd(")
        for action in ("mount", "unmount", "run", "copy", "delete", "upload"):
            self.assertIn(f'strcmp(action, "{action}")', post)


if __name__ == "__main__":
    unittest.main()
