#include "common/buffer.h"

#include <string.h>

void sa_writer_init(sa_writer *writer, uint8_t *data, size_t capacity)
{
    writer->data = data;
    writer->capacity = data != NULL ? capacity : 0;
    writer->length = 0;
    writer->overflow = false;
}

/* Returns true when @p count more bytes fit; otherwise latches overflow. */
static bool writer_reserve(sa_writer *writer, size_t count)
{
    if (writer->overflow || count > writer->capacity - writer->length) {
        writer->overflow = true;
        return false;
    }
    return true;
}

void sa_write_u8(sa_writer *writer, uint8_t value)
{
    if (writer_reserve(writer, 1)) {
        writer->data[writer->length++] = value;
    }
}

void sa_write_u16(sa_writer *writer, uint16_t value)
{
    if (writer_reserve(writer, 2)) {
        writer->data[writer->length++] = (uint8_t)(value >> 8);
        writer->data[writer->length++] = (uint8_t)(value & 0xFFu);
    }
}

void sa_write_u32(sa_writer *writer, uint32_t value)
{
    if (writer_reserve(writer, 4)) {
        for (int shift = 24; shift >= 0; shift -= 8) {
            writer->data[writer->length++] = (uint8_t)((value >> shift) & 0xFFu);
        }
    }
}

void sa_write_bytes(sa_writer *writer, const void *src, size_t count)
{
    if (count == 0) {
        return;
    }
    if (writer_reserve(writer, count)) {
        memcpy(writer->data + writer->length, src, count);
        writer->length += count;
    }
}

void sa_reader_init(sa_reader *reader, const uint8_t *data, size_t length)
{
    reader->data = data;
    reader->length = data != NULL ? length : 0;
    reader->position = 0;
    reader->underflow = false;
}

static bool reader_take(sa_reader *reader, size_t count)
{
    if (reader->underflow || count > reader->length - reader->position) {
        reader->underflow = true;
        return false;
    }
    return true;
}

uint8_t sa_read_u8(sa_reader *reader)
{
    if (!reader_take(reader, 1)) {
        return 0;
    }
    return reader->data[reader->position++];
}

uint16_t sa_read_u16(sa_reader *reader)
{
    if (!reader_take(reader, 2)) {
        return 0;
    }
    const uint16_t high = reader->data[reader->position];
    const uint16_t low = reader->data[reader->position + 1];
    reader->position += 2;
    return (uint16_t)((high << 8) | low);
}

uint32_t sa_read_u32(sa_reader *reader)
{
    if (!reader_take(reader, 4)) {
        return 0;
    }
    uint32_t value = 0;
    for (size_t i = 0; i < 4; ++i) {
        value = (value << 8) | reader->data[reader->position + i];
    }
    reader->position += 4;
    return value;
}

void sa_read_bytes(sa_reader *reader, void *dst, size_t count)
{
    if (count == 0) {
        return;
    }
    if (!reader_take(reader, count)) {
        memset(dst, 0, count);
        return;
    }
    memcpy(dst, reader->data + reader->position, count);
    reader->position += count;
}

size_t sa_reader_remaining(const sa_reader *reader)
{
    return reader->underflow ? 0 : reader->length - reader->position;
}
