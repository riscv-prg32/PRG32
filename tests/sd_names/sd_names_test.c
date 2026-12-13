/* Host test of the microSD name rules (components/prg32/prg32_sd_names.c).
 * Built and run by tests/test_sd_card.py; prints one line per failed check
 * and exits 1 when any failed. */

#include "prg32_sd_names.h"

#include <stdio.h>
#include <string.h>

static int g_failures;

#define CHECK(cond)                                                          \
    do {                                                                     \
        if (!(cond)) {                                                       \
            printf("FAIL line %d: %s\n", __LINE__, #cond);                   \
            ++g_failures;                                                    \
        }                                                                    \
    } while (0)

static void check_folder(const char *app_id, const char *expected) {
    char out[64];
    int rc = prg32_sd_app_folder(app_id, out, sizeof(out));
    if (rc != 0 || strcmp(out, expected) != 0) {
        printf("FAIL folder of '%s': rc %d, '%s', expected '%s'\n",
               app_id ? app_id : "(null)", rc, rc == 0 ? out : "", expected);
        ++g_failures;
    }
}

int main(void) {
    /* Cartridge file names (PRG32_SD_NAME_MAX = 32 with the NUL). */
    CHECK(prg32_sd_name_valid("save.dat", 32));
    CHECK(prg32_sd_name_valid("LEVEL_01-b.bin", 32));
    CHECK(prg32_sd_name_valid("a", 32));
    CHECK(prg32_sd_name_valid("abcdefghijklmnopqrstuvwxyz01234", 32));    /* 31 bytes */
    CHECK(!prg32_sd_name_valid("abcdefghijklmnopqrstuvwxyz012345", 32));  /* 32 bytes */
    CHECK(!prg32_sd_name_valid("", 32));
    CHECK(!prg32_sd_name_valid(NULL, 32));
    CHECK(!prg32_sd_name_valid(".hidden", 32));
    CHECK(!prg32_sd_name_valid(".", 32));
    CHECK(!prg32_sd_name_valid("..", 32));
    CHECK(!prg32_sd_name_valid("../x", 32));
    CHECK(!prg32_sd_name_valid("dir/x", 32));
    CHECK(!prg32_sd_name_valid("dir\\x", 32));
    CHECK(!prg32_sd_name_valid("a b", 32));
    CHECK(!prg32_sd_name_valid("a:b", 32));
    CHECK(!prg32_sd_name_valid("caf\xc3\xa9", 32));
    CHECK(!prg32_sd_name_valid("CON", 32));
    CHECK(!prg32_sd_name_valid("con.txt", 32));
    CHECK(!prg32_sd_name_valid("Nul", 32));
    CHECK(!prg32_sd_name_valid("COM1.dat", 32));
    CHECK(!prg32_sd_name_valid("lpt9", 32));
    CHECK(prg32_sd_name_valid("COM0", 32));
    CHECK(prg32_sd_name_valid("CONSOLE.txt", 32));
    CHECK(prg32_sd_name_valid("COM10", 32));
    CHECK(!prg32_sd_name_valid("ab", 1));
    /* A name that fills the buffer without a NUL is refused, not read past. */
    char unterminated[4] = {'a', 'b', 'c', 'd'};
    CHECK(!prg32_sd_name_valid(unterminated, sizeof(unterminated)));

    /* Folders of application identities. */
    check_folder("org.prg32.poing", "org.prg32.poing");
    check_folder("name:Poing", "name_Poing");
    check_folder("a/b\\c*d?e\"f<g>h|i", "a_b_c_d_e_f_g_h_i");
    check_folder("game.", "game");
    check_folder("game...", "game");
    check_folder("...", "_");
    check_folder("", "_");
    check_folder(NULL, "_");
    check_folder(".hidden", "_hidden");
    check_folder("CON", "_ON");
    check_folder("con.game", "_on.game");
    check_folder("a b", "a_b");
    /* 63 bytes are kept, the rest dropped. */
    check_folder("a23456789b123456789c123456789d123456789e123456789f123456789g123xyz",
                 "a23456789b123456789c123456789d123456789e123456789f123456789g123");
    char small[4];
    CHECK(prg32_sd_app_folder("abc", small, sizeof(small)) == 0 && strcmp(small, "abc") == 0);
    CHECK(prg32_sd_app_folder("abcd", small, sizeof(small)) == -1);
    CHECK(prg32_sd_app_folder("abc", NULL, 8) == -1);

    /* Store downloads. */
    char file[72];
    CHECK(prg32_sd_cart_file_name("org.prg32.poing", file, sizeof(file)) == 0 &&
          strcmp(file, "org.prg32.poing.prg32") == 0);
    CHECK(prg32_sd_cart_file_name("my game!", file, sizeof(file)) == 0 &&
          strcmp(file, "my_game_.prg32") == 0);
    CHECK(prg32_sd_cart_file_name("x", file, 8) == 0 && strcmp(file, "x.prg32") == 0);
    CHECK(prg32_sd_cart_file_name("xy", file, 8) == -1);

    /* Cartridge files in PRG32/CARTS. */
    CHECK(prg32_sd_is_cart_file("poing.prg32"));
    CHECK(prg32_sd_is_cart_file("POING.PRG32"));
    CHECK(prg32_sd_is_cart_file("a.Prg32"));
    CHECK(!prg32_sd_is_cart_file(".prg32"));
    CHECK(!prg32_sd_is_cart_file("poing.prg32.tmp"));
    CHECK(!prg32_sd_is_cart_file("poing.prg3"));
    CHECK(!prg32_sd_is_cart_file("poing"));
    CHECK(!prg32_sd_is_cart_file(NULL));

    /* Modes. */
    CHECK(strcmp(prg32_sd_fopen_mode(0u), "rb") == 0);
    CHECK(strcmp(prg32_sd_fopen_mode(1u), "wb") == 0);
    CHECK(strcmp(prg32_sd_fopen_mode(2u), "ab") == 0);
    CHECK(prg32_sd_fopen_mode(3u) == NULL);
    CHECK(prg32_sd_fopen_mode(0xffffffffu) == NULL);

    if (g_failures) {
        printf("%d checks failed\n", g_failures);
        return 1;
    }
    printf("ok\n");
    return 0;
}
