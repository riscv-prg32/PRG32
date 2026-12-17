#include "prg32_heap.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "prg32.h"
#include "prg32_buzzer.h"
#include "prg32_input_frame.h"
#include "prg32_led_internal.h"
#include "prg32_config.h"
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static volatile bool g_setup_requested;
/* True while setup_menu() owns the screen. The on-screen keyboard and Wi-Fi
 * setup are also called by cartridges, where a loaded cartridge is normal. */
static bool g_setup_open;

void prg32_display_init(void);
void prg32_display_log_memory(const char *checkpoint);
void prg32_input_init(void);
void prg32_abi_exports_keep(void);

#ifdef CONFIG_HEAP_TASK_TRACKING
#include "esp_heap_caps.h"
#include "prg32_port.h"

typedef struct {
  const char *name;
  int32_t diff_bytes;
} prg32_boot_checkpoint_t;

#define MAX_BOOT_CHECKPOINTS 16
static prg32_boot_checkpoint_t g_boot_checkpoints[MAX_BOOT_CHECKPOINTS];
static size_t g_boot_checkpoint_count = 0;
static uint32_t g_last_boot_mem = 0;

#define PRG32_MEM_CHECKPOINT(name_str)                                         \
  do {                                                                         \
    uint32_t current_mem = heap_caps_get_free_size(prg32_heap_caps(MALLOC_CAP_8BIT)); \
    if (g_last_boot_mem != 0 &&                                                \
        g_boot_checkpoint_count < MAX_BOOT_CHECKPOINTS) {                      \
      g_boot_checkpoints[g_boot_checkpoint_count].name = name_str;             \
      g_boot_checkpoints[g_boot_checkpoint_count].diff_bytes =                 \
          (int32_t)g_last_boot_mem - (int32_t)current_mem;                     \
      g_boot_checkpoint_count++;                                               \
    }                                                                          \
    g_last_boot_mem = current_mem;                                             \
  } while (0)

size_t
prg32_system_get_boot_checkpoints(prg32_boot_checkpoint_t **out_checkpoints) {
  if (out_checkpoints) {
    *out_checkpoints = g_boot_checkpoints;
  }
  return g_boot_checkpoint_count;
}
#else
#define PRG32_MEM_CHECKPOINT(name)                                             \
  do {                                                                         \
  } while (0)
#endif

#include "prg32_settings.h"
#include "prg32_ethernet.h"
#include "prg32_port.h"
#include "prg32_sd.h"

#ifndef PRG32_BOOT_SETUP_MODE
#define PRG32_BOOT_SETUP_MODE 1
#endif

#ifndef CONFIG_PRG32_AUDIO_ENABLED
#define CONFIG_PRG32_AUDIO_ENABLED 0
#endif

#ifndef CONFIG_PRG32_AUDIO_I2S_BCLK_GPIO
#define CONFIG_PRG32_AUDIO_I2S_BCLK_GPIO -1
#endif

#ifndef CONFIG_PRG32_AUDIO_I2S_LRCLK_GPIO
#define CONFIG_PRG32_AUDIO_I2S_LRCLK_GPIO -1
#endif

#ifndef CONFIG_PRG32_AUDIO_I2S_DATA_GPIO
#define CONFIG_PRG32_AUDIO_I2S_DATA_GPIO -1
#endif

#ifndef CONFIG_PRG32_AUDIO_I2S_SD_GPIO
#define CONFIG_PRG32_AUDIO_I2S_SD_GPIO -1
#endif

#define SETUP_NAV (PRG32_BTN_UP | PRG32_BTN_DOWN)
#define SETUP_ADJUST (PRG32_BTN_LEFT | PRG32_BTN_RIGHT)
#define SETUP_KEYS (MENU_ACCEPT | MENU_CANCEL | SETUP_NAV | SETUP_ADJUST)

typedef enum {
  SETUP_OPTION_RUN_CART,
  SETUP_OPTION_DEFAULT_CART,
  SETUP_OPTION_SD_CARD,
  SETUP_OPTION_SETTINGS,
  SETUP_OPTION_STORE_BROWSE,
  SETUP_OPTION_ABOUT,
  SETUP_OPTION_EXIT,
} setup_option_id_t;

typedef struct {
  setup_option_id_t id;
  const char *label;
} setup_option_t;

static int draw_setup_status(int y) {
  const char *ssid = prg32_wifi_current_ssid();
  prg32_gfx_text8(8, y, "IP:", PRG32_COLOR_GREEN, 0);
  prg32_gfx_text8(40, y, prg32_wifi_current_ip(), PRG32_COLOR_GREEN, 0);
  y += 10;
  if (ssid && ssid[0]) {
    prg32_gfx_text8(8, y, "SSID:", PRG32_COLOR_GREEN, 0);
    prg32_gfx_text8(56, y, ssid, PRG32_COLOR_GREEN, 0);
    y += 10;
  }
  return y;
}

static unsigned long bytes_to_kib(size_t bytes) {
  return (unsigned long)((bytes + 1023u) / 1024u);
}

static size_t setup_available_cart_flash(void) {
  size_t available = 0;
  for (uint8_t slot = 0; slot < PRG32_CART_SLOT_COUNT; ++slot) {
    size_t slot_size = prg32_cart_slot_size(slot);
    prg32_cart_info_t info;
    if (slot_size == 0 || prg32_cart_get_slot_info(slot, &info) != 0) {
      continue;
    }
    if (!info.stored) {
      available += slot_size;
      continue;
    }
    size_t used = (size_t)info.code_size + (size_t)info.audio_size;
    if (used < slot_size) {
      available += slot_size - used;
    }
  }
  return available;
}

static int draw_setup_resources(int y) {
  char line[48];
  snprintf(line, sizeof(line), "RAM: %luK  CART FLASH: %luK",
           bytes_to_kib(prg32_heap_free()),
           bytes_to_kib(setup_available_cart_flash()));
  prg32_gfx_text8(8, y, line, PRG32_COLOR_YELLOW, 0);
  y += 10;
  snprintf(line, sizeof(line), "CART RAM: %luK",
           bytes_to_kib(prg32_cart_ram_size()));
  prg32_gfx_text8(8, y, line, PRG32_COLOR_YELLOW, 0);
  y += 10;
  return y;
}

/* The setup lists show at most this many rows at 14 pixels a row and
 * scroll to follow the choice. Eight slots and their extra rows fit
 * without scrolling, as before the ESP32-P4's 32 slots. */
#define CART_PICKER_ROWS 9  /* eight slots and BACK */
#define DEFAULT_PICKER_ROWS 10 /* eight slots, NO DEFAULT, and BACK */

/* The first row of a window of window_rows rows that shows the choice. */
static int list_first_row(int choice, int window_rows) {
  int first = choice - window_rows + 1;
  return first < 0 ? 0 : first;
}

static int stored_slots(uint8_t *slots, int max_slots) {
  int count = 0;
  for (uint8_t slot = 0; slot < PRG32_CART_SLOT_COUNT; ++slot) {
    prg32_cart_info_t info;
    if (prg32_cart_get_slot_info(slot, &info) == 0 && info.stored) {
      if (slots && count < max_slots) {
        slots[count] = slot;
      }
      count++;
    }
  }
  return count;
}

/* A message screen that ends with A/B CONTINUE. A confirmation passes the
 * time it stays up (it also continues on a key); a problem passes 0 and waits
 * for the player. */
static void show_setup_message(const char *title, const char *line,
                               uint16_t color, uint32_t ms) {
  prg32_gfx_clear(PRG32_COLOR_BLACK);
  prg32_gfx_text8(8, 8, title ? title : "PRG32 SETUP", PRG32_COLOR_WHITE, 0);
  prg32_gfx_text8(8, 40, line ? line : "", color, 0);
  draw_setup_status(96);
  prg32_setup_wait_continue(ms);
}

static int draw_cartridge_status(int y) {
  uint8_t slots[PRG32_CART_SLOT_COUNT];
  int count = stored_slots(slots, PRG32_CART_SLOT_COUNT);
  char line[64];
  snprintf(line, sizeof(line), "CARTRIDGES: %d", count);
  prg32_gfx_text8(8, y, line, PRG32_COLOR_CYAN, 0);
  y += 10;

  int default_slot = prg32_cart_default_slot();
  if (default_slot >= 0) {
    prg32_cart_info_t info;
    prg32_cart_get_slot_info((uint8_t)default_slot, &info);
    snprintf(line, sizeof(line), "DEFAULT: %s %.24s", info.slot_name,
             info.name[0] ? info.name : "(unnamed)");
  } else {
    snprintf(line, sizeof(line), "DEFAULT: NONE");
  }
  prg32_gfx_text8(8, y, line, PRG32_COLOR_CYAN, 0);
  y += 10;
  return y;
}

typedef enum {
  CART_ACTION_NONE,
  CART_ACTION_RUN,
  CART_ACTION_REFRESH,
} cart_action_result_t;

