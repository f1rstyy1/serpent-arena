#include "common/protocol.h"

#include "common/buffer.h"

#include <string.h>

enum {
    ASCII_FIRST_PRINTABLE = 0x20,
    ASCII_LAST_PRINTABLE = 0x7E,
    NAME_REPLACEMENT_CHAR = '_',
    PLAYER_FLAG_ALIVE = 0x01
};

/* ------------------------------------------------------------------------ */
/* Names                                                                     */
/* ------------------------------------------------------------------------ */

sa_status sa_sanitize_name(const char *input, size_t length, char out[SA_NAME_BUF])
{
    if (input == NULL || out == NULL) {
        return SA_ERR_INVALID_ARG;
    }
    size_t begin = 0;
    size_t end = length;
    while (begin < end && input[begin] == ' ') {
        ++begin;
    }
    while (end > begin && input[end - 1] == ' ') {
        --end;
    }
    const size_t trimmed = end - begin;
    if (trimmed == 0 || trimmed > SA_MAX_NAME_LEN) {
        return SA_ERR_INVALID_ARG;
    }
    for (size_t i = 0; i < trimmed; ++i) {
        const unsigned char c = (unsigned char)input[begin + i];
        const bool printable = c >= ASCII_FIRST_PRINTABLE && c <= ASCII_LAST_PRINTABLE;
        out[i] = printable ? (char)c : (char)NAME_REPLACEMENT_CHAR;
    }
    out[trimmed] = '\0';
    return SA_OK;
}

static void write_name(sa_writer *writer, const char *name)
{
    const size_t length = strnlen(name, SA_MAX_NAME_LEN);
    sa_write_u8(writer, (uint8_t)length);
    sa_write_bytes(writer, name, length);
}

/* Reads a length-prefixed name; returns false if structurally invalid. */
static bool read_name(sa_reader *reader, char out[SA_NAME_BUF], bool *name_ok)
{
    const uint8_t length = sa_read_u8(reader);
    if (length > SA_MAX_NAME_LEN) {
        return false;
    }
    char raw[SA_NAME_BUF] = {0};
    sa_read_bytes(reader, raw, length);
    if (reader->underflow) {
        return false;
    }
    *name_ok = sa_sanitize_name(raw, length, out) == SA_OK;
    return true;
}

const char *sa_reject_reason_str(sa_reject_reason reason)
{
    switch (reason) {
    case SA_REJECT_SERVER_FULL:
        return "server is full";
    case SA_REJECT_BAD_NAME:
        return "invalid player name";
    case SA_REJECT_VERSION:
        return "incompatible protocol version";
    case SA_REJECT_PROTOCOL:
        return "protocol error";
    }
    return "unknown reason";
}

/* ------------------------------------------------------------------------ */
/* Framing                                                                   */
/* ------------------------------------------------------------------------ */

sa_status sa_frame_header_decode(const uint8_t bytes[SA_FRAME_HEADER_SIZE], sa_frame_header *out)
{
    if (bytes == NULL || out == NULL) {
        return SA_ERR_INVALID_ARG;
    }
    const uint8_t version = bytes[0];
    const uint8_t type = bytes[1];
    const uint16_t length = (uint16_t)((bytes[2] << 8) | bytes[3]);

    if (version != SA_PROTOCOL_VERSION) {
        return SA_ERR_VERSION;
    }
    if (type < SA_MSG_HELLO || type > SA_MSG_BYE) {
        return SA_ERR_PROTOCOL;
    }
    if (length > SA_MAX_PAYLOAD) {
        return SA_ERR_TOO_LARGE;
    }
    out->version = version;
    out->type = (sa_msg_type)type;
    out->length = length;
    return SA_OK;
}

static void frame_begin(sa_writer *writer, uint8_t *out, size_t capacity, sa_msg_type type)
{
    sa_writer_init(writer, out, capacity);
    sa_write_u8(writer, SA_PROTOCOL_VERSION);
    sa_write_u8(writer, (uint8_t)type);
    sa_write_u16(writer, 0); /* patched by frame_finish */
}

