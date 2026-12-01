/**
 * @file protocol.h
 * @brief Serpent Arena wire protocol (version 1).
 *
 * Every message is a *frame*: a fixed 4-byte header followed by a payload.
 *
 *     +---------+---------+-----------------+--------------------+
 *     | version |  type   | payload length  |  payload ...       |
 *     |  u8     |  u8     |  u16 big-endian |  `length` bytes    |
 *     +---------+---------+-----------------+--------------------+
 *
 * Length-prefixed framing turns the TCP byte stream into discrete messages
 * and lets the receiver reject oversized frames *before* reading them.
 * All multi-byte integers are big-endian (network byte order).
 *
 * Every decoder fully validates its input: lengths, enum values, coordinates
 * and counts are range-checked, trailing bytes are rejected and player names
 * are sanitised. A decoded message can therefore be trusted by the rest of
 * the program. See docs/PROTOCOL.md for the full byte-level specification.
 */
#ifndef SA_COMMON_PROTOCOL_H
#define SA_COMMON_PROTOCOL_H

#include "common/status.h"
#include "common/types.h"

#include <stddef.h>
#include <stdint.h>

enum {
    SA_PROTOCOL_VERSION = 1,
    SA_FRAME_HEADER_SIZE = 4,
    SA_MAX_PAYLOAD = 4096,
    SA_MAX_FRAME = SA_FRAME_HEADER_SIZE + SA_MAX_PAYLOAD
};

/** Message types. Values are part of the wire format. */
typedef enum sa_msg_type {
    SA_MSG_HELLO = 1,   /**< C->S: join request with player name. */
    SA_MSG_WELCOME = 2, /**< S->C: join accepted, assigned player id. */
    SA_MSG_REJECT = 3,  /**< S->C: join refused, with reason. */
    SA_MSG_INPUT = 4,   /**< C->S: change direction. */
    SA_MSG_STATE = 5,   /**< S->C: full world snapshot, once per tick. */
    SA_MSG_BYE = 6      /**< C->S: graceful disconnect. */
} sa_msg_type;

typedef enum sa_reject_reason {
    SA_REJECT_SERVER_FULL = 1,
    SA_REJECT_BAD_NAME = 2,
    SA_REJECT_VERSION = 3,
    SA_REJECT_PROTOCOL = 4
} sa_reject_reason;

typedef struct sa_frame_header {
    uint8_t version;
    sa_msg_type type;
    uint16_t length; /**< Payload length in bytes (<= SA_MAX_PAYLOAD). */
} sa_frame_header;

typedef struct sa_msg_hello {
    char name[SA_NAME_BUF];
} sa_msg_hello;

typedef struct sa_msg_welcome {
    uint8_t player_id;
    uint8_t width;
    uint8_t height;
    uint16_t tick_ms;
} sa_msg_welcome;

typedef struct sa_msg_reject {
    sa_reject_reason reason;
} sa_msg_reject;

typedef struct sa_msg_input {
    sa_direction direction;
} sa_msg_input;

/** One player as seen by clients. body[0] is the head. */
typedef struct sa_snapshot_player {
    uint8_t id;
    bool alive;
    uint16_t score;
    char name[SA_NAME_BUF];
    uint16_t length;
    sa_point body[SA_MAX_SNAKE_LEN];
} sa_snapshot_player;

/** Complete, self-contained world state broadcast every tick. */
typedef struct sa_snapshot {
    uint32_t tick;
    uint8_t width;
    uint8_t height;
    uint8_t food_count;
    sa_point food[SA_MAX_FOOD];
    uint8_t player_count;
    sa_snapshot_player players[SA_MAX_PLAYERS];
} sa_snapshot;

/**
 * Validates and decodes a frame header.
 * @return SA_OK, SA_ERR_VERSION (unknown version), SA_ERR_PROTOCOL (unknown
 *         type) or SA_ERR_TOO_LARGE (length > SA_MAX_PAYLOAD).
 */
SA_NODISCARD sa_status sa_frame_header_decode(const uint8_t bytes[SA_FRAME_HEADER_SIZE],
                                              sa_frame_header *out);

/*
 * Encoders write a *complete frame* (header + payload) into @p out.
 * They return SA_ERR_INVALID_ARG for invalid messages and SA_ERR_TOO_LARGE
 * when @p capacity is insufficient; @p out_len receives the frame size.
 */
SA_NODISCARD sa_status sa_encode_hello(const sa_msg_hello *msg, uint8_t *out, size_t capacity,
                                       size_t *out_len);
SA_NODISCARD sa_status sa_encode_welcome(const sa_msg_welcome *msg, uint8_t *out,
                                         size_t capacity, size_t *out_len);
SA_NODISCARD sa_status sa_encode_reject(const sa_msg_reject *msg, uint8_t *out, size_t capacity,
                                        size_t *out_len);
SA_NODISCARD sa_status sa_encode_input(const sa_msg_input *msg, uint8_t *out, size_t capacity,
                                       size_t *out_len);
SA_NODISCARD sa_status sa_encode_state(const sa_snapshot *msg, uint8_t *out, size_t capacity,
                                       size_t *out_len);
SA_NODISCARD sa_status sa_encode_bye(uint8_t *out, size_t capacity, size_t *out_len);

/*
 * Decoders parse a *payload* (the bytes after the header). They return
 * SA_ERR_PROTOCOL for malformed payloads; sa_decode_hello additionally
 * returns SA_ERR_INVALID_ARG when the player name is unacceptable.
 */
SA_NODISCARD sa_status sa_decode_hello(const uint8_t *payload, size_t length, sa_msg_hello *out);
SA_NODISCARD sa_status sa_decode_welcome(const uint8_t *payload, size_t length,
                                         sa_msg_welcome *out);
SA_NODISCARD sa_status sa_decode_reject(const uint8_t *payload, size_t length,
                                        sa_msg_reject *out);
SA_NODISCARD sa_status sa_decode_input(const uint8_t *payload, size_t length, sa_msg_input *out);
SA_NODISCARD sa_status sa_decode_state(const uint8_t *payload, size_t length, sa_snapshot *out);

/**
 * Turns untrusted bytes into a safe display name.
 *
 * Non-printable bytes (control characters, ESC, bytes >= 0x7F) are replaced
 * with '_' so a malicious name cannot inject terminal escape sequences into
 * other players' screens. Leading/trailing spaces are trimmed.
 *
 * @return SA_ERR_INVALID_ARG if the name is empty after trimming or longer
 *         than SA_MAX_NAME_LEN bytes.
 */
SA_NODISCARD sa_status sa_sanitize_name(const char *input, size_t length, char out[SA_NAME_BUF]);

const char *sa_reject_reason_str(sa_reject_reason reason);

#endif /* SA_COMMON_PROTOCOL_H */