static cart_action_result_t cartridge_context_menu(uint8_t slot) {
  static const char *const actions[] = {
      "RUN CARTRIDGE",
      "RESET LOCAL SCOREBOARD",
      "REMOVE FROM SLOT",
      "BACK",
  };
  const int action_count = (int)(sizeof(actions) / sizeof(actions[0]));
  int choice = 0;
  prg32_cart_info_t info;
  prg32_cart_get_slot_info(slot, &info);

  prg32_input_wait_released(SETUP_KEYS);
  uint32_t last = 0;
  while (1) {
    if (prg32_setup_interrupted()) {
      return CART_ACTION_NONE;
    }
    uint32_t input = prg32_input_menu_live();
    if ((input & PRG32_BTN_UP) && !(last & PRG32_BTN_UP) && choice > 0) {
      choice--;
    }
    if ((input & PRG32_BTN_DOWN) && !(last & PRG32_BTN_DOWN) &&
        choice + 1 < action_count) {
      choice++;
    }
    if ((input & MENU_CANCEL) && !(last & MENU_CANCEL)) {
      prg32_input_wait_released(MENU_CANCEL);
      return CART_ACTION_NONE;
    }
    if ((input & MENU_ACCEPT) && !(last & MENU_ACCEPT)) {
      prg32_input_wait_released(MENU_ACCEPT);
      if (choice == 0) {
        return CART_ACTION_RUN;
      }
      if (choice == action_count - 1) {
        return CART_ACTION_NONE;
      }
      if (choice == 1) {
        int removed = prg32_score_reset_local(info.name[0] ? info.name : NULL);
        char line[48];
        snprintf(line, sizeof(line),
                 removed == 1 ? "1 SCORE REMOVED" : "%d SCORES REMOVED",
                 removed);
        show_setup_message("LOCAL SCOREBOARD", line, PRG32_COLOR_GREEN, 1000);
        return CART_ACTION_NONE;
      }
      if (prg32_cart_erase_slot(slot) == 0) {
        show_setup_message("RUN CARTRIDGE", "CARTRIDGE REMOVED",
                           PRG32_COLOR_GREEN, 1000);
        return CART_ACTION_REFRESH;
      }
      show_setup_message("RUN CARTRIDGE", prg32_cart_last_error(),
                         PRG32_COLOR_RED, 0);
      return CART_ACTION_NONE;
    }

    prg32_gfx_clear(PRG32_COLOR_BLACK);
    prg32_gfx_text8(8, 8, "CARTRIDGE MENU", PRG32_COLOR_WHITE, 0);
    prg32_gfx_text8(8, 28, info.slot_name, PRG32_COLOR_CYAN, 0);
    prg32_gfx_text8(72, 28, info.name[0] ? info.name : "(unnamed)",
                    PRG32_COLOR_WHITE, 0);
    for (int i = 0; i < action_count; ++i) {
      int y = 64 + i * 22;
      prg32_gfx_text8(24, y, actions[i], PRG32_COLOR_WHITE, 0);
      prg32_gfx_text8(8, y, i == choice ? ">" : " ", PRG32_COLOR_GREEN, 0);
    }
    prg32_gfx_text8(8, PRG32_SETUP_HINT_Y, "UP/DOWN CHOOSE  SELECT/A OK  B BACK",
                    PRG32_COLOR_CYAN, 0);
    prg32_gfx_present();
    last = input;
    vTaskDelay(pdMS_TO_TICKS(80));
  }
}

static int cartridge_picker(const char *title, bool force_choice) {
  uint8_t slots[PRG32_CART_SLOT_COUNT];
  int count = stored_slots(slots, PRG32_CART_SLOT_COUNT);
  if (count <= 0) {
    prg32_gfx_clear(PRG32_COLOR_BLACK);
    prg32_gfx_text8(8, 8, title ? title : "CARTRIDGES", PRG32_COLOR_WHITE, 0);
    prg32_gfx_text8(8, 40, "NO CARTRIDGE AVAILABLE", PRG32_COLOR_YELLOW, 0);
    prg32_gfx_text8(8, 64, "UPLOAD A GAME OVER WIFI", PRG32_COLOR_CYAN, 0);
    draw_setup_status(104);
    prg32_setup_wait_continue(0);
    return -1;
  }

  if (count == 1 && !force_choice) {
    return prg32_cart_select_slot(slots[0]);
  }

  int choice = 0;
  prg32_input_wait_released(SETUP_KEYS);
  uint32_t last = 0;
  while (1) {
    if (prg32_setup_interrupted()) {
      return -1;
    }
    uint32_t input = prg32_input_menu_live();
    if ((input & PRG32_BTN_UP) && !(last & PRG32_BTN_UP) && choice > 0) {
      choice--;
    }
    if ((input & PRG32_BTN_DOWN) && !(last & PRG32_BTN_DOWN) &&
        choice < count) {
      choice++;
    }
    /* The row after the slots is BACK: A or SELECT on it leaves. */
    if (choice == count && (input & MENU_ACCEPT) && !(last & MENU_ACCEPT)) {
      prg32_input_wait_released(MENU_ACCEPT);
      return -1;
    }
    if ((input & PRG32_BTN_SELECT) && !(last & PRG32_BTN_SELECT)) {
      cart_action_result_t action = cartridge_context_menu(slots[choice]);
      if (action == CART_ACTION_RUN) {
        return prg32_cart_select_slot(slots[choice]);
      }
      if (action == CART_ACTION_REFRESH) {
        count = stored_slots(slots, PRG32_CART_SLOT_COUNT);
        if (count <= 0) {
          return -1;
        }
        if (choice >= count) {
          choice = count - 1;
        }
      }
      last = 0;
      continue;
    }
    if ((input & PRG32_BTN_A) && !(last & PRG32_BTN_A)) {
      prg32_input_wait_released(PRG32_BTN_A);
      return prg32_cart_select_slot(slots[choice]);
    }
    if ((input & MENU_CANCEL) && !(last & MENU_CANCEL)) {
      prg32_input_wait_released(MENU_CANCEL);
      return -1;
    }

    prg32_gfx_clear(PRG32_COLOR_BLACK);
    prg32_gfx_text8(8, 8, title ? title : "SELECT CARTRIDGE", PRG32_COLOR_WHITE,
                    0);
    /* Rows are the stored slots, then BACK. CART_PICKER_ROWS of them fit
     * at 14 pixels per row above the status and the hint row (the ninth at
     * y=142, status from y=158); more scroll. */
    int first = list_first_row(choice, CART_PICKER_ROWS);
    for (int row = 0; row < CART_PICKER_ROWS && first + row <= count; ++row) {
      int i = first + row;
      int y = 30 + row * 14;
      prg32_gfx_text8(8, y, i == choice ? ">" : " ", PRG32_COLOR_GREEN, 0);
      if (i == count) {
        prg32_gfx_text8(24, y, "BACK", PRG32_COLOR_WHITE, 0);
        continue;
      }
      prg32_cart_info_t info;
      prg32_cart_get_slot_info(slots[i], &info);
      prg32_gfx_text8(24, y, info.slot_name, PRG32_COLOR_CYAN, 0);
      prg32_gfx_text8(80, y, info.name[0] ? info.name : "(unnamed)",
                      PRG32_COLOR_WHITE, 0);
    }
    draw_setup_status(158);
    prg32_gfx_text8(8, PRG32_SETUP_HINT_Y, "A RUN  SELECT MENU  B BACK",
                    PRG32_COLOR_CYAN, 0);
    prg32_gfx_present();
    last = input;
    vTaskDelay(pdMS_TO_TICKS(80));
  }
}

static int default_cartridge_picker(void) {
  uint8_t slots[PRG32_CART_SLOT_COUNT];
  int count = stored_slots(slots, PRG32_CART_SLOT_COUNT);
  if (count <= 0) {
    show_setup_message("DEFAULT CARTRIDGE", "NO CARTRIDGE AVAILABLE",
                       PRG32_COLOR_YELLOW, 0);
    return -1;
  }

  int default_slot = prg32_cart_default_slot();
  int choice = count;
  for (int i = 0; i < count; ++i) {
    if (slots[i] == default_slot) {
      choice = i;
    }
  }

  prg32_input_wait_released(SETUP_KEYS);
  uint32_t last = 0;
  while (1) {
    if (prg32_setup_interrupted()) {
      return -1;
    }
    uint32_t input = prg32_input_menu_live();
    if ((input & PRG32_BTN_UP) && !(last & PRG32_BTN_UP) && choice > 0) {
      choice--;
    }
    if ((input & PRG32_BTN_DOWN) && !(last & PRG32_BTN_DOWN) &&
        choice <= count) {
      choice++;
    }
    if ((input & MENU_CANCEL) && !(last & MENU_CANCEL)) {
      prg32_input_wait_released(MENU_CANCEL);
      return -1;
    }
    if ((input & MENU_ACCEPT) && !(last & MENU_ACCEPT)) {
      prg32_input_wait_released(MENU_ACCEPT);
      if (choice == count + 1) {
        return -1; /* BACK */
      }
      int rc = choice < count ? prg32_cart_set_default_slot(slots[choice])
                              : prg32_cart_set_default_slot(-1);
      show_setup_message("DEFAULT CARTRIDGE",
                         rc == 0 ? "DEFAULT SAVED" : prg32_cart_last_error(),
                         rc == 0 ? PRG32_COLOR_GREEN : PRG32_COLOR_RED,
                         rc == 0 ? 900 : 0);
      return rc;
    }

    prg32_gfx_clear(PRG32_COLOR_BLACK);
    prg32_gfx_text8(8, 8, "DEFAULT CARTRIDGE", PRG32_COLOR_WHITE, 0);
    /* Rows are the stored slots, NO DEFAULT, and BACK. DEFAULT_PICKER_ROWS
     * of them fit at 14 pixels per row (the tenth at y=156, status from
     * y=168, then the hint row); more scroll. */
    int first = list_first_row(choice, DEFAULT_PICKER_ROWS);
    for (int row = 0; row < DEFAULT_PICKER_ROWS && first + row <= count + 1;
         ++row) {
      int i = first + row;
      int y = 30 + row * 14;
      prg32_gfx_text8(8, y, i == choice ? ">" : " ", PRG32_COLOR_GREEN, 0);
      if (i == count) {
        prg32_gfx_text8(40, y, "NO DEFAULT", PRG32_COLOR_WHITE, 0);
        continue;
      }
      if (i == count + 1) {
        prg32_gfx_text8(40, y, "BACK", PRG32_COLOR_WHITE, 0);
        continue;
      }
      prg32_cart_info_t info;
      prg32_cart_get_slot_info(slots[i], &info);
      prg32_gfx_text8(24, y, slots[i] == default_slot ? "*" : " ",
                      PRG32_COLOR_YELLOW, 0);
      prg32_gfx_text8(40, y, info.slot_name, PRG32_COLOR_CYAN, 0);
      prg32_gfx_text8(96, y, info.name[0] ? info.name : "(unnamed)",
                      PRG32_COLOR_WHITE, 0);
    }
    draw_setup_status(168);
    prg32_gfx_text8(8, PRG32_SETUP_HINT_Y, "SELECT/A SAVE  B BACK",
                    PRG32_COLOR_CYAN, 0);
    prg32_gfx_present();
    last = input;
    vTaskDelay(pdMS_TO_TICKS(80));
  }
}

/* ---- MICROSD CARD (docs/hardware/sd_card.md) ----
 *
 * The cartridges of the card's PRG32/CARTS folder: A runs one from the card,
 * SELECT opens its menu (run, copy to a slot, delete). Built in only with
 * CONFIG_PRG32_SD_CARD (the ESP32-P4 waveshare_none_esp32p4devkit_ili9341_es8311 profile). */

