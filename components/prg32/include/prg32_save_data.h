#ifndef PRG32_SAVE_DATA_H
#define PRG32_SAVE_DATA_H

/* Save data helpers for cartridges (Phase F increment 13).
 *
 * A save is a byte string. Writing a C struct with prg32_save_write(slot,
 * schema, &state, sizeof(state)) stores whatever padding and byte order the
 * compiler chose, and a pointer inside the struct means nothing after a
 * restart. These helpers write each field one after the other, little-endian,
 * with no padding, so the bytes are the same on every target (ESP32-C6,
 * ESP32-P4, QEMU, PRG32-QT, PRG32-iOS) and a host can read them with
 * prg32/save/fields.py.
 *
 * Writing:
 *
 *     uint8_t bytes[16];
 *     prg32_save_writer_t w;
 *     prg32_save_writer_init(&w, bytes, sizeof(bytes));
 *     prg32_save_put_u32(&w, level);
 *     prg32_save_put_i32(&w, best_score);
 *     prg32_save_put_u8(&w, sound_on);
 *     result = prg32_save_writer_commit(&w, 0, MY_SCHEMA);
 *
 * Reading:
 *
 *     prg32_save_reader_t r;
 *     if (prg32_save_reader_load(&r, 0, bytes, sizeof(bytes)) == 0) {
 *         level = prg32_save_get_u32(&r);
 *         best_score = prg32_save_get_i32(&r);
 *         sound_on = prg32_save_get_u8(&r);
 *     }
 *     if (!prg32_save_reader_ok(&r)) { ...use defaults... }
 *
 * A put that does not fit, or a get past the end of the save, sets `failed`
 * and changes nothing more: the next puts and gets do nothing (gets return 0),
 * so a cartridge checks once at the end. A failed writer is never committed
 * (PRG32_SAVE_ERR_TOO_SMALL), so a save is never cut short.
 *
 * Header only, C99, no C library: everything is static inline and compiles
 * into the cartridge. It adds nothing to the ABI. Specification:
 * docs/software/save_abi.md#save-data-helpers. */

#include <stdint.h>
#include "prg32.h"

typedef struct {
  uint8_t *data;      /* the cartridge's buffer */
  uint32_t capacity;  /* its size in bytes */
  uint32_t size;      /* bytes written so far */
  uint8_t failed;     /* 1 once a put did not fit */
} prg32_save_writer_t;

typedef struct {
  const uint8_t *data;
  uint32_t size;      /* bytes in the save */
  uint32_t offset;    /* the next byte to read */
  uint32_t schema;    /* the save's schema, from prg32_save_reader_load() */
  uint8_t failed;     /* 1 once a get ran past the end, or the load failed */
} prg32_save_reader_t;

/* ---- writing ---- */

static inline void prg32_save_writer_init(prg32_save_writer_t *w, void *buffer, uint32_t capacity) {
  w->data = (uint8_t *)buffer;
  w->capacity = buffer ? capacity : 0u;
  w->size = 0u;
  w->failed = 0u;
}

/* 1 if count more bytes fit; otherwise marks the writer failed. */
static inline int prg32_save_writer_room(prg32_save_writer_t *w, uint32_t count) {
  if (w->failed || count > w->capacity - w->size) {
    w->failed = 1u;
    return 0;
  }
  return 1;
}

static inline void prg32_save_put_u8(prg32_save_writer_t *w, uint8_t value) {
  if (prg32_save_writer_room(w, 1u)) {
    w->data[w->size++] = value;
  }
}

static inline void prg32_save_put_u16(prg32_save_writer_t *w, uint16_t value) {
  if (prg32_save_writer_room(w, 2u)) {
    w->data[w->size++] = (uint8_t)(value & 0xffu);
    w->data[w->size++] = (uint8_t)(value >> 8);
  }
}

static inline void prg32_save_put_u32(prg32_save_writer_t *w, uint32_t value) {
  if (prg32_save_writer_room(w, 4u)) {
    w->data[w->size++] = (uint8_t)(value & 0xffu);
    w->data[w->size++] = (uint8_t)((value >> 8) & 0xffu);
    w->data[w->size++] = (uint8_t)((value >> 16) & 0xffu);
    w->data[w->size++] = (uint8_t)(value >> 24);
  }
}

/* Signed values are stored as their two's complement bits. */
static inline void prg32_save_put_i16(prg32_save_writer_t *w, int16_t value) {
  prg32_save_put_u16(w, (uint16_t)value);
}

static inline void prg32_save_put_i32(prg32_save_writer_t *w, int32_t value) {
  prg32_save_put_u32(w, (uint32_t)value);
}