static sa_status frame_finish(sa_writer *writer, size_t *out_len)
{
    if (writer->overflow) {
        return SA_ERR_TOO_LARGE;
    }
    const size_t payload = writer->length - SA_FRAME_HEADER_SIZE;
    if (payload > SA_MAX_PAYLOAD) {
        return SA_ERR_TOO_LARGE;
    }
    writer->data[2] = (uint8_t)(payload >> 8);
    writer->data[3] = (uint8_t)(payload & 0xFFu);
    if (out_len != NULL) {
        *out_len = writer->length;
    }
    return SA_OK;
}

/* A payload is valid only if it was consumed exactly: no truncation, no
 * trailing garbage. */
static sa_status reader_finish(const sa_reader *reader)
{
    if (reader->underflow || sa_reader_remaining(reader) != 0) {
        return SA_ERR_PROTOCOL;
    }
    return SA_OK;
}

/* ------------------------------------------------------------------------ */
/* Encoders                                                                  */
/* ------------------------------------------------------------------------ */

sa_status sa_encode_hello(const sa_msg_hello *msg, uint8_t *out, size_t capacity, size_t *out_len)
{
    if (msg == NULL || out == NULL) {
        return SA_ERR_INVALID_ARG;
    }
    char clean[SA_NAME_BUF];
    if (sa_sanitize_name(msg->name, strnlen(msg->name, SA_NAME_BUF), clean) != SA_OK) {
        return SA_ERR_INVALID_ARG;
    }
    sa_writer writer;
    frame_begin(&writer, out, capacity, SA_MSG_HELLO);
    write_name(&writer, clean);
    return frame_finish(&writer, out_len);
}

sa_status sa_encode_welcome(const sa_msg_welcome *msg, uint8_t *out, size_t capacity,
                            size_t *out_len)
{
    if (msg == NULL || out == NULL || msg->player_id >= SA_MAX_PLAYERS) {
        return SA_ERR_INVALID_ARG;
    }
    sa_writer writer;
    frame_begin(&writer, out, capacity, SA_MSG_WELCOME);
    sa_write_u8(&writer, msg->player_id);
    sa_write_u8(&writer, msg->width);
    sa_write_u8(&writer, msg->height);
    sa_write_u16(&writer, msg->tick_ms);
    return frame_finish(&writer, out_len);
}

sa_status sa_encode_reject(const sa_msg_reject *msg, uint8_t *out, size_t capacity,
                           size_t *out_len)
{
    if (msg == NULL || out == NULL) {
        return SA_ERR_INVALID_ARG;
    }
    sa_writer writer;
    frame_begin(&writer, out, capacity, SA_MSG_REJECT);
    sa_write_u8(&writer, (uint8_t)msg->reason);
    return frame_finish(&writer, out_len);
}

sa_status sa_encode_input(const sa_msg_input *msg, uint8_t *out, size_t capacity, size_t *out_len)
{
    if (msg == NULL || out == NULL || !sa_direction_is_valid((int)msg->direction)) {
        return SA_ERR_INVALID_ARG;
    }
    sa_writer writer;
    frame_begin(&writer, out, capacity, SA_MSG_INPUT);
    sa_write_u8(&writer, (uint8_t)msg->direction);
    return frame_finish(&writer, out_len);
}

sa_status sa_encode_bye(uint8_t *out, size_t capacity, size_t *out_len)
{
    if (out == NULL) {
        return SA_ERR_INVALID_ARG;
    }
    sa_writer writer;
    frame_begin(&writer, out, capacity, SA_MSG_BYE);
    return frame_finish(&writer, out_len);
}

static bool snapshot_is_valid(const sa_snapshot *snap)
{
    if (snap->food_count > SA_MAX_FOOD || snap->player_count > SA_MAX_PLAYERS) {
        return false;
    }
    for (size_t i = 0; i < snap->player_count; ++i) {
        const sa_snapshot_player *player = &snap->players[i];
        if (player->id >= SA_MAX_PLAYERS || player->length > SA_MAX_SNAKE_LEN) {
            return false;
        }
    }
    return true;
}

