/**
 * @file buffer.h
 * @brief Bounds-checked big-endian serialisation helpers.
 *
 * Design note ("define errors out of existence"): instead of checking the
 * result of every single read/write, the writer and reader carry a *sticky*
 * error flag. Once an operation would overflow/underflow the flag is set,
 * all further operations become no-ops (reads return 0) and the caller checks
 * the flag exactly once at the end. Encoders and decoders therefore read like
 * straight-line code while remaining memory-safe.
 */
#ifndef SA_COMMON_BUFFER_H
#define SA_COMMON_BUFFER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/** Appends bytes into caller-owned memory. */
typedef struct sa_writer {
    uint8_t *data;
    size_t capacity;
    size_t length;
    bool overflow; /**< Sticky: set once a write did not fit. */
} sa_writer;

/** Consumes bytes from caller-owned memory. */
typedef struct sa_reader {
    const uint8_t *data;
    size_t length;
    size_t position;
    bool underflow; /**< Sticky: set once a read ran past the end. */
} sa_reader;

void sa_writer_init(sa_writer *writer, uint8_t *data, size_t capacity);
void sa_write_u8(sa_writer *writer, uint8_t value);
void sa_write_u16(sa_writer *writer, uint16_t value);
void sa_write_u32(sa_writer *writer, uint32_t value);
void sa_write_bytes(sa_writer *writer, const void *src, size_t count);

void sa_reader_init(sa_reader *reader, const uint8_t *data, size_t length);
uint8_t sa_read_u8(sa_reader *reader);
uint16_t sa_read_u16(sa_reader *reader);
uint32_t sa_read_u32(sa_reader *reader);
/** Copies @p count bytes to @p dst; on underflow @p dst is zero-filled. */
void sa_read_bytes(sa_reader *reader, void *dst, size_t count);
size_t sa_reader_remaining(const sa_reader *reader);

#endif /* SA_COMMON_BUFFER_H */
