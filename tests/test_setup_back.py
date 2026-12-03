"""Every setup menu offers BACK as a choice, not only as the B button.

A player without a B button in reach, or new to the console, can always leave
a menu by choosing BACK. Builds without Wi-Fi (QEMU, the ESP32-P4) open a
screen that says so instead of ignoring WIFI SETUP.
"""

from __future__ import annotations

import re
import unittest
from pathlib import Path

from test_setup_takeover import COMPONENT, function_body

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


if __name__ == "__main__":
    unittest.main()