/* "A YES  B NO" for a step that cannot be undone. Returns true for A. */
static bool setup_confirm(const char *title, const char *line) {
  prg32_input_wait_released(SETUP_KEYS);
  while (1) {
    if (prg32_setup_interrupted()) {
      return false;
    }
    prg32_gfx_clear(PRG32_COLOR_BLACK);
    prg32_gfx_text8(8, 8, title, PRG32_COLOR_WHITE, 0);
    prg32_gfx_text8(8, 40, line, PRG32_COLOR_YELLOW, 0);
    prg32_gfx_text8(8, PRG32_SETUP_HINT_Y, "A YES  B NO", PRG32_COLOR_CYAN, 0);
    prg32_gfx_present();
    uint32_t input = prg32_input_menu_live();
    if (input & PRG32_BTN_A) {
      prg32_input_wait_released(PRG32_BTN_A);
      return true;
    }
    if (input & MENU_CANCEL) {
      prg32_input_wait_released(MENU_CANCEL);
      return false;
    }
    vTaskDelay(pdMS_TO_TICKS(40));
  }
}

/* Choose a slot for a cartridge of the card and copy it there. Returns
 * true when the copy worked. */
static bool sd_copy_to_slot(const char *file) {
  uint8_t slot = 0;
  prg32_input_wait_released(SETUP_KEYS);
  while (1) {
    if (prg32_setup_interrupted()) {
      return false;
    }
    prg32_cart_info_t info;
    prg32_cart_get_slot_info(slot, &info);
    char line[48];
    prg32_gfx_clear(PRG32_COLOR_BLACK);
    prg32_gfx_text8(8, 8, "COPY TO SLOT", PRG32_COLOR_WHITE, 0);
    snprintf(line, sizeof(line), "%.38s", file);
    prg32_gfx_text8(8, 32, line, PRG32_COLOR_CYAN, 0);
    snprintf(line, sizeof(line), "Slot: %s", info.slot_name);
    prg32_gfx_text8(8, 64, line, PRG32_COLOR_WHITE, 0);
    snprintf(line, sizeof(line), info.stored ? "Replaces: %.26s" : "Slot is empty",
             info.name[0] ? info.name : "(unnamed)");
    prg32_gfx_text8(8, 80, line, info.stored ? PRG32_COLOR_YELLOW : PRG32_COLOR_GREEN, 0);
    prg32_gfx_text8(8, PRG32_SETUP_HINT_Y, "U/D SLOT  A COPY  B BACK", PRG32_COLOR_CYAN, 0);
    prg32_gfx_present();
    uint32_t input = prg32_input_menu_live();
    if (input & PRG32_BTN_UP) {
      slot = (uint8_t)((slot + PRG32_CART_SLOT_COUNT - 1) % PRG32_CART_SLOT_COUNT);
      prg32_input_wait_released(PRG32_BTN_UP);
    } else if (input & PRG32_BTN_DOWN) {
      slot = (uint8_t)((slot + 1) % PRG32_CART_SLOT_COUNT);
      prg32_input_wait_released(PRG32_BTN_DOWN);
    } else if (input & MENU_CANCEL) {
      prg32_input_wait_released(MENU_CANCEL);
      return false;
    } else if (input & PRG32_BTN_A) {
      prg32_input_wait_released(PRG32_BTN_A);
      prg32_gfx_clear(PRG32_COLOR_BLACK);
      prg32_gfx_text8(8, 8, "COPY TO SLOT", PRG32_COLOR_WHITE, 0);
      prg32_gfx_text8(8, 40, "COPYING...", PRG32_COLOR_CYAN, 0);
      prg32_gfx_present();
      if (prg32_sd_cart_copy(file, slot) == 0) {
        snprintf(line, sizeof(line), "COPIED TO %s", info.slot_name);
        show_setup_message("COPY TO SLOT", line, PRG32_COLOR_GREEN, 1200);
        return true;
      }
      show_setup_message("COPY TO SLOT", prg32_sd_last_error(), PRG32_COLOR_RED, 0);
      return false;
    }
    vTaskDelay(pdMS_TO_TICKS(40));
  }
}

static cart_action_result_t sd_cart_menu(const prg32_sd_cart_entry_t *entry) {
  static const char *const actions[] = {
      "RUN FROM CARD",
      "COPY TO SLOT",
      "DELETE FROM CARD",
      "BACK",
  };
  const int action_count = (int)(sizeof(actions) / sizeof(actions[0]));
  int choice = 0;
  prg32_input_wait_released(SETUP_KEYS);
  uint32_t last = 0;
  while (1) {
    if (prg32_setup_interrupted()) {
      return CART_ACTION_NONE;
    }
    uint32_t input = prg32_input_menu_live();
    if ((input & PRG32_BTN_UP) && !(last & PRG32_BTN_UP) && choice > 0) {
      choice--;
    }
    if ((input & PRG32_BTN_DOWN) && !(last & PRG32_BTN_DOWN) &&
        choice + 1 < action_count) {
      choice++;
    }
    if ((input & MENU_CANCEL) && !(last & MENU_CANCEL)) {
      prg32_input_wait_released(MENU_CANCEL);
      return CART_ACTION_NONE;
    }
    if ((input & MENU_ACCEPT) && !(last & MENU_ACCEPT)) {
      prg32_input_wait_released(MENU_ACCEPT);
      if (choice == 0) {
        return CART_ACTION_RUN;
      }
      if (choice == 1) {
        sd_copy_to_slot(entry->file);
        return CART_ACTION_NONE;
      }
      if (choice == 2) {
        if (setup_confirm("DELETE FROM CARD", entry->file)) {
          if (prg32_sd_cart_delete(entry->file) == 0) {
            show_setup_message("MICROSD CARD", "DELETED", PRG32_COLOR_GREEN, 1000);
            return CART_ACTION_REFRESH;
          }
          show_setup_message("MICROSD CARD", prg32_sd_last_error(), PRG32_COLOR_RED, 0);
        }
        return CART_ACTION_NONE;
      }
      return CART_ACTION_NONE; /* BACK */
    }

    char line[48];
    prg32_gfx_clear(PRG32_COLOR_BLACK);
    prg32_gfx_text8(8, 8, "MICROSD CARTRIDGE", PRG32_COLOR_WHITE, 0);
    snprintf(line, sizeof(line), "%.38s", entry->file);
    prg32_gfx_text8(8, 28, line, PRG32_COLOR_CYAN, 0);
    snprintf(line, sizeof(line), "%lu KB", (unsigned long)bytes_to_kib(entry->size));
    prg32_gfx_text8(8, 40, line, PRG32_COLOR_WHITE, 0);
    for (int i = 0; i < action_count; ++i) {
      int y = 64 + i * 22;
      prg32_gfx_text8(24, y, actions[i], PRG32_COLOR_WHITE, 0);
      prg32_gfx_text8(8, y, i == choice ? ">" : " ", PRG32_COLOR_GREEN, 0);
    }
    prg32_gfx_text8(8, PRG32_SETUP_HINT_Y, "UP/DOWN CHOOSE  SELECT/A OK  B BACK",
                    PRG32_COLOR_CYAN, 0);
    prg32_gfx_present();
    last = input;
    vTaskDelay(pdMS_TO_TICKS(80));
  }
}

/* Rows of cartridges on one screen of the card list. */
#define SD_LIST_ROWS 9

/* Returns 0 when a cartridge from the card was loaded, -1 otherwise. */
static int sd_card_menu(void) {
  if (!prg32_sd_mounted()) {
    prg32_gfx_clear(PRG32_COLOR_BLACK);
    prg32_gfx_text8(8, 8, "MICROSD CARD", PRG32_COLOR_WHITE, 0);
    prg32_gfx_text8(8, 40, "READING CARD...", PRG32_COLOR_CYAN, 0);
    prg32_gfx_present();
    if (prg32_sd_mount() != 0) {
      char line[48];
      snprintf(line, sizeof(line), "%s: %s", prg32_sd_status(),
               strcmp(prg32_sd_status(), "NOT FAT") == 0
                   ? "FORMAT IT FAT32 ON A PC"
                   : "INSERT A FAT CARD");
      show_setup_message("MICROSD CARD", line, PRG32_COLOR_YELLOW, 0);
      return -1;
    }
  }
  /* Up to 64 entries of 68 bytes: in PSRAM on the ESP32-P4, freed on leaving. */
  prg32_sd_cart_entry_t *entries =
      prg32_port_malloc_large(sizeof(*entries) * PRG32_SD_CART_LIST_MAX);
  if (!entries) {
    show_setup_message("MICROSD CARD", "NOT ENOUGH MEMORY", PRG32_COLOR_RED, 0);
    return -1;
  }
  int result = -1;
  int count = prg32_sd_cart_list(entries, PRG32_SD_CART_LIST_MAX);
  if (count < 0) {
    count = 0;
  }
  uint64_t total = 0, free_bytes = 0;
  prg32_sd_space(&total, &free_bytes);
  /* Rows: the cartridges, then UNMOUNT CARD, then BACK. */
  int choice = 0;
  prg32_input_wait_released(SETUP_KEYS);
  uint32_t last = 0;
  while (1) {
    if (prg32_setup_interrupted() || !prg32_sd_mounted()) {
      break;
    }
    int rows = count + 2;
    uint32_t input = prg32_input_menu_live();
    if ((input & PRG32_BTN_UP) && !(last & PRG32_BTN_UP) && choice > 0) {
      choice--;
    }
    if ((input & PRG32_BTN_DOWN) && !(last & PRG32_BTN_DOWN) && choice + 1 < rows) {
      choice++;
    }
    if ((input & MENU_CANCEL) && !(last & MENU_CANCEL)) {
      prg32_input_wait_released(MENU_CANCEL);
      break;
    }
    if (choice < count && (input & PRG32_BTN_SELECT) && !(last & PRG32_BTN_SELECT)) {
      cart_action_result_t action = sd_cart_menu(&entries[choice]);
      if (action == CART_ACTION_RUN) {
        if (prg32_sd_cart_run(entries[choice].file) == 0) {
          result = 0;
          break;
        }
        show_setup_message("MICROSD CARD", prg32_sd_last_error(), PRG32_COLOR_RED, 0);
      }
      if (action == CART_ACTION_REFRESH) {
        count = prg32_sd_cart_list(entries, PRG32_SD_CART_LIST_MAX);
        if (count < 0) {
          count = 0;
        }
        prg32_sd_space(&total, &free_bytes);
        if (choice > count + 1) {
          choice = count + 1;
        }
      }
      last = 0;
      continue;
    }
    if ((input & PRG32_BTN_A) && !(last & PRG32_BTN_A)) {
      prg32_input_wait_released(PRG32_BTN_A);
      if (choice < count) {
        if (prg32_sd_cart_run(entries[choice].file) == 0) {
          result = 0;
          break;
        }
        show_setup_message("MICROSD CARD", prg32_sd_last_error(), PRG32_COLOR_RED, 0);
        last = 0;
        continue;
      }
      if (choice == count) {
        prg32_sd_unmount();
        show_setup_message("MICROSD CARD",
                           prg32_sd_mounted() ? prg32_sd_last_error()
                                              : "THE CARD CAN BE TAKEN OUT",
                           prg32_sd_mounted() ? PRG32_COLOR_RED : PRG32_COLOR_GREEN, 0);
      }
      break; /* UNMOUNT CARD or BACK */
    }

    char line[48];
    prg32_gfx_clear(PRG32_COLOR_BLACK);
    snprintf(line, sizeof(line), "MICROSD CARD  %lu MB FREE",
             (unsigned long)(free_bytes / (1024u * 1024u)));
    prg32_gfx_text8(8, 8, line, PRG32_COLOR_WHITE, 0);
    if (count == 0) {
      prg32_gfx_text8(8, 24, "NO CARTRIDGES IN PRG32/CARTS", PRG32_COLOR_YELLOW, 0);
    }
    /* A window of SD_LIST_ROWS rows that follows the choice, 14 pixels a
     * row from y=40 (the last row at y=152, above the hint). */
    int first = choice - SD_LIST_ROWS + 1;
    if (first < 0) {
      first = 0;
    }
    for (int row = 0; row < SD_LIST_ROWS && first + row < rows; ++row) {
      int i = first + row;
      int y = 40 + row * 14;
      prg32_gfx_text8(8, y, i == choice ? ">" : " ", PRG32_COLOR_GREEN, 0);
      if (i < count) {
        snprintf(line, sizeof(line), "%-28.28s %5luK", entries[i].file,
                 (unsigned long)bytes_to_kib(entries[i].size));
        prg32_gfx_text8(24, y, line, PRG32_COLOR_WHITE, 0);
      } else if (i == count) {
        prg32_gfx_text8(24, y, "UNMOUNT CARD", PRG32_COLOR_CYAN, 0);
      } else {
        prg32_gfx_text8(24, y, "BACK", PRG32_COLOR_WHITE, 0);
      }
    }
    prg32_gfx_text8(8, PRG32_SETUP_HINT_Y, "A RUN  SELECT MENU  B BACK",
                    PRG32_COLOR_CYAN, 0);
    prg32_gfx_present();
    last = input;
    vTaskDelay(pdMS_TO_TICKS(80));
  }
  free(entries);
  return result;
}

