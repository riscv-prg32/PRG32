/* Host test of components/prg32/include/prg32_save_data.h (Phase F increment 13).
 *
 * The three save calls the helpers use are faked here over one RAM slot, so
 * the header is compiled exactly as a cartridge includes it. Each case prints
 * one line, "name ok size hex" for a writer and "name ok values left" for a
 * reader; tests/test_save_data.py checks every line against
 * prg32/save/fields.py and against the rules in the header. */

#include <stdio.h>
#include <string.h>

#include "prg32_save_data.h"

/* ---- a one-slot fake of the firmware's save calls ---- */

static uint8_t g_saved[PRG32_SAVE_MAX_SIZE];
static uint32_t g_saved_size;
static uint32_t g_saved_schema;
static int g_has_save;
static int g_write_result;   /* what the next write returns (0: store it) */
static int g_write_calls;

int prg32_save_write(uint32_t slot, uint32_t schema, const void *data, uint32_t size) {
  (void)slot;
  g_write_calls++;
  if (g_write_result != 0) {
    return g_write_result;
  }
  memcpy(g_saved, data, size);
  g_saved_size = size;
  g_saved_schema = schema;
  g_has_save = 1;
  return 0;
}

int prg32_save_read(uint32_t slot, void *buffer, uint32_t capacity) {
  (void)slot;
  if (!g_has_save) {
    return PRG32_SAVE_ERR_NOT_FOUND;
  }
  if (capacity < g_saved_size) {
    return PRG32_SAVE_ERR_TOO_SMALL;
  }
  memcpy(buffer, g_saved, g_saved_size);
  return (int)g_saved_size;
}

int prg32_save_info(uint32_t slot, prg32_save_info_t *info) {
  (void)slot;
  if (!g_has_save) {
    return PRG32_SAVE_ERR_NOT_FOUND;
  }
  memset(info, 0, sizeof(*info));
  info->size = g_saved_size;
  info->schema = g_saved_schema;
  return 0;
}

/* ---- printing ---- */

static void print_writer(const char *name, const prg32_save_writer_t *w) {
  printf("%s ok=%d size=%u hex=", name, prg32_save_writer_ok(w), (unsigned)w->size);
  for (uint32_t i = 0; i < w->size; i++) {
    printf("%02x", w->data[i]);
  }
  printf("\n");
}

static void print_reader_end(const prg32_save_reader_t *r) {
  printf(" ok=%d left=%u\n", prg32_save_reader_ok(r), (unsigned)prg32_save_reader_left(r));
}