/* count bytes as they are: text, a map, an array of uint8_t. */
static inline void prg32_save_put_bytes(prg32_save_writer_t *w, const void *bytes, uint32_t count) {
  const uint8_t *from = (const uint8_t *)bytes;
  if (count > 0u && from == 0) {
    w->failed = 1u;
    return;
  }
  if (prg32_save_writer_room(w, count)) {
    for (uint32_t i = 0; i < count; i++) {
      w->data[w->size++] = from[i];
    }
  }
}

static inline int prg32_save_writer_ok(const prg32_save_writer_t *w) {
  return !w->failed;
}

/* Writes the bytes put so far to slot with schema: the result of
 * prg32_save_write() (0, PRG32_SAVE_ERR_BUSY, ...), or
 * PRG32_SAVE_ERR_TOO_SMALL without a call when a put did not fit. */
static inline int prg32_save_writer_commit(const prg32_save_writer_t *w, uint32_t slot, uint32_t schema) {
  if (w->failed) {
    return PRG32_SAVE_ERR_TOO_SMALL;
  }
  return prg32_save_write(slot, schema, w->data, w->size);
}

/* ---- reading ---- */

/* Reads bytes already in a buffer (a save read some other way). */
static inline void prg32_save_reader_init(prg32_save_reader_t *r, const void *bytes, uint32_t size, uint32_t schema) {
  r->data = (const uint8_t *)bytes;
  r->size = bytes ? size : 0u;
  r->offset = 0u;
  r->schema = schema;
  r->failed = 0u;
}

/* Reads slot into buffer and starts reading it: 0, or the error of
 * prg32_save_info() or prg32_save_read() (PRG32_SAVE_ERR_NOT_FOUND for an
 * empty slot, PRG32_SAVE_ERR_TOO_SMALL for a save larger than capacity).
 * On an error the reader is failed and every get returns 0. */
static inline int prg32_save_reader_load(prg32_save_reader_t *r, uint32_t slot, void *buffer, uint32_t capacity) {
  prg32_save_info_t info;
  prg32_save_reader_init(r, buffer, 0u, 0u);
  r->failed = 1u;
  int result = prg32_save_info(slot, &info);
  if (result != 0) {
    return result;
  }
  result = prg32_save_read(slot, buffer, capacity);
  if (result < 0) {
    return result;
  }
  prg32_save_reader_init(r, buffer, (uint32_t)result, info.schema);
  return 0;
}

/* 1 if count more bytes are left; otherwise marks the reader failed. */
static inline int prg32_save_reader_has(prg32_save_reader_t *r, uint32_t count) {
  if (r->failed || count > r->size - r->offset) {
    r->failed = 1u;
    return 0;
  }
  return 1;
}

static inline uint8_t prg32_save_get_u8(prg32_save_reader_t *r) {
  if (!prg32_save_reader_has(r, 1u)) {
    return 0u;
  }
  return r->data[r->offset++];
}

static inline uint16_t prg32_save_get_u16(prg32_save_reader_t *r) {
  if (!prg32_save_reader_has(r, 2u)) {
    return 0u;
  }
  uint16_t value = (uint16_t)r->data[r->offset];
  value |= (uint16_t)((uint16_t)r->data[r->offset + 1u] << 8);
  r->offset += 2u;
  return value;
}

static inline uint32_t prg32_save_get_u32(prg32_save_reader_t *r) {
  if (!prg32_save_reader_has(r, 4u)) {
    return 0u;
  }
  uint32_t value = (uint32_t)r->data[r->offset];
  value |= (uint32_t)r->data[r->offset + 1u] << 8;
  value |= (uint32_t)r->data[r->offset + 2u] << 16;
  value |= (uint32_t)r->data[r->offset + 3u] << 24;
  r->offset += 4u;
  return value;
}

static inline int16_t prg32_save_get_i16(prg32_save_reader_t *r) {
  return (int16_t)prg32_save_get_u16(r);
}

static inline int32_t prg32_save_get_i32(prg32_save_reader_t *r) {
  return (int32_t)prg32_save_get_u32(r);
}

/* Copies count bytes into out; on failure out is left unchanged. */
static inline void prg32_save_get_bytes(prg32_save_reader_t *r, void *out, uint32_t count) {
  uint8_t *to = (uint8_t *)out;
  if (count > 0u && to == 0) {
    r->failed = 1u;
    return;
  }
  if (prg32_save_reader_has(r, count)) {
    for (uint32_t i = 0; i < count; i++) {
      to[i] = r->data[r->offset++];
    }
  }
}

static inline int prg32_save_reader_ok(const prg32_save_reader_t *r) {
  return !r->failed;
}

/* Bytes not read yet: a newer layout may have appended fields. */
static inline uint32_t prg32_save_reader_left(const prg32_save_reader_t *r) {
  return r->failed ? 0u : r->size - r->offset;
}

#endif