static int autoload_cartridge(void) {
  uint8_t slots[PRG32_CART_SLOT_COUNT];
  int count = stored_slots(slots, PRG32_CART_SLOT_COUNT);
  if (count <= 0) {
    return -1;
  }

  int default_slot = prg32_cart_default_slot();
  if (default_slot >= 0) {
    return prg32_cart_select_slot((uint8_t)default_slot);
  }
  if (count == 1) {
    return prg32_cart_select_slot(slots[0]);
  }
  return -1;
}

typedef enum {
  SETUP_AUDIO_NONE,
  SETUP_AUDIO_PWM,
  SETUP_AUDIO_I2S_MONO,
  SETUP_AUDIO_I2S_STEREO,
} setup_audio_output_t;

#if CONFIG_PRG32_AUDIO_MODE_STEREO
#define PRG32_SYS_AUDIO_DEFAULT_MODE PRG32_AUDIO_MODE_STEREO
#else
#define PRG32_SYS_AUDIO_DEFAULT_MODE PRG32_AUDIO_MODE_MONO
#endif

static uint8_t g_setup_audio_volume = PRG32_AUDIO_DEFAULT_VOLUME_PCT;
static prg32_audio_mode_t g_setup_audio_mode = PRG32_SYS_AUDIO_DEFAULT_MODE;
static setup_audio_output_t g_setup_audio_output = SETUP_AUDIO_NONE;
static int g_setup_audio_detected;

static const char *audio_output_name(setup_audio_output_t output) {
  if (output == SETUP_AUDIO_I2S_STEREO) {
    return "STEREO I2S";
  }
  if (output == SETUP_AUDIO_I2S_MONO) {
    return "MONO I2S";
  }
  if (output == SETUP_AUDIO_PWM) {
    return "PWM BUZZER";
  }
  return "NONE";
}

static int setup_pin_matches(int gpio, int pin) {
  return gpio >= 0 && pin >= 0 && gpio == pin;
}

static int setup_audio_pin_conflicts(int gpio) {
  if (gpio < 0) {
    return 0;
  }
  return setup_pin_matches(gpio, PRG32_PIN_LCD_MOSI) ||
         setup_pin_matches(gpio, PRG32_PIN_LCD_MISO) ||
         setup_pin_matches(gpio, PRG32_PIN_LCD_SCLK) ||
         setup_pin_matches(gpio, PRG32_PIN_LCD_CS) ||
         setup_pin_matches(gpio, PRG32_PIN_LCD_DC) ||
         setup_pin_matches(gpio, PRG32_PIN_LCD_RST) ||
         setup_pin_matches(gpio, PRG32_PIN_LCD_BL) ||
         setup_pin_matches(gpio, PRG32_PIN_JOYSTICK_X) ||
         setup_pin_matches(gpio, PRG32_PIN_JOYSTICK_Y) ||
         setup_pin_matches(gpio, PRG32_PIN_BTN_LEFT) ||
         setup_pin_matches(gpio, PRG32_PIN_BTN_RIGHT) ||
         setup_pin_matches(gpio, PRG32_PIN_BTN_UP) ||
         setup_pin_matches(gpio, PRG32_PIN_BTN_DOWN) ||
         setup_pin_matches(gpio, PRG32_PIN_BTN_A) ||
         setup_pin_matches(gpio, PRG32_PIN_BTN_B) ||
         setup_pin_matches(gpio, PRG32_PIN_BTN_C) ||
         setup_pin_matches(gpio, PRG32_PIN_BTN_D) ||
         setup_pin_matches(gpio, PRG32_PIN_BTN_L) ||
         setup_pin_matches(gpio, PRG32_PIN_BTN_R) ||
         setup_pin_matches(gpio, PRG32_PIN_BTN_SELECT) ||
         setup_pin_matches(gpio, PRG32_PIN_BUZZER);
}

static int setup_i2s_pins_safe(void) {
  if (CONFIG_PRG32_AUDIO_I2S_BCLK_GPIO < 0 ||
      CONFIG_PRG32_AUDIO_I2S_LRCLK_GPIO < 0 ||
      CONFIG_PRG32_AUDIO_I2S_DATA_GPIO < 0) {
    return 0;
  }
  return !setup_audio_pin_conflicts(CONFIG_PRG32_AUDIO_I2S_BCLK_GPIO) &&
         !setup_audio_pin_conflicts(CONFIG_PRG32_AUDIO_I2S_LRCLK_GPIO) &&
         !setup_audio_pin_conflicts(CONFIG_PRG32_AUDIO_I2S_DATA_GPIO) &&
         !setup_audio_pin_conflicts(CONFIG_PRG32_AUDIO_I2S_SD_GPIO);
}

static uint8_t pct_to_audio_vol(uint8_t pct) {
  if (pct == 0)
    return 0;
  if (pct > 100)
    pct = 100;

  /*
   * Volume Scaling Curve
   *
   * Human hearing is logarithmic, but cheap hardware amplifiers (like the
   * MAX98357A) can heavily clip or brown out if fed the absolute maximum
   * internal volume (255).
   *
   * To provide a safe, human-friendly 0-100% volume slider, this function maps
   * the UI percentage to a custom, capped absolute scale (max 70/255) using a
   * mixed linear/quadratic mathematical curve:
   *
   * - Linear Component (30%): (pct * 21) / 100
   *     -> Ensures low percentages (like 5%) immediately round up to audible,
   * non-zero values.
   * - Quadratic Component (70%): (pct * pct * 49) / 10000
   *     -> Smoothly ramps up volume at the high end to match logarithmic
   * hearing sensitivity.
   */
  uint32_t linear_part = ((uint32_t)pct * 21u) / 100u;
  uint32_t quad_part = ((uint32_t)pct * (uint32_t)pct * 49u) / 10000u;
  uint8_t vol = (uint8_t)(linear_part + quad_part);

  return vol > 0 ? vol : 1;
}

static setup_audio_output_t detect_audio_output(void) {
  if (g_setup_audio_detected) {
    return g_setup_audio_output;
  }
  g_setup_audio_detected = 1;
  g_setup_audio_output = SETUP_AUDIO_NONE;

#if CONFIG_PRG32_AUDIO_ENABLED
  if (setup_i2s_pins_safe() && prg32_audio_init(NULL)) {
    prg32_audio_set_master_volume(pct_to_audio_vol(g_setup_audio_volume));
    prg32_audio_set_mode(g_setup_audio_mode);
    g_setup_audio_output = prg32_audio_get_mode() == PRG32_AUDIO_MODE_STEREO
                               ? SETUP_AUDIO_I2S_STEREO
                               : SETUP_AUDIO_I2S_MONO;
    return g_setup_audio_output;
  }
  prg32_audio_shutdown();
#endif

  if (PRG32_PIN_BUZZER >= 0) {
    g_setup_audio_output = SETUP_AUDIO_PWM;
  }
  return g_setup_audio_output;
}

static void draw_test_tune_status(const char *text) {
  prg32_gfx_rect(24, 148, 240, 16, PRG32_COLOR_BLACK);
  prg32_gfx_text8(24, 148, text, PRG32_COLOR_WHITE, 0);
  prg32_gfx_present();
}

