# Design

This document explains *why* Serpent Arena is built the way it is, including
the alternatives we weighed and rejected ("design it twice").

## 1. Module structure

```
            +-------------------+          +--------------------+
            |   arena-server    |          |    arena-client    |
            |  server/main.c    |          |  client/main.c     |
            +---------+---------+          +---------+----------+
                      |                              |
            +---------v---------+          +---------v----------+
            |  server/server.c  |          |  client/client.c   |
            |  threads, slots   |          |  receiver thread   |
            +----+---------+----+          +--+------+-------+--+
                 |         |                  |      |       |
        +--------v--+   +--v------------------v--+ +-v----+ +v------+
        | game/     |   |   common/               | |render| |input  |
        | game.c    |   |   protocol, buffer,     | |bot   | |terminal|
        | (pure)    |   |   net, log, args        | +------+ +-------+
        +-----------+   +-------------------------+
```

The rule we followed: **dependencies point downwards only.**

- `game/` knows nothing about sockets or threads. It is a struct plus
  functions that transform it, so the rules can be unit-tested
  deterministically (seeded RNG, no clocks).
- `common/protocol.c` knows nothing about sockets either: encoders write
  into caller-provided buffers and decoders read from them. All the hard
  validation logic is therefore testable without any I/O.
- `common/net.c` is the only file that calls `send`/`recv`.
- The renderer *returns a string* instead of printing, so it is testable
  too, and each frame is emitted with a single `write()` (no flicker).

Each directory is built as a small static library (`sa_common`, `sa_game`,
`sa_server`, `sa_client`), so every test links exactly what it exercises
and an accidental upward dependency fails to link.

## 2. Concurrency

### Server

| Thread | Owns | Does |
|--------|------|------|
| main (accept loop) | listening socket | `poll` + `accept`, reaps finished client threads |
| tick thread | snapshot/frame scratch buffers | every tick: lock, `sa_game_tick`, encode, broadcast, unlock |
| one per client | its socket's read side | handshake, then turns `INPUT` frames into `sa_game_set_direction` |

One mutex protects both the game state and the client table.