sa_status sa_encode_state(const sa_snapshot *msg, uint8_t *out, size_t capacity, size_t *out_len)
{
    if (msg == NULL || out == NULL || !snapshot_is_valid(msg)) {
        return SA_ERR_INVALID_ARG;
    }
    sa_writer writer;
    frame_begin(&writer, out, capacity, SA_MSG_STATE);
    sa_write_u32(&writer, msg->tick);
    sa_write_u8(&writer, msg->width);
    sa_write_u8(&writer, msg->height);
    sa_write_u8(&writer, msg->food_count);
    for (size_t i = 0; i < msg->food_count; ++i) {
        sa_write_u8(&writer, msg->food[i].x);
        sa_write_u8(&writer, msg->food[i].y);
    }
    sa_write_u8(&writer, msg->player_count);
    for (size_t i = 0; i < msg->player_count; ++i) {
        const sa_snapshot_player *player = &msg->players[i];
        sa_write_u8(&writer, player->id);
        sa_write_u8(&writer, player->alive ? PLAYER_FLAG_ALIVE : 0);
        sa_write_u16(&writer, player->score);
        write_name(&writer, player->name);
        sa_write_u16(&writer, player->length);
        for (size_t s = 0; s < player->length; ++s) {
            sa_write_u8(&writer, player->body[s].x);
            sa_write_u8(&writer, player->body[s].y);
        }
    }
    return frame_finish(&writer, out_len);
}

/* ------------------------------------------------------------------------ */
/* Decoders                                                                  */
/* ------------------------------------------------------------------------ */

sa_status sa_decode_hello(const uint8_t *payload, size_t length, sa_msg_hello *out)
{
    if (out == NULL) {
        return SA_ERR_INVALID_ARG;
    }
    memset(out, 0, sizeof *out); /* never leave the name uninitialised */
    sa_reader reader;
    sa_reader_init(&reader, payload, length);
    bool name_ok = false;
    if (!read_name(&reader, out->name, &name_ok)) {
        memset(out, 0, sizeof *out);
        return SA_ERR_PROTOCOL;
    }
    sa_status status = reader_finish(&reader);
    if (status == SA_OK && !name_ok) {
        status = SA_ERR_INVALID_ARG;
    }
    if (status != SA_OK) {
        memset(out, 0, sizeof *out);
    }
    return status;
}

sa_status sa_decode_welcome(const uint8_t *payload, size_t length, sa_msg_welcome *out)
{
    if (out == NULL) {
        return SA_ERR_INVALID_ARG;
    }
    sa_reader reader;
    sa_reader_init(&reader, payload, length);
    sa_msg_welcome msg;
    msg.player_id = sa_read_u8(&reader);
    msg.width = sa_read_u8(&reader);
    msg.height = sa_read_u8(&reader);
    msg.tick_ms = sa_read_u16(&reader);
    const sa_status status = reader_finish(&reader);
    if (status != SA_OK) {
        return status;
    }
    if (msg.player_id >= SA_MAX_PLAYERS || msg.width < SA_MIN_BOARD_W ||
        msg.width > SA_MAX_BOARD_W || msg.height < SA_MIN_BOARD_H ||
        msg.height > SA_MAX_BOARD_H || msg.tick_ms == 0) {
        return SA_ERR_PROTOCOL;
    }
    *out = msg;
    return SA_OK;
}

sa_status sa_decode_reject(const uint8_t *payload, size_t length, sa_msg_reject *out)
{
    if (out == NULL) {
        return SA_ERR_INVALID_ARG;
    }
    sa_reader reader;
    sa_reader_init(&reader, payload, length);
    const uint8_t reason = sa_read_u8(&reader);
    const sa_status status = reader_finish(&reader);
    if (status != SA_OK) {
        return status;
    }
    if (reason < SA_REJECT_SERVER_FULL || reason > SA_REJECT_PROTOCOL) {
        return SA_ERR_PROTOCOL;
    }
    out->reason = (sa_reject_reason)reason;
    return SA_OK;
}