static void play_audio_test_tune(setup_audio_output_t output) {
  static const uint16_t freq[] = {262, 330, 392, 523};
  static const uint8_t notes[] = {60, 64, 67, 72};
  uint32_t master_vol = pct_to_audio_vol(g_setup_audio_volume);
  uint16_t duty = (uint16_t)((512u * master_vol) / 255u);
  if (duty == 0) {
    duty = 1;
  }

  if (output == SETUP_AUDIO_I2S_MONO || output == SETUP_AUDIO_I2S_STEREO) {
    int phases = (output == SETUP_AUDIO_I2S_STEREO) ? 3 : 1;
    for (int phase = 0; phase < phases; ++phase) {
      if (output == SETUP_AUDIO_I2S_STEREO) {
        if (phase == 0) {
          draw_test_tune_status("PLAYING... (BOTH SPEAKERS)");
          prg32_audio_set_channel_pan(0, PRG32_AUDIO_PAN_CENTER);
        } else if (phase == 1) {
          draw_test_tune_status("PLAYING... (LEFT SPEAKER)");
          prg32_audio_set_channel_pan(0, PRG32_AUDIO_PAN_LEFT);
        } else if (phase == 2) {
          draw_test_tune_status("PLAYING... (RIGHT SPEAKER)");
          prg32_audio_set_channel_pan(0, PRG32_AUDIO_PAN_RIGHT);
        }
      } else {
        draw_test_tune_status("PLAYING...");
      }

      for (size_t i = 0; i < sizeof(notes); ++i) {
        prg32_audio_led_vu_level((uint8_t)(72 + i * 48));
        prg32_audio_note_on(0, PRG32_DEFAULT_INSTRUMENT_ID, notes[i], 255);
        vTaskDelay(pdMS_TO_TICKS(130));
        prg32_audio_note_off(0);
        vTaskDelay(pdMS_TO_TICKS(35));
      }
    }
    prg32_audio_led_vu_level(0);
    prg32_audio_set_channel_pan(0, PRG32_AUDIO_PAN_CENTER);
    draw_test_tune_status("PLAY TEST TUNE");
    return;
  }

  if (output == SETUP_AUDIO_PWM) {
    draw_test_tune_status("PLAYING...");
    for (size_t i = 0; i < sizeof(freq) / sizeof(freq[0]); ++i) {
      prg32_audio_led_vu_level((uint8_t)(72 + i * 48));
      prg32_buzzer_tone(freq[i], 110, duty);
      vTaskDelay(pdMS_TO_TICKS(130));
    }
    prg32_audio_led_vu_level(0);
    draw_test_tune_status("PLAY TEST TUNE");
  }
}

static void draw_volume_bar(int x, int y, uint8_t volume) {
  int width = (int)volume * 120 / 100;
  prg32_gfx_rect(x, y, 124, 12, PRG32_COLOR_BLUE);
  prg32_gfx_rect(x + 2, y + 2, width, 8, PRG32_COLOR_GREEN);
}

/*
 * Loads the user's preferred settings from NVS.
 * If NVS is empty (e.g. first boot), it defaults to
 * PRG32_AUDIO_DEFAULT_VOLUME_PCT and PRG32_AUDIO_DEFAULT_MODE.
 */
static void prg32_audio_load_global_settings(void) {
  prg32_settings_t nvs;
  uint8_t vol_pct = PRG32_AUDIO_DEFAULT_VOLUME_PCT;
  uint8_t audio_mode = PRG32_SYS_AUDIO_DEFAULT_MODE;
  if (prg32_settings_open("prg32", false, &nvs) == ESP_OK) {
    prg32_settings_get_u8(nvs, "volume_pct", &vol_pct);
    prg32_settings_get_u8(nvs, "audio_mode", &audio_mode);
    prg32_settings_close(nvs);
  }
  if (vol_pct > 100)
    vol_pct = 100;
  if (audio_mode != PRG32_AUDIO_MODE_MONO &&
      audio_mode != PRG32_AUDIO_MODE_STEREO)
    audio_mode = PRG32_SYS_AUDIO_DEFAULT_MODE;
  g_setup_audio_volume = vol_pct;
  g_setup_audio_mode = audio_mode;
  uint8_t vol_255 = pct_to_audio_vol(vol_pct);
  prg32_audio_set_default_master_volume(vol_255);
  prg32_audio_set_master_volume(vol_255);
}

/*
 * Saves the UI volume and mode back to the "prg32" NVS namespace.
 */
static void prg32_audio_save_global_settings(void) {
  prg32_settings_t nvs;
  if (prg32_settings_open("prg32", true, &nvs) == ESP_OK) {
    prg32_settings_set_u8(nvs, "volume_pct", g_setup_audio_volume);
    prg32_settings_set_u8(nvs, "audio_mode", g_setup_audio_mode);
    prg32_settings_commit(nvs);
    prg32_settings_close(nvs);
  }
}

static void audio_menu(void) {
  int choice = 0;
  const int rows = 5;
  setup_audio_output_t output = detect_audio_output();
  prg32_input_wait_released(SETUP_KEYS);
  uint32_t last = 0;
  while (1) {
    if (prg32_setup_interrupted()) {
      return;
    }
    uint32_t input = prg32_input_menu_live();
    if ((input & PRG32_BTN_UP) && !(last & PRG32_BTN_UP) && choice > 0) {
      choice--;
    }
    if ((input & PRG32_BTN_DOWN) && !(last & PRG32_BTN_DOWN) &&
        choice + 1 < rows) {
      choice++;
    }
    if ((input & MENU_CANCEL) && !(last & MENU_CANCEL)) {
      prg32_audio_save_global_settings();
      uint8_t vol_255 = pct_to_audio_vol(g_setup_audio_volume);
      prg32_audio_set_default_master_volume(vol_255);
      prg32_input_wait_released(MENU_CANCEL);
      return;
    }
    if ((input & PRG32_BTN_LEFT) && !(last & PRG32_BTN_LEFT) && choice == 0 &&
        g_setup_audio_volume >= 5) {
      g_setup_audio_volume -= 5;
      uint8_t vol_64 = pct_to_audio_vol(g_setup_audio_volume);
      prg32_audio_set_master_volume(vol_64);
      prg32_audio_set_default_master_volume(vol_64);
      prg32_audio_save_global_settings();
    }
    if ((input & PRG32_BTN_RIGHT) && !(last & PRG32_BTN_RIGHT) && choice == 0 &&
        g_setup_audio_volume <= 95) {
      g_setup_audio_volume += 5;
      uint8_t vol_64 = pct_to_audio_vol(g_setup_audio_volume);
      prg32_audio_set_master_volume(vol_64);
      prg32_audio_set_default_master_volume(vol_64);
      prg32_audio_save_global_settings();
    }
    if ((input & MENU_ACCEPT) && !(last & MENU_ACCEPT)) {
      if (choice == 1 && (output == SETUP_AUDIO_I2S_MONO ||
                          output == SETUP_AUDIO_I2S_STEREO)) {
        g_setup_audio_mode = (g_setup_audio_mode == PRG32_AUDIO_MODE_STEREO)
                                 ? PRG32_AUDIO_MODE_MONO
                                 : PRG32_AUDIO_MODE_STEREO;
        prg32_audio_set_mode(g_setup_audio_mode);
        prg32_audio_save_global_settings();
        output = g_setup_audio_mode == PRG32_AUDIO_MODE_STEREO
                     ? SETUP_AUDIO_I2S_STEREO
                     : SETUP_AUDIO_I2S_MONO;
        g_setup_audio_output = output;
      } else if (choice == 2 && prg32_rgb_led_available()) {
        prg32_audio_led_vu_enable(!prg32_audio_led_vu_enabled());
      } else if (choice == 3) {
        play_audio_test_tune(output);
      } else if (choice == 4) {
        prg32_audio_save_global_settings();
        uint8_t vol_255 = pct_to_audio_vol(g_setup_audio_volume);
        prg32_audio_set_default_master_volume(vol_255);
        prg32_input_wait_released(MENU_ACCEPT);
        return;
      }
      prg32_input_wait_released(MENU_ACCEPT);
    }

    char line[72];
    prg32_gfx_clear(PRG32_COLOR_BLACK);
    prg32_gfx_text8(8, 8, "AUDIO MENU", PRG32_COLOR_WHITE, 0);
    snprintf(line, sizeof(line), "OUTPUT: %s", audio_output_name(output));
    prg32_gfx_text8(8, 36, line, PRG32_COLOR_CYAN, 0);
    if (output == SETUP_AUDIO_I2S_MONO || output == SETUP_AUDIO_I2S_STEREO) {
      snprintf(line, sizeof(line), "I2S BCLK=%d LRCLK=%d DATA=%d",
               CONFIG_PRG32_AUDIO_I2S_BCLK_GPIO,
               CONFIG_PRG32_AUDIO_I2S_LRCLK_GPIO,
               CONFIG_PRG32_AUDIO_I2S_DATA_GPIO);
      prg32_gfx_text8(8, 52, line, PRG32_COLOR_CYAN, 0);
    } else if (output == SETUP_AUDIO_PWM) {
      snprintf(line, sizeof(line), "BUZZER GPIO=%d", PRG32_PIN_BUZZER);
      prg32_gfx_text8(8, 52, line, PRG32_COLOR_CYAN, 0);
    } else {
      prg32_gfx_text8(8, 52, "NO AUDIO OUTPUT DETECTED", PRG32_COLOR_YELLOW, 0);
    }

    snprintf(line, sizeof(line), "VOLUME: %u%%", g_setup_audio_volume);
    prg32_gfx_text8(8, 82, choice == 0 ? ">" : " ", PRG32_COLOR_GREEN, 0);
    prg32_gfx_text8(24, 82, line, PRG32_COLOR_WHITE, 0);
    draw_volume_bar(168, 82, g_setup_audio_volume);

    snprintf(line, sizeof(line), "I2S MODE: %s",
             g_setup_audio_mode == PRG32_AUDIO_MODE_STEREO ? "STEREO" : "MONO");
    prg32_gfx_text8(8, 104, choice == 1 ? ">" : " ", PRG32_COLOR_GREEN, 0);
    prg32_gfx_text8(24, 104, line, PRG32_COLOR_WHITE, 0);

    snprintf(line, sizeof(line), "RGB V-METER: %s%s",
             prg32_audio_led_vu_enabled() ? "ON" : "OFF",
             prg32_rgb_led_available() ? "" : " (NO LED)");
    prg32_gfx_text8(8, 126, choice == 2 ? ">" : " ", PRG32_COLOR_GREEN, 0);
    prg32_gfx_text8(24, 126, line, PRG32_COLOR_WHITE, 0);

    prg32_gfx_text8(8, 148, choice == 3 ? ">" : " ", PRG32_COLOR_GREEN, 0);
    prg32_gfx_text8(24, 148, "PLAY TEST TUNE", PRG32_COLOR_WHITE, 0);
    prg32_gfx_text8(8, 170, choice == 4 ? ">" : " ", PRG32_COLOR_GREEN, 0);
    prg32_gfx_text8(24, 170, "BACK", PRG32_COLOR_WHITE, 0);
    prg32_gfx_text8(8, PRG32_SETUP_HINT_Y, "LEFT/RIGHT VOLUME  SELECT/A OK  B BACK",
                    PRG32_COLOR_CYAN, 0);
    prg32_gfx_present();
    last = input;
    vTaskDelay(pdMS_TO_TICKS(80));
  }
}

