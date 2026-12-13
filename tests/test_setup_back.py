"""Every setup menu offers BACK as a choice, not only as the B button.

A player without a B button in reach, or new to the console, can always leave
a menu by choosing BACK. Builds without Wi-Fi (QEMU, the ESP32-P4) open a
screen that says so instead of ignoring WIFI SETUP.

Every screen also shows its way on: key hints sit inside the 320x200 game area
(text below y=200 is never drawn on any target), message screens end with
A/B CONTINUE, and the READY screen shown without a cartridge opens setup again.
"""

from __future__ import annotations

import re
import unittest
from pathlib import Path

from test_setup_takeover import COMPONENT, ROOT, function_body

# Files that draw setup or firmware screens with prg32_gfx_text8().
SCREEN_FILES = (
    "prg32_system.c",
    "prg32_setup_store.c",
    "prg32_setup_multiplayer.c",
    "prg32_wifi.c",
    "prg32_keyboard.c",
    "prg32_http_scores.c",
)
GAME_H = 200

# Menus whose rows the player chooses from; each must draw a BACK row.
MENUS = {
    "prg32_system.c": (
        "cartridge_context_menu",
        "cartridge_picker",
        "default_cartridge_picker",
        "audio_menu",
        "developer_menu",  # "SAVE AND BACK"
        "about_menu",
        "settings_menu",
        "sd_cart_menu",
        "sd_card_menu",
    ),
    "prg32_setup_store.c": ("prg32_setup_store_run", "draw_store_list"),
    "prg32_setup_multiplayer.c": ("prg32_setup_multiplayer_run",),
    "prg32_wifi.c": ("choose_mode", "choose_ssid", "forget_network_menu", "wifi_unavailable_screen"),
}


def menu_body(file_name: str, name: str) -> str:
    source = (COMPONENT / file_name).read_text(encoding="utf-8")
    body = function_body(source, name)
    # The labels of some menus are a table just above the function.
    table = re.search(rf"static const char \*const \w+\[\] = \{{[^}}]*\}};\s*\n[^\n]*\b{name}\(", source)
    return body + (table.group(0) if table else "")


class SetupBackTests(unittest.TestCase):
    def test_every_menu_draws_a_back_row(self) -> None:
        for file_name, functions in MENUS.items():
            for name in functions:
                with self.subTest(menu=name):
                    self.assertRegex(menu_body(file_name, name), r'"(?:> |  )?(?:SAVE AND )?BACK"')

    def test_start_leaves_the_installed_screen_for_the_main_menu(self) -> None:
        # After a Store download, START/SELECT returns to the main menu
        # (run_detail returns 1 without loading), A runs the game, B goes back.
        body = function_body((COMPONENT / "prg32_setup_store.c").read_text(encoding="utf-8"), "run_detail")
        installed = body[body.index('"INSTALLED", PRG32_COLOR_GREEN'):]
        select = installed[installed.index("if (run_input & PRG32_BTN_SELECT)"):]
        select = select[:select.index("}")]
        self.assertIn("return 1;", select)
        self.assertNotIn("prg32_cart_select_slot", select)
        run_now = installed[installed.index("if (run_input & PRG32_BTN_A)"):]
        self.assertIn("prg32_cart_select_slot(slot);", run_now[:run_now.index("}")])
        self.assertIn("START/SELECT  MAIN MENU", installed)

    def test_builds_without_wifi_open_a_screen(self) -> None:
        source = (COMPONENT / "prg32_wifi.c").read_text(encoding="utf-8")
        stub = source[source.index("static void wifi_unavailable_screen"):]
        body = function_body(stub, "prg32_wifi_setup_run")
        self.assertIn("wifi_unavailable_screen();", body)
        self.assertIn("WIFI IS NOT AVAILABLE", function_body(stub, "wifi_unavailable_screen"))