**Alternative 1: a single-threaded `poll()` event loop.** This is the
classic high-performance design, and it needs no locks. We rejected it
because with blocking-free I/O every partial read and write needs its own
per-connection buffer state machine. For at most 8 players that complexity
buys nothing, and the course explicitly wanted threads. Thread-per-client
keeps each connection's logic as straight-line code (`recv frame -> decode
-> apply`).

**Alternative 2: fine-grained locks** (one for the game, one per client).
We rejected it because the critical sections are microseconds long and two
locks introduce lock-ordering rules (and the possibility of deadlock). With
one lock the invariants are trivial to reason about.

**Broadcasting under the lock, without ever blocking.** The tick thread
sends snapshots while holding the mutex, so writes to a socket are never
interleaved. The WELCOME frame is also sent under the lock, so it can never
be split by a snapshot. Our first version used ordinary blocking sends with
`SO_SNDTIMEO = 1 s`. The code review pointed out that one client that stops
reading (Ctrl-Z, a dead Wi-Fi link) would freeze the *whole* game for a
second per stalled client. In the final version client sockets are
**non-blocking**. The broadcast uses `sa_net_try_send_all`, and a client
whose kernel buffer is full (hundreds of KiB, i.e. many seconds of
snapshots it has not read) is dropped immediately. A full snapshot is sent
every tick, so dropping a frame would gain nothing: a client that cannot
keep up is effectively gone. While writing the regression test we also
found that on our macOS machine `send(..., MSG_DONTWAIT)` still blocks on a
*blocking* socket, so we set `O_NONBLOCK` explicitly instead of relying on
the flag. If the tick thread falls behind (e.g. after a laptop suspend), the
schedule restarts from "now" instead of running a burst of catch-up ticks.

**Deadlines, not per-call timeouts.** `SO_RCVTIMEO` limits each `recv()`
call, so a peer that sends one byte every 0.9 s never triggers it. The
security review reproduced exactly this: eight connections trickling bytes
locked every real player out. All reads now go through
`sa_net_recv_all(fd, buf, len, timeout_ms)`, which polls with the time
*remaining* until one absolute deadline. The handshake has a total deadline
(3 s by default), and a HELLO larger than its maximum possible size
(16 bytes) is rejected before it is read. In addition there are
`SA_PENDING_SLOTS` connection slots on top of the 8 player slots, so
half-open sockets cannot lock out players who complete the handshake.

**Descriptor lifetime.** A classic threading bug is closing an fd while
another thread still uses it; the number can be reused by a new `accept()`.
We avoid it by construction: a client thread never closes its own socket.
It only marks its slot `FINISHED`. The accept loop then `pthread_join`s the
thread and only *after* the join closes the fd. Shutdown stops the tick
thread first, then shuts down and joins every client.

**Signals.** The SIGINT handler only performs one atomic store
(`sa_server_stop`), which is async-signal-safe. Every blocking call in the
server is a `poll()` with a 200 ms timeout or a socket call with a deadline,
so all threads notice the flag quickly. The listening socket is
non-blocking: a client that resets between `poll()` and `accept()` cannot
block the accept loop. Running out of file descriptors (`EMFILE`) causes a
short back-off instead of a 100% CPU spin. In the client, `EINTR` is
reported as `SA_ERR_INTERRUPTED` instead of being retried, so Ctrl-C works
even while connecting to a server that never answers. `connect()` itself is
non-blocking with a 5 s timeout, because retrying `connect()` after `EINTR`
is incorrect for TCP. `SIGPIPE` is ignored and also
suppressed per socket/call (`SO_NOSIGPIPE` / `MSG_NOSIGNAL`), so a vanished
peer produces `EPIPE` instead of killing the server.

### Client

Two threads that share **no mutable data except two atomics**:
- the receiver thread owns the read side of the socket, the latest snapshot
  and the render buffer;
- the main thread owns the keyboard and the write side of the socket.
The bot's chosen direction travels from receiver to main thread through an
`atomic_int`. No mutex is needed at all.

### Graphical client (second design of the client)

The terminal client's design could not be reused as-is: its thread blocks
inside `sa_client_run()` for the whole game, but a window must redraw every
16 ms, even while `connect()` waits up to 5 s for an unreachable host. We
redesigned the client around a **session object** (`client/session.c`):

- one background thread does *all* blocking work: connect, handshake,
  receiving snapshots;
- the UI thread only polls: `sa_session_poll()` (state + reason),
  `sa_session_latest()` (copy of the newest snapshot under a mutex),
  `sa_session_steer()` (a 5-byte send);
- the session is **reference counted** (UI + thread) and the thread is
  detached, so `sa_session_close()` returns at once. "Cancel" during a slow
  connect is instant; the thread frees the session when it finishes.
  `test_close_while_connecting_returns_immediately` checks this.

The handshake is now shared by both clients (`sa_client_handshake()`), so the
protocol logic exists only once.

"Host game" (`gui/host.c`) reuses the server *library* in-process on a
background thread, plus bot clients (`sa_client_run` with `bot = true`) on
their own threads. A player can host without a terminal, and `host.c`, which
has no raylib dependency, is unit-tested (`tests/integration/test_gui_net.c`). It also
lists this machine's LAN IPv4 addresses (`getifaddrs`, private ranges first,
loopback and link-local skipped), so the host sees exactly what to tell
friends.

Why raylib: it is a single C library with no transitive dependencies, it is
available from Homebrew and Linux package managers, and CMake can fetch it.
SDL needs an extra library for text (SDL_ttf); GTK/Qt are far heavier. A web
front end would have required a WebSocket/HTTP bridge in front of our
binary protocol. The GUI is optional in CMake, so the core project never
depends on graphics.

## 3. Simulation rules as a two-phase update

The naive approach moves snakes one after another and checks collisions
immediately. That makes the outcome depend on array order: player 0 would
"win" a head-on collision against player 1. `sa_game_tick` therefore works
in phases: (1) decide every new head, where walls kill; (2) move *all*
snakes; (3) check collisions against the post-move board; (4) let survivors
eat. Because everyone moves simultaneously, head-on crashes kill both
snakes, and chasing your own (moving) tail is legal. The tests cover both
cases explicitly.

## 4. Error handling strategy

1. **One error vocabulary.** Every fallible function returns `sa_status`.
   `SA_NODISCARD` (`warn_unused_result`) makes the compiler complain when a
   status is ignored, and the build uses `-Werror`.
2. **Define errors out of existence** where an error would only burden the
   caller:
   - removing an unknown player, steering an absent snake, reversing into
     your own neck or sending an invalid direction to the game are
     *no-ops*, not errors;
   - a zero RNG seed (xorshift's fixed point) is silently replaced;
   - the serialisation buffers have a *sticky* overflow flag: encoders are
     straight-line code and check the flag once at the end, instead of
     checking 30 individual writes.
3. **Validate at the boundary, trust inside.** Everything from the network
   passes a decoder that checks lengths, ranges, uniqueness and trailing
   bytes. After that the rest of the program can rely on its invariants
   (for example, `render.c` indexes arrays by coordinates without
   re-checking them).
4. **Sanitise, don't just reject.** Player names have control characters
   replaced with `_`. Otherwise a name containing `ESC[2J` would clear every
   other player's terminal.
5. **Strict CLI parsing.** `atoi("abc") == 0` and `atoi("99999")` overflow
   silently, so we use `sa_parse_ulong`, which requires a full in-range
   decimal number and reports the exact problem.
6. **Never crash on peers.** Malformed input disconnects that peer only.
   The server itself stops only on `SIGINT`/`SIGTERM` or a failure of the
   listening socket.

## 5. Interfaces

- Fixed compile-time limits (`SA_MAX_PLAYERS`, `SA_MAX_SNAKE_LEN`, ...)
  mean **no allocation is ever sized by network input**. The only heap
  allocations are the server and client session objects.
- Opaque `sa_server` (forward-declared struct): callers cannot touch the
  mutex-protected internals.
- Out-parameters are written **only on success**, so callers never see
  half-initialised data. The snapshot decoder wipes its output on failure.
- Every function takes `const` pointers when it does not mutate.

## 6. Alternatives we considered and rejected

| Idea | Why we dropped it |
|------|-------------------|
| Text protocol (`MOVE LEFT\n`) | easy to debug, but parsing untrusted text in C is error-prone, and snapshots get large |
| Delta-compressed snapshots | saves bandwidth we don't need; adds client/server state that can desynchronise |
| Web front end (browser) | needs a WebSocket gateway in front of the binary TCP protocol, plus JS; the project is about C sockets |
| Blocking client loop in the GUI | the window would freeze during connect; replaced by the polled session object |
| ncurses for rendering | an external dependency for a few escape codes; raw ANSI plus termios was enough |
| UDP + own reliability | fits fast-paced shooters; for a 10 Hz grid game TCP+`TCP_NODELAY` is simpler and sufficient |
| Client-side prediction | unnecessary at LAN latency with 100 ms ticks |
| A test framework (Unity/CMocka) | would add a dependency; a 60-line header with `CHECK` macros is enough |

## 7. Review findings and how we handled them

We ran an automated code review and a security review (ECC plugin agents)
on the finished code. No memory-safety bugs were found. Every fix below has
a regression test, and we checked that each test fails when its fix is
reverted:

| Finding | Severity | Fix | Test |
|---------|----------|-----|------|
| Trickling clients hold all slots (reproduced) | high | total deadlines, small HELLO cap, pending slots | `test_trickling_handshake_is_cut_off`, `test_recv_deadline_is_total_not_per_call`, `test_oversized_hello_is_rejected_unread`, `test_idle_connections_do_not_lock_out_players` |
| Slow reader freezes the tick under the lock | medium | non-blocking sockets + drop | `test_try_send_never_blocks_on_full_buffer` |
| Ctrl-C ignored while connecting (reproduced) | medium | non-blocking `connect`, `EINTR` aborts | manual check against a silent server |
| Blocking `accept`, `EMFILE` spin | medium | non-blocking listener, back-off | n/a |
| Generic "I/O error" for every connect failure | low | `SA_ERR_RESOLVE` / `SA_ERR_REFUSED` | `test_unknown_host_is_a_resolve_error`, `test_connect_to_closed_port_fails` |
| Head could pass through a snake dying on a wall | low | all live snakes are obstacles | `test_body_of_snake_dying_on_wall_is_still_an_obstacle` |
| Bot direction stale after respawn; stdin EOF spin | low | periodic re-send; EOF quits | n/a |

Accepted trade-offs (documented, not fixed): no per-IP connection limit, no
rate limit on INPUT frames (each one only takes the lock for a moment),
duplicate player names allowed (there is no authentication), and no idle
kick for joined players who never move.

## 8. Future work

- per-client send queues (keep slow-but-alive clients instead of dropping them);
- per-IP limits and an idle timeout for joined players;
- spectator mode and a lobby with rounds/time limits;
- TLS (or at least authentication) for play over the internet;
- LAN discovery (UDP broadcast) so the GUI can list games without typing an address.