static prg32_band_mode_t next_band_mode(prg32_band_mode_t mode, int delta) {
  int next = (int)mode + delta;
  if (next < (int)PRG32_BAND_MODE_NONE) {
    next = (int)PRG32_BAND_MODE_CUSTOM;
  }
  if (next > (int)PRG32_BAND_MODE_CUSTOM) {
    next = (int)PRG32_BAND_MODE_NONE;
  }
  return (prg32_band_mode_t)next;
}

static void developer_menu(void) {
  int choice = 0;
  const int rows = 3;
  prg32_input_wait_released(SETUP_KEYS);
  uint32_t last = 0;
  while (1) {
    if (prg32_setup_interrupted()) {
      return;
    }
    uint32_t input = prg32_input_menu_live();
    if ((input & PRG32_BTN_UP) && !(last & PRG32_BTN_UP) && choice > 0) {
      choice--;
    }
    if ((input & PRG32_BTN_DOWN) && !(last & PRG32_BTN_DOWN) &&
        choice + 1 < rows) {
      choice++;
    }
    if ((input & MENU_CANCEL) && !(last & MENU_CANCEL)) {
      prg32_band_save_config();
      prg32_input_wait_released(MENU_CANCEL);
      return;
    }

    int adjust = 0;
    if ((input & PRG32_BTN_LEFT) && !(last & PRG32_BTN_LEFT)) {
      adjust = -1;
    }
    if ((input & PRG32_BTN_RIGHT) && !(last & PRG32_BTN_RIGHT)) {
      adjust = 1;
    }
    if ((input & MENU_ACCEPT) && !(last & MENU_ACCEPT)) {
      if (choice == 2) {
        prg32_band_save_config();
        prg32_input_wait_released(MENU_ACCEPT);
        return;
      }
      adjust = 1;
    }
    if (adjust != 0 && choice < 2) {
      uint8_t band = choice == 0 ? PRG32_BAND_TOP : PRG32_BAND_BOTTOM;
      prg32_band_set_mode(band, next_band_mode(prg32_band_mode(band), adjust));
      if (prg32_band_mode(band) == PRG32_BAND_MODE_CUSTOM) {
        prg32_band_set_setup_text(band);
      }
      prg32_band_save_config();
      prg32_input_wait_released(MENU_ACCEPT | SETUP_ADJUST);
    }

    char line[64];
    prg32_gfx_clear(PRG32_COLOR_BLACK);
    prg32_gfx_text8(8, 8, "DEVELOPER MENU", PRG32_COLOR_WHITE, 0);
    prg32_gfx_text8(8, 28, "GAME VIEWPORT: 320x200", PRG32_COLOR_CYAN, 0);
    prg32_gfx_text8(8, 44, "BANDS ARE STATUS OVERLAYS", PRG32_COLOR_CYAN, 0);
    snprintf(line, sizeof(line), "TOP BAND: %s",
             prg32_band_mode_name(prg32_band_mode(PRG32_BAND_TOP)));
    prg32_gfx_text8(8, 80, choice == 0 ? ">" : " ", PRG32_COLOR_GREEN, 0);
    prg32_gfx_text8(24, 80, line, PRG32_COLOR_WHITE, 0);
    snprintf(line, sizeof(line), "BOTTOM BAND: %s",
             prg32_band_mode_name(prg32_band_mode(PRG32_BAND_BOTTOM)));
    prg32_gfx_text8(8, 104, choice == 1 ? ">" : " ", PRG32_COLOR_GREEN, 0);
    prg32_gfx_text8(24, 104, line, PRG32_COLOR_WHITE, 0);
    prg32_gfx_text8(8, 128, choice == 2 ? ">" : " ", PRG32_COLOR_GREEN, 0);
    prg32_gfx_text8(24, 128, "SAVE AND BACK", PRG32_COLOR_WHITE, 0);
    prg32_gfx_text8(8, 164, "LEFT/RIGHT OR SELECT/A CYCLE", PRG32_COLOR_YELLOW,
                    0);
    prg32_gfx_text8(8, 180, "B BACK", PRG32_COLOR_YELLOW, 0);
    prg32_gfx_present();
    last = input;
    vTaskDelay(pdMS_TO_TICKS(80));
  }
}

static void about_menu(void) {
  prg32_input_wait_released(SETUP_KEYS);
  uint32_t last = 0;
  char version_line[40];
  snprintf(version_line, sizeof(version_line), "FIRMWARE %s",
           PRG32_FIRMWARE_VERSION);
  while (1) {
    if (prg32_setup_interrupted()) {
      return;
    }
    uint32_t input = prg32_input_menu_live();
    if (((input & MENU_ACCEPT) && !(last & MENU_ACCEPT)) ||
        ((input & MENU_CANCEL) && !(last & MENU_CANCEL))) {
      prg32_input_wait_released(MENU_ACCEPT | MENU_CANCEL);
      return;
    }

    /* The firmware colophon. Keep this list in step with CONTRIBUTORS.md.
     * Names start at x=8 and roles at x=152 (18 characters of 8 pixels). */
    prg32_gfx_clear(PRG32_COLOR_BLACK);
    prg32_gfx_text8(8, 8, "ABOUT PRG32", PRG32_COLOR_WHITE, 0);
    prg32_gfx_text8(8, 24, "RETRO GAMING & CODING", PRG32_COLOR_CYAN, 0);
    prg32_gfx_text8(8, 40, version_line, PRG32_COLOR_GREEN, 0);
    prg32_gfx_text8(8, 60, "AUTHORS AND CONTRIBUTORS", PRG32_COLOR_YELLOW, 0);
    prg32_gfx_text8(8, 80, "RAFFAELE MONTELLA", PRG32_COLOR_WHITE, 0);
    prg32_gfx_text8(8, 92, "ACADEMIC SUPERVISOR / PROJECT LEAD",
                    PRG32_COLOR_CYAN, 0);
    prg32_gfx_text8(8, 112, "SIMONE BOSCAGLIA", PRG32_COLOR_WHITE, 0);
    prg32_gfx_text8(152, 112, "BSC CS STUDENT", PRG32_COLOR_CYAN, 0);
    prg32_gfx_text8(8, 124, "IVAN CAFIERO", PRG32_COLOR_WHITE, 0);
    prg32_gfx_text8(152, 124, "BSC CS STUDENT", PRG32_COLOR_CYAN, 0);
    prg32_gfx_text8(8, 136, "DARIO CARAMIELLO", PRG32_COLOR_WHITE, 0);
    prg32_gfx_text8(152, 136, "MSC CS STUDENT", PRG32_COLOR_CYAN, 0);
    prg32_gfx_text8(8, 148, "GIUSEPPE COVIELLO", PRG32_COLOR_WHITE, 0);
    prg32_gfx_text8(152, 148, "CORE TEAM", PRG32_COLOR_CYAN, 0);
    prg32_gfx_text8(8, 160, "UNIVERSITY OF NAPLES PARTHENOPE",
                    PRG32_COLOR_GREEN, 0);
    prg32_gfx_text8(8, 170, "OPEN SOURCE - OPEN HARDWARE", PRG32_COLOR_GREEN,
                    0);
    prg32_gfx_text8(8, 180, "NON-PROFIT RESEARCH PROTOTYPE", PRG32_COLOR_GREEN,
                    0);
    /* The game area ends at y=200, so BACK is the last line drawn. */
    prg32_gfx_text8(8, 191, ">", PRG32_COLOR_GREEN, 0);
    prg32_gfx_text8(24, 191, "BACK", PRG32_COLOR_WHITE, 0);
    prg32_gfx_present();
    last = input;
    vTaskDelay(pdMS_TO_TICKS(80));
  }
}

/* Average a few raw readings so one noisy sample does not set the rest point. */
static void joystick_rest_position(int *out_x, int *out_y) {
  int sum_x = 0;
  int sum_y = 0;
  for (int i = 0; i < 16; ++i) {
    int x = 0;
    int y = 0;
    prg32_joystick_analog_get_raw(&x, &y);
    sum_x += x;
    sum_y += y;
    vTaskDelay(pdMS_TO_TICKS(5));
  }
  *out_x = sum_x / 16;
  *out_y = sum_y / 16;
}

/* Record the analog stick's rest position, then its travel, and save both to
 * flash. Only A confirms: pressing the stick (SELECT) would move it. B leaves
 * without saving. */