sa_status sa_decode_input(const uint8_t *payload, size_t length, sa_msg_input *out)
{
    if (out == NULL) {
        return SA_ERR_INVALID_ARG;
    }
    sa_reader reader;
    sa_reader_init(&reader, payload, length);
    const uint8_t direction = sa_read_u8(&reader);
    const sa_status status = reader_finish(&reader);
    if (status != SA_OK) {
        return status;
    }
    if (!sa_direction_is_valid(direction)) {
        return SA_ERR_PROTOCOL;
    }
    out->direction = (sa_direction)direction;
    return SA_OK;
}

static bool read_point(sa_reader *reader, uint8_t width, uint8_t height, sa_point *out)
{
    out->x = sa_read_u8(reader);
    out->y = sa_read_u8(reader);
    return !reader->underflow && out->x < width && out->y < height;
}

static bool read_player(sa_reader *reader, uint8_t width, uint8_t height,
                        sa_snapshot_player *player)
{
    player->id = sa_read_u8(reader);
    const uint8_t flags = sa_read_u8(reader);
    player->score = sa_read_u16(reader);
    bool name_ok = false;
    if (!read_name(reader, player->name, &name_ok) || !name_ok) {
        return false;
    }
    player->length = sa_read_u16(reader);
    if (reader->underflow || player->id >= SA_MAX_PLAYERS ||
        player->length > SA_MAX_SNAKE_LEN || (flags & ~PLAYER_FLAG_ALIVE) != 0) {
        return false;
    }
    player->alive = (flags & PLAYER_FLAG_ALIVE) != 0;
    for (size_t s = 0; s < player->length; ++s) {
        if (!read_point(reader, width, height, &player->body[s])) {
            return false;
        }
    }
    return true;
}

sa_status sa_decode_state(const uint8_t *payload, size_t length, sa_snapshot *out)
{
    if (out == NULL) {
        return SA_ERR_INVALID_ARG;
    }
    sa_reader reader;
    sa_reader_init(&reader, payload, length);

    /* Decode into the caller's struct directly (it is ~2 KiB); on failure
     * it is reset so callers never observe a half-decoded snapshot. */
    memset(out, 0, sizeof *out);
    sa_status status = SA_ERR_PROTOCOL;

    out->tick = sa_read_u32(&reader);
    out->width = sa_read_u8(&reader);
    out->height = sa_read_u8(&reader);
    out->food_count = sa_read_u8(&reader);
    if (reader.underflow || out->width < SA_MIN_BOARD_W || out->width > SA_MAX_BOARD_W ||
        out->height < SA_MIN_BOARD_H || out->height > SA_MAX_BOARD_H ||
        out->food_count > SA_MAX_FOOD) {
        goto fail;
    }
    for (size_t i = 0; i < out->food_count; ++i) {
        if (!read_point(&reader, out->width, out->height, &out->food[i])) {
            goto fail;
        }
    }
    out->player_count = sa_read_u8(&reader);
    if (reader.underflow || out->player_count > SA_MAX_PLAYERS) {
        goto fail;
    }
    unsigned seen_ids = 0;
    for (size_t i = 0; i < out->player_count; ++i) {
        sa_snapshot_player *player = &out->players[i];
        if (!read_player(&reader, out->width, out->height, player)) {
            goto fail;
        }
        const unsigned bit = 1u << player->id;
        if ((seen_ids & bit) != 0) {
            goto fail; /* duplicate player id */
        }
        seen_ids |= bit;
    }
    status = reader_finish(&reader);
    if (status == SA_OK) {
        return SA_OK;
    }

fail:
    memset(out, 0, sizeof *out);
    return SA_ERR_PROTOCOL;
}
