# Serpent Arena wire protocol (version 1)

All communication is over a single TCP connection per player. TCP is a byte
stream, so messages are wrapped in **frames**:

```
offset  size  field
0       u8    version   (= 1)
1       u8    type      (see below)
2       u16   length    payload length in bytes, big-endian, <= 4096
4       ...   payload   `length` bytes
```

All integers are **big-endian**. Coordinates are `u8` pairs `(x, y)` with
`(0, 0)` in the top-left corner. Strings are length-prefixed: `u8 len` followed
by `len` bytes of printable ASCII (no terminator), `len <= 15`.

## Message types

| Type | Name | Direction | Payload |
|------|------|-----------|---------|
| 1 | `HELLO`   | C -> S | `name: string` |
| 2 | `WELCOME` | S -> C | `player_id: u8, width: u8, height: u8, tick_ms: u16` |
| 3 | `REJECT`  | S -> C | `reason: u8` (1 full, 2 bad name, 3 version, 4 protocol) |
| 4 | `INPUT`   | C -> S | `direction: u8` (0 up, 1 right, 2 down, 3 left) |
| 5 | `STATE`   | S -> C | snapshot, see below |
| 6 | `BYE`     | C -> S | *(empty)* |

### `STATE` payload

```
u32  tick
u8   width, u8 height
u8   food_count                 (<= 16)
     food_count x (u8 x, u8 y)
u8   player_count               (<= 8)
     player_count x {
       u8   id                  (< 8, unique)
       u8   flags               (bit 0 = alive; other bits must be 0)
       u16  score
       str  name
       u16  length              (<= 128)
            length x (u8 x, u8 y)   body, head first
     }
```

The largest possible snapshot payload (8 players x 128 segments, 16 food,
15-character names) is 2 264 bytes, well under the 4 096-byte limit.

## Session

```
client                         server
  | ---- HELLO(name) ----------> |
  | <--- WELCOME(id, w, h, ms) - |   or REJECT(reason) + close
  | <--- STATE ----------------- |   every tick
  | ---- INPUT(dir) -----------> |   whenever the player steers
  | <--- STATE ----------------- |
  | ---- BYE ------------------> |   (optional) then close
```

## Validation rules (both sides)

A receiver **rejects** a frame/payload (and closes the connection) when:

- the version is not 1 (the server answers `REJECT(version)` first);
- the type is unknown, or not expected in the current state;
- `length` exceeds 4 096: rejected *before* the payload is read, so a
  malicious peer cannot make us buffer arbitrary amounts of data;
- the payload is shorter **or longer** than its fields (no trailing bytes);
- any enum, count, id or coordinate is out of range, ids are duplicated, or
  reserved flag bits are set.

Names are sanitised rather than rejected: bytes outside `0x20..0x7E` become
`_`, and leading/trailing spaces are trimmed. An empty name is rejected
(`REJECT(bad name)`). This prevents one player from injecting terminal escape
sequences into everybody else's screen.

## Design notes

- **Why a binary protocol?** Fixed-width fields make validation simple
  and mechanical, and a snapshot is many times smaller than equivalent JSON.
  The cost is that you cannot debug it with `telnet`.
- **Why full snapshots instead of deltas?** At 10 Hz and ~2 KB worst case a
  full snapshot costs at most ~23 KB/s per player, and it makes the protocol
  stateless: a client never needs to resynchronise.
- **Why TCP and not UDP?** Ordering and reliability come for free, and with
  `TCP_NODELAY` the latency on a LAN is negligible for a 10 Hz game.