static void joystick_calibration_menu(void) {
  prg32_joystick_calibration_t cal;
  int saved = prg32_joystick_analog_calibration_get(&cal);
  int step = 0; /* 0: rest position, 1: travel */
  prg32_input_wait_released(SETUP_KEYS);
  uint32_t last = 0;
  while (1) {
    if (prg32_setup_interrupted()) {
      return;
    }
    uint32_t input = prg32_input_menu_live();
    int x = 0;
    int y = 0;
    /* Drawing a frame takes about 150 ms, so sample several times per frame
     * to catch the edges while the stick moves. */
    for (int i = 0; i < 8; ++i) {
      prg32_joystick_analog_get_raw(&x, &y);
      if (step == 1) {
        cal.min_x = x < cal.min_x ? x : cal.min_x;
        cal.max_x = x > cal.max_x ? x : cal.max_x;
        cal.min_y = y < cal.min_y ? y : cal.min_y;
        cal.max_y = y > cal.max_y ? y : cal.max_y;
      }
    }
    if ((input & MENU_CANCEL) && !(last & MENU_CANCEL)) {
      prg32_input_wait_released(MENU_CANCEL);
      return;
    }
    if ((input & PRG32_BTN_A) && !(last & PRG32_BTN_A)) {
      prg32_input_wait_released(PRG32_BTN_A);
      if (step == 0) {
        joystick_rest_position(&cal.center_x, &cal.center_y);
        cal.min_x = cal.max_x = cal.center_x;
        cal.min_y = cal.max_y = cal.center_y;
        step = 1;
      } else if (prg32_joystick_analog_calibration_save(&cal) == 0) {
        show_setup_message("JOYSTICK CALIBRATION", "CALIBRATION SAVED",
                           PRG32_COLOR_GREEN, 1200);
        return;
      } else {
        show_setup_message("JOYSTICK CALIBRATION",
                           "MOVE THE STICK FURTHER TO EACH EDGE",
                           PRG32_COLOR_YELLOW, 0);
      }
      input = 0;
    }

    char line[64];
    prg32_gfx_clear(PRG32_COLOR_BLACK);
    prg32_gfx_text8(8, 8, "JOYSTICK CALIBRATION", PRG32_COLOR_WHITE, 0);
    if (step == 0) {
      prg32_gfx_text8(8, 40, "1. RELEASE THE STICK", PRG32_COLOR_YELLOW, 0);
      prg32_gfx_text8(8, 56, "   THEN PRESS A", PRG32_COLOR_YELLOW, 0);
      snprintf(line, sizeof(line), "SAVED CALIBRATION: %s", saved ? "YES" : "NO");
      prg32_gfx_text8(8, 120, line, PRG32_COLOR_CYAN, 0);
    } else {
      prg32_gfx_text8(8, 40, "2. ROTATE THE STICK IN ALL DIRECTIONS", PRG32_COLOR_YELLOW, 0);
      prg32_gfx_text8(8, 56, "   AS FURTHER AS POSSIBLE, THEN PRESS A", PRG32_COLOR_YELLOW, 0);
      snprintf(line, sizeof(line), "X %4d .. %4d .. %4d", cal.min_x,
               cal.center_x, cal.max_x);
      prg32_gfx_text8(8, 120, line, PRG32_COLOR_CYAN, 0);
      snprintf(line, sizeof(line), "Y %4d .. %4d .. %4d", cal.min_y,
               cal.center_y, cal.max_y);
      prg32_gfx_text8(8, 136, line, PRG32_COLOR_CYAN, 0);
    }
    snprintf(line, sizeof(line), "RAW X %4d  Y %4d", x, y);
    prg32_gfx_text8(8, 88, line, PRG32_COLOR_WHITE, 0);
    prg32_gfx_text8(8, PRG32_SETUP_HINT_Y, "A NEXT  B CANCEL", PRG32_COLOR_CYAN, 0);
    prg32_gfx_present();
    last = input;
    vTaskDelay(pdMS_TO_TICKS(20));
  }
}

static void settings_menu(void) {
  int choice = 0;
  /* Joystick calibration is listed only when an analog stick is sampled;
   * BACK is always the last row. */
  const bool has_calibration = prg32_joystick_analog_available();
  const int option_count = has_calibration ? 7 : 6;
  const char *options[7] = {
      "WIFI SETUP",
      "STORE SETUP",
      "MULTIPLAYER SETUP",
      "AUDIO SETUP",
      "DEVELOPER SETTINGS",
  };
  options[5] = has_calibration ? "JOYSTICK CALIBRATION" : "BACK";
  options[6] = "BACK";
  prg32_input_wait_released(SETUP_KEYS);
  uint32_t last = 0;
  while (1) {
    if (prg32_setup_interrupted()) {
      return;
    }
    uint32_t input = prg32_input_menu_live();
    if ((input & PRG32_BTN_UP) && !(last & PRG32_BTN_UP) && choice > 0) {
      choice--;
    }
    if ((input & PRG32_BTN_DOWN) && !(last & PRG32_BTN_DOWN) &&
        choice + 1 < option_count) {
      choice++;
    }
    if ((input & MENU_CANCEL) && !(last & MENU_CANCEL)) {
      prg32_input_wait_released(MENU_CANCEL);
      return;
    }
    if ((input & MENU_ACCEPT) && !(last & MENU_ACCEPT)) {
      prg32_input_wait_released(MENU_ACCEPT);
      if (choice == option_count - 1) {
        return; /* BACK */
      }
      if (choice == 0) {
        prg32_wifi_setup_run();
        prg32_scores_api_start();
      } else if (choice == 1) {
        prg32_setup_store_run();
      } else if (choice == 2) {
        prg32_setup_multiplayer_run();
      } else if (choice == 3) {
        audio_menu();
      } else if (choice == 4) {
        developer_menu();
      } else if (choice == 5) {
        joystick_calibration_menu();
      }
      prg32_input_wait_released(SETUP_KEYS);
    }

    prg32_gfx_clear(PRG32_COLOR_BLACK);
    prg32_gfx_text8(8, 8, "SETUP", PRG32_COLOR_WHITE, 0);
    for (int i = 0; i < option_count; ++i) {
      int y = 40 + i * 18;
      prg32_gfx_text8(8, y, i == choice ? ">" : " ", PRG32_COLOR_GREEN, 0);
      prg32_gfx_text8(24, y, options[i], PRG32_COLOR_WHITE, 0);
    }
    prg32_gfx_text8(8, PRG32_SETUP_HINT_Y, "UP/DOWN MOVE  SELECT/A OK  B BACK",
                    PRG32_COLOR_CYAN, 0);
    prg32_gfx_present();
    last = input;
    vTaskDelay(pdMS_TO_TICKS(80));
  }
}

static int setup_menu(void) {
  printf("setup_menu => start\n");
  int choice = 0;
  printf("setup_menu => input_wait_released(SETUP_KEYS)\n");
  prg32_input_wait_released(SETUP_KEYS);
  while (1) {
    setup_option_t options[8];
    int option_count = 0;
    printf("setup_menu => prg32_cart_stored_count\n");
    int cart_count = prg32_cart_stored_count();
    if (cart_count > 0) {
      options[option_count++] = (setup_option_t){
          SETUP_OPTION_RUN_CART,
          "RUN CARTRIDGE",
      };
      options[option_count++] = (setup_option_t){
          SETUP_OPTION_DEFAULT_CART,
          "DEFAULT CARTRIDGE",
      };
    }
    if (prg32_sd_built()) {
      options[option_count++] = (setup_option_t){
          SETUP_OPTION_SD_CARD,
          "MICROSD CARD",
      };
    }
    options[option_count++] = (setup_option_t){
        SETUP_OPTION_SETTINGS,
        "SETUP",
    };
    options[option_count++] = (setup_option_t){
        SETUP_OPTION_STORE_BROWSE,
        "BROWSE STORE",
    };
    options[option_count++] = (setup_option_t){
        SETUP_OPTION_ABOUT,
        "ABOUT PRG32",
    };
    options[option_count++] = (setup_option_t){
        SETUP_OPTION_EXIT,
        "EXIT SETUP",
    };
    if (choice >= option_count) {
      choice = option_count - 1;
    }
    printf("setup_menu => prg32_input_menu_live()\n");
    uint32_t last = prg32_input_menu_live();
    while (1) {
      if (prg32_usb_protocol_busy()) {
        while (prg32_usb_protocol_busy()) {
          vTaskDelay(pdMS_TO_TICKS(20));
        }
        /* Setup is already open, so the upload's return-to-setup request is
         * satisfied here. Rebuild the menu because slots may have changed. */
        prg32_setup_take_request();
        if (prg32_cart_is_loaded()) {
          return 0;
        }
        break;
      }
      if (prg32_cart_is_loaded()) {
        printf("setup_menu => cartridge loaded asynchronously\n");
        return 0;
      }
      uint32_t input = prg32_input_menu_live();
      if ((input & PRG32_BTN_UP) && !(last & PRG32_BTN_UP) && choice > 0) {
        choice--;
      }
      if ((input & PRG32_BTN_DOWN) && !(last & PRG32_BTN_DOWN) &&
          choice + 1 < option_count) {
        choice++;
      }
      if ((input & MENU_CANCEL) && !(last & MENU_CANCEL)) {
        printf("setup_menu => input_wait_released(MENU_CANCEL)\n");
        prg32_input_wait_released(MENU_CANCEL);
        printf("setup_menu => cart_is_loaded()\n");
        printf("setup_menu => autoload_cartridge()\n");
        if (prg32_cart_is_loaded() || autoload_cartridge() == 0) {
          return 0;
        }
        return -1;
      }
      if ((input & MENU_ACCEPT) && !(last & MENU_ACCEPT)) {
        setup_option_id_t selected = options[choice].id;
        printf("setup_menu => input_wait_released(MENU_ACCEPT)\n");
        prg32_input_wait_released(MENU_ACCEPT);
        if (selected == SETUP_OPTION_RUN_CART) {
          if (cartridge_picker("RUN CARTRIDGE", true) == 0) {
            return 0;
          }
          break;
        }
        if (selected == SETUP_OPTION_DEFAULT_CART) {
          default_cartridge_picker();
          break;
        }
        if (selected == SETUP_OPTION_SD_CARD) {
          if (sd_card_menu() == 0) {
            return 0;
          }
          break;
        }
        if (selected == SETUP_OPTION_SETTINGS) {
          settings_menu();
          break;
        }
        if (selected == SETUP_OPTION_STORE_BROWSE) {
          prg32_setup_store_browse_run();
          if (prg32_cart_is_loaded()) {
            return 0;
          }
          break;
        }
        if (selected == SETUP_OPTION_ABOUT) {
          about_menu();
          break;
        }
        if (selected == SETUP_OPTION_EXIT) {
          if (prg32_cart_is_loaded() || autoload_cartridge() == 0) {
            return 0;
          }
          return -1;
        }
      }

      prg32_gfx_clear(PRG32_COLOR_BLACK);
      prg32_gfx_text8(8, 8, "PRG32 SETUP", PRG32_COLOR_WHITE, 0);
      int info_y = 28;
      info_y = draw_setup_status(info_y);
      info_y = draw_setup_resources(info_y);
      info_y = draw_cartridge_status(info_y);
      for (int i = 0; i < option_count; ++i) {
        int y = info_y + 12 + i * 11;
        prg32_gfx_text8(8, y, i == choice ? ">" : " ", PRG32_COLOR_GREEN, 0);
        prg32_gfx_text8(24, y, options[i].label, PRG32_COLOR_WHITE, 0);
      }
      /* B leaves setup like EXIT SETUP: the game runs, or the READY screen
       * waits for A or START to open setup again. */
      prg32_gfx_text8(8, PRG32_SETUP_HINT_Y, "UP/DOWN MOVE  SELECT/A OK  B EXIT",
                      PRG32_COLOR_CYAN, 0);
      prg32_gfx_present();
      last = input;
      vTaskDelay(pdMS_TO_TICKS(80));
    }
  }
}