class SetupHintVisibleTests(unittest.TestCase):
    def test_hint_row_is_inside_the_game_area(self) -> None:
        config = (ROOT / "main" / "prg32_config.h").read_text(encoding="utf-8")
        hint_y = int(re.search(r"#define PRG32_SETUP_HINT_Y (\d+)", config).group(1))
        self.assertLessEqual(hint_y + 8, GAME_H)
        prg32_h = (ROOT / "components" / "prg32" / "include" / "prg32.h").read_text(encoding="utf-8")
        self.assertIn(f"#define PRG32_GAME_H {GAME_H}", prg32_h)

    def test_no_text_is_drawn_below_the_game_area(self) -> None:
        # A literal row whose 8 pixels do not fit above y=200 is clipped away.
        call = re.compile(r"prg32_gfx_text8\(\s*[^,]+,\s*(\d+)\s*,")
        for file_name in SCREEN_FILES:
            source = (COMPONENT / file_name).read_text(encoding="utf-8")
            for match in call.finditer(source):
                with self.subTest(file=file_name, y=match.group(1)):
                    self.assertLessEqual(int(match.group(1)) + 8, GAME_H)

    def test_message_screens_end_with_continue(self) -> None:
        helpers = {
            "prg32_system.c": "show_setup_message",
            "prg32_setup_store.c": "store_notice",
            "prg32_setup_multiplayer.c": "show_message",
        }
        for file_name, name in helpers.items():
            with self.subTest(helper=name):
                body = function_body((COMPONENT / file_name).read_text(encoding="utf-8"), name)
                self.assertIn("prg32_setup_wait_continue(", body)
        picker = function_body((COMPONENT / "prg32_system.c").read_text(encoding="utf-8"),
                               "cartridge_picker")
        empty = picker[:picker.index("if (count == 1 && !force_choice)")]
        self.assertIn("prg32_setup_wait_continue(0);", empty)
        wait = function_body((COMPONENT / "prg32_system.c").read_text(encoding="utf-8"),
                             "prg32_setup_wait_continue")
        self.assertIn('"A/B CONTINUE"', wait)
        self.assertIn("prg32_setup_interrupted()", wait)
        self.assertIn("PRG32_SETUP_HINT_Y", wait)

    def test_store_progress_lines_are_short(self) -> None:
        # wait_and_show() is only for progress; results go through store_notice().
        source = (COMPONENT / "prg32_setup_store.c").read_text(encoding="utf-8")
        for match in re.finditer(r"wait_and_show\(\"([^\"]+)\", (\d+)\);", source):
            with self.subTest(line=match.group(1)):
                self.assertTrue(match.group(1).endswith("..."))
                self.assertLessEqual(int(match.group(2)), 10)


class StoreWithoutNetworkTests(unittest.TestCase):
    def test_browse_needs_a_network_interface(self) -> None:
        # QEMU has no interface until multiplayer starts its Ethernet; the
        # catalog request would abort in lwIP ("Invalid mbox").
        body = function_body((COMPONENT / "prg32_setup_store.c").read_text(encoding="utf-8"),
                             "prg32_setup_store_browse_run")
        guard = body.index("esp_netif_get_nr_of_ifs() == 0")
        self.assertLess(guard, body.index("fetch_catalog("))
        self.assertIn('store_notice("UNAVAILABLE: NO NETWORK", 0);', body[guard:guard + 200])


class ReadyScreenTests(unittest.TestCase):
    def test_ready_screen_opens_setup(self) -> None:
        main = (ROOT / "main" / "main.c").read_text(encoding="utf-8")
        screen = function_body(main, "prg32_show_ready_screen")
        self.assertIn("PRESS A OR START TO OPEN SETUP", screen)
        wants = function_body(main, "prg32_ready_screen_wants_setup")
        self.assertIn("MENU_ACCEPT", wants)
        loop = function_body(main, "app_main")
        idle = loop[loop.index("if (prg32_ready_screen_wants_setup(&ready_last_keys))"):]
        self.assertIn("prg32_setup_request();", idle[:idle.index("}")])
        # The READY screen is drawn whenever no cartridge is loaded, also after
        # setup returns without one.
        self.assertIn("ready_screen_shown = false;", loop[loop.index("prg32_setup_run();"):])


if __name__ == "__main__":
    unittest.main()