int main(void) {
  uint8_t buffer[64];
  uint8_t small[5];
  prg32_save_writer_t w;
  prg32_save_reader_t r;

  /* Every field type, with edge values. */
  prg32_save_writer_init(&w, buffer, sizeof(buffer));
  prg32_save_put_u8(&w, 0xa5u);
  prg32_save_put_u16(&w, 0x1234u);
  prg32_save_put_u32(&w, 0xdeadbeefu);
  prg32_save_put_i16(&w, -2);
  prg32_save_put_i32(&w, -123456789);
  prg32_save_put_i32(&w, INT32_MIN);
  prg32_save_put_bytes(&w, "PRG32", 5u);
  print_writer("write_all", &w);

  prg32_save_reader_init(&r, buffer, w.size, 7u);
  {
    /* One get per statement: the order of a call's arguments is unspecified. */
    uint8_t u8 = prg32_save_get_u8(&r);
    uint16_t u16 = prg32_save_get_u16(&r);
    uint32_t u32 = prg32_save_get_u32(&r);
    int16_t i16 = prg32_save_get_i16(&r);
    int32_t i32 = prg32_save_get_i32(&r);
    int32_t min = prg32_save_get_i32(&r);
    printf("read_all u8=%u u16=%u u32=%lu i16=%d i32=%ld min=%ld", (unsigned)u8, (unsigned)u16,
           (unsigned long)u32, (int)i16, (long)i32, (long)min);
  }
  {
    char text[6] = {0};
    prg32_save_get_bytes(&r, text, 5u);
    printf(" text=%s schema=%u", text, (unsigned)r.schema);
  }
  print_reader_end(&r);

  /* A put that does not fit fails, writes nothing, and stops later puts. */
  prg32_save_writer_init(&w, small, sizeof(small));
  prg32_save_put_u32(&w, 1u);
  prg32_save_put_u16(&w, 2u);   /* needs 2, 1 left */
  prg32_save_put_u8(&w, 3u);    /* would fit, but the writer has failed */
  print_writer("write_overflow", &w);

  /* Exactly full is fine. */
  prg32_save_writer_init(&w, small, sizeof(small));
  prg32_save_put_u32(&w, 0x01020304u);
  prg32_save_put_u8(&w, 5u);
  print_writer("write_exact", &w);

  /* A NULL buffer has no room; NULL bytes with a count fail. */
  prg32_save_writer_init(&w, 0, 100u);
  prg32_save_put_u8(&w, 1u);
  print_writer("write_null_buffer", &w);
  prg32_save_writer_init(&w, buffer, sizeof(buffer));
  prg32_save_put_bytes(&w, 0, 3u);
  print_writer("write_null_bytes", &w);
  prg32_save_writer_init(&w, buffer, sizeof(buffer));
  prg32_save_put_bytes(&w, 0, 0u);
  print_writer("write_null_zero", &w);

  /* A count near 2^32 must not wrap the bounds check. */
  prg32_save_writer_init(&w, buffer, sizeof(buffer));
  prg32_save_put_u8(&w, 9u);
  prg32_save_put_bytes(&w, buffer, 0xffffffffu);
  print_writer("write_huge", &w);

  /* A get past the end fails, returns 0, and stops later gets. */
  {
    static const uint8_t three[3] = {0x11u, 0x22u, 0x33u};
    prg32_save_reader_init(&r, three, sizeof(three), 1u);
    uint16_t a = prg32_save_get_u16(&r);
    uint16_t b = prg32_save_get_u16(&r);   /* 1 byte left */
    uint8_t c = prg32_save_get_u8(&r);     /* would fit, but failed */
    printf("read_short a=%u b=%u c=%u", (unsigned)a, (unsigned)b, (unsigned)c);
    print_reader_end(&r);

    uint8_t out[2] = {0xeeu, 0xeeu};
    prg32_save_reader_init(&r, three, sizeof(three), 1u);
    prg32_save_get_u8(&r);
    prg32_save_get_bytes(&r, out, 0xffffffffu);
    printf("read_huge out=%02x%02x", out[0], out[1]);
    print_reader_end(&r);

    /* An older layout read by newer code: the extra field fails; a newer
     * layout read by older code leaves bytes. */
    prg32_save_reader_init(&r, three, sizeof(three), 1u);
    prg32_save_get_u8(&r);
    printf("read_left");
    print_reader_end(&r);
  }

  /* Commit and load through the save calls. */
  g_has_save = 0;
  prg32_save_writer_init(&w, buffer, sizeof(buffer));
  prg32_save_put_u32(&w, 42u);
  prg32_save_put_i32(&w, -1);
  /* Commit before printf reads the fake's counters: C leaves the order of a
   * call's arguments unspecified (Clang goes left to right, GCC right to left). */
  {
    int result = prg32_save_writer_commit(&w, 0u, 3u);
    printf("commit result=%d calls=%d saved=%u schema=%u\n", result, g_write_calls,
           (unsigned)g_saved_size, (unsigned)g_saved_schema);
  }

  memset(buffer, 0, sizeof(buffer));
  {
    int result = prg32_save_reader_load(&r, 0u, buffer, sizeof(buffer));
    uint32_t level = prg32_save_get_u32(&r);
    int32_t score = prg32_save_get_i32(&r);
    printf("load result=%d schema=%u level=%lu score=%ld", result, (unsigned)r.schema,
           (unsigned long)level, (long)score);
    print_reader_end(&r);
  }

  /* A failed writer is never committed. */
  g_write_calls = 0;
  prg32_save_writer_init(&w, small, sizeof(small));
  prg32_save_put_u32(&w, 1u);
  prg32_save_put_u32(&w, 2u);
  {
    int result = prg32_save_writer_commit(&w, 0u, 3u);
    printf("commit_failed result=%d calls=%d\n", result, g_write_calls);
  }

  /* The firmware's error comes back unchanged (here PRG32_SAVE_ERR_BUSY). */
  g_write_result = PRG32_SAVE_ERR_BUSY;
  prg32_save_writer_init(&w, buffer, sizeof(buffer));
  prg32_save_put_u8(&w, 1u);
  {
    int result = prg32_save_writer_commit(&w, 0u, 3u);
    printf("commit_busy result=%d calls=%d\n", result, g_write_calls);
  }
  g_write_result = 0;

  /* A load error leaves the reader failed and every get 0. */
  {
    int result = prg32_save_reader_load(&r, 0u, small, 2u);   /* the save is 8 bytes */
    printf("load_too_small result=%d u8=%u", result, (unsigned)prg32_save_get_u8(&r));
    print_reader_end(&r);
    g_has_save = 0;
    result = prg32_save_reader_load(&r, 0u, buffer, sizeof(buffer));
    printf("load_missing result=%d u32=%lu", result, (unsigned long)prg32_save_get_u32(&r));
    print_reader_end(&r);
  }
  return 0;
}