static void run_setup_menu(void) {
  g_setup_open = true;
  setup_menu();
  g_setup_open = false;
}

/* Only setup_menu() itself handles an upload or a loaded cartridge. Every
 * setup screen that waits for input leaves when this is true, which brings
 * control back to it from any depth.
 *
 * A cartridge may open the same screens (keyboard, Wi-Fi setup, scoreboard)
 * from its update call. They then ignore the loaded cartridge, which is the
 * caller, but leave when an upload or RUN waits to replace it: that wait holds
 * the device protocol until the cartridge's update returns. */
bool prg32_setup_interrupted(void) {
  if (prg32_cart_takeover_pending()) {
    return true;
  }
  return g_setup_open && (prg32_usb_protocol_busy() || prg32_cart_is_loaded());
}

void prg32_setup_wait_continue(uint32_t timeout_ms) {
  prg32_gfx_text8(8, PRG32_SETUP_HINT_Y, "A/B CONTINUE", PRG32_COLOR_CYAN, 0);
  prg32_gfx_present();
  /* A key still held from the screen before is not a choice here. */
  prg32_input_wait_released(MENU_ACCEPT | MENU_CANCEL);
  uint32_t start = prg32_ticks_ms();
  while (!prg32_setup_interrupted()) {
    if (prg32_input_menu_live() & (MENU_ACCEPT | MENU_CANCEL)) {
      break;
    }
    if (timeout_ms > 0 && prg32_ticks_ms() - start >= timeout_ms) {
      break;
    }
    vTaskDelay(pdMS_TO_TICKS(20));
  }
  prg32_input_wait_released(MENU_ACCEPT | MENU_CANCEL);
}

void prg32_setup_request(void) { g_setup_requested = true; }

int prg32_setup_take_request(void) {
  if (!g_setup_requested) {
    return 0;
  }
  g_setup_requested = false;
  return 1;
}

void prg32_setup_run(void) {
  /* A running cartridge starts again from its init after setup, and joins
   * again there. Setup does not tick the session and may stop the radio. */
  prg32_multiplayer_leave();
  prg32_band_reset();
  prg32_gfx_set_fullscreen(1);
  run_setup_menu();
  prg32_gfx_set_fullscreen(0);
}

static bool prg32_pins_validate(void) {
#if CONFIG_PRG32_DISPLAY_QEMU_RGB
  return true;
#else
#if !defined(CONFIG_PRG32_PINS_CONFIGURED) || !CONFIG_PRG32_PINS_CONFIGURED
  return false;
#else
#if defined(CONFIG_PRG32_DISPLAY_LT8912B) && CONFIG_PRG32_DISPLAY_LT8912B
  /* HDMI through the LT8912B (waveshare_none_esp32p4devkit_lt8912b_es8311): no SPI panel and no GPIO buttons;
   * input comes from a USB keyboard or controller. */
  if (CONFIG_PRG32_PIN_LT8912B_I2C_SDA < 0 ||
      CONFIG_PRG32_PIN_LT8912B_I2C_SCL < 0) {
    return false;
  }
#else
  if (PRG32_PIN_LCD_MOSI < 0 || PRG32_PIN_LCD_SCLK < 0 ||
      PRG32_PIN_LCD_CS < 0 || PRG32_PIN_LCD_DC < 0 ||
      PRG32_PIN_BTN_A < 0 || PRG32_PIN_BTN_B < 0) {
    return false;
  }
#endif
  /* Kconfig default y; a profile without START (waveshare_none_esp32p4devkit_ili9341_es8311) turns it off. */
#if defined(CONFIG_PRG32_START_BUTTON_REQUIRED) && CONFIG_PRG32_START_BUTTON_REQUIRED
  if (PRG32_PIN_BTN_START < 0) {
    return false;
  }
#endif
#if defined(CONFIG_PRG32_JOYSTICK_ANALOG) && CONFIG_PRG32_JOYSTICK_ANALOG
  if (PRG32_PIN_JOYSTICK_X < 0 || PRG32_PIN_JOYSTICK_Y < 0) {
    return false;
  }
#elif defined(CONFIG_PRG32_JOYSTICK_DIGITAL) && CONFIG_PRG32_JOYSTICK_DIGITAL
  if (PRG32_PIN_BTN_UP < 0 || PRG32_PIN_BTN_DOWN < 0 ||
      PRG32_PIN_BTN_LEFT < 0 || PRG32_PIN_BTN_RIGHT < 0) {
    return false;
  }
#endif
  return true;
#endif
#endif
}

void prg32_init(void) {
  printf("prg32_init()\n");
  if (!prg32_pins_validate()) {
    printf("FATAL: PRG32 hardware pins were not configured! Halting system.\n");
    while (1) {
      vTaskDelay(pdMS_TO_TICKS(1000));
    }
  }
  prg32_shared_rgb_led_boot_flash(PRG32_PIN_SHARED_RGB_LED);
  PRG32_MEM_CHECKPOINT("prg32_init_start");
  printf("prg32_init => prg32_display_init()\n");
  prg32_display_init();
  PRG32_MEM_CHECKPOINT("prg32_display_init");
  printf("prg32_init => prg32_rgb_led_init()\n");
  prg32_rgb_led_init(PRG32_PIN_RGB_LED);
  PRG32_MEM_CHECKPOINT("prg32_rgb_led_init");
  printf("prg32_init => prg32_buzzer_init()\n");
  prg32_buzzer_init();
  PRG32_MEM_CHECKPOINT("prg32_audio_pwm");

  prg32_settings_init();
  PRG32_MEM_CHECKPOINT("nvs");
  prg32_memory_log_stats();

  printf("prg32_init => prg32_audio_load_global_settings()\n");
  prg32_audio_load_global_settings();

  printf("prg32_init => detect_audio_output()\n");
  detect_audio_output();

  printf("prg32_init => prg32_splash_show_default()\n");
  prg32_splash_show_default();
  PRG32_MEM_CHECKPOINT("prg32_splash");
  printf("prg32_init => prg32_input_init()\n");
  prg32_input_init();
  PRG32_MEM_CHECKPOINT("prg32_input");
#ifdef PRG32_STORE_SERVER_URL
  char current_url[PRG32_STORE_URL_MAX_LEN];
  if (prg32_store_url_get(current_url, sizeof(current_url)) != 0) {
    prg32_store_url_set(PRG32_STORE_SERVER_URL);
  }
#endif
  printf("prg32_init => prg32_abi_exports_keep()\n");
  prg32_abi_exports_keep();
  printf("prg32_init => prg32_cart_init()\n");
  prg32_cart_init();
  prg32_save_init();
  /* The microSD card, when the build has one (ESP32-P4): mounted before
   * Wi-Fi starts ESP-Hosted on the same SDMMC host's other slot. */
  printf("prg32_init => prg32_sd_init()\n");
  prg32_sd_init();
  PRG32_MEM_CHECKPOINT("prg32_sd");
  printf("prg32_init => prg32_usb_protocol_start()\n");
  prg32_usb_protocol_start();
  printf("prg32_init => prg32_ethernet_start()\n");
  prg32_ethernet_start();
  PRG32_MEM_CHECKPOINT("prg32_cart");
  printf("prg32_init => prg32_band_load_config()\n");
  prg32_band_load_config();
#if PRG32_ENABLE_BOOT_SETUP_COMBO
  printf("prg32_init => prg32_input_menu_live()\n");
  uint32_t boot_input = prg32_input_menu_live();
#endif
  printf("prg32_init => prg32_cart_stored_count()\n");
  int stored_count = prg32_cart_stored_count();
  printf("prg32_init: stored cartridges=%d\n", stored_count);
  printf("prg32_init => prg32_wifi_setup_requested()\n");
  printf("prg32_init => prg32_cart_default_slot()\n");
  bool setup_requested =
      PRG32_BOOT_SETUP_MODE || prg32_wifi_setup_requested() ||
#if PRG32_ENABLE_BOOT_SETUP_COMBO
      ((boot_input & PRG32_BTN_A) && (boot_input & PRG32_BTN_B)) ||
#endif
      stored_count == 0 || (stored_count > 1 && prg32_cart_default_slot() < 0);
  printf("prg32_init => autoload_cartridge()\n");
  prg32_display_log_memory("before cartridge load");
  if (!setup_requested) {
    if (autoload_cartridge() != 0) {
      printf("prg32_init: cartridge autoload failed: %s\n",
             prg32_cart_last_error());
      setup_requested = true;
    }
  }
  if (setup_requested) {
    prg32_gfx_set_fullscreen(1);
    printf("prg32_init => wifi_scores_init()\n");
    prg32_wifi_scores_init();
    printf("prg32_init => scores_api_start()\n");
    prg32_scores_api_start();
    PRG32_MEM_CHECKPOINT("wifi/scores/api");
    printf("prg32_init => setup_menu()\n");
    run_setup_menu();
    PRG32_MEM_CHECKPOINT("setup_menu");
  }

  printf("prg32_init => wifi_scores_init()\n");
  printf("prg32_init => scores_api_start()\n");
#if PRG32_WIFI_SCORES_ENABLE
  prg32_wifi_scores_init();
  prg32_scores_api_start();
  PRG32_MEM_CHECKPOINT("wifi_scores");
#endif
  printf("prg32_init => cart_is_loaded()\n");
  printf("prg32_init => cart_stored_count()\n");
  if (!prg32_cart_is_loaded() && prg32_cart_stored_count() > 0) {
    printf("prg32_init => autoload_cartridge()\n");
    // autoload_cartridge();
  }
  prg32_gfx_set_fullscreen(0);
  prg32_gfx_clear(PRG32_COLOR_BLACK);
  prg32_gfx_present();
  prg32_set_mode(PRG32_DEFAULT_MODE);
  printf("prg32_init => cart_is_loaded()\n");
  if (!prg32_cart_is_loaded()) {
    printf("prg32_init => console_clear()\n");
    prg32_console_clear();
  }
}
