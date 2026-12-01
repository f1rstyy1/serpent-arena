# Serpent Arena: Group Project Report

**Course:** C programming, socket programming project (idea #4: *Online Multiplayer Game*)
**Repository:** https://github.com/f1rstyy1/serpent-arena
**Team:** *Member A, Member B, Member C, Member D (fill in)*

---

## Topic description

Serpent Arena is a real-time multiplayer version of the classic "snake" game,
with a graphical client (raylib) and a terminal client. One **server** hosts an arena of up to 64x32 cells.
Up to **8 players** connect with the **client** over TCP and steer their snakes
with the keyboard. Snakes grow by eating food; touching a wall, another snake
or yourself kills you, and you respawn shortly afterwards. The scoreboard is
shared live with all players.

The technical theme is the **client-server model with an authoritative
server**. The server owns the only real copy of the game, advances it at a
fixed rate (10 ticks per second by default) and broadcasts a full snapshot to
every client after each tick. Clients send only intentions ("turn left") and
draw whatever the server says. This makes all players see a consistent world
and prevents cheating by modifying the client.

Scope and functionality:

- custom length-prefixed binary protocol over TCP with version checking and
  strict validation (`docs/PROTOCOL.md`);
- multi-threaded server: accept loop, simulation/broadcast thread, one
  thread per client;
- graphical client `arena-gui`: menu, "Host game" button that runs the
  server inside the window and shows the LAN address to share, bots on a key
  press, and plain-language connection errors;
- terminal client: raw-mode keyboard input (WASD / arrows / hjkl),
  flicker-free coloured ANSI rendering, live scoreboard;
- built-in autopilot (`--bot`), so the game can be demonstrated alone;
- graceful shutdown (Ctrl-C), timeouts for misbehaving peers, input sanitising.

## Design choices

**Code structure.** The code is split by responsibility into four modules,
each built as its own static library (`docs/DESIGN.md` §1):
`game/` (pure simulation, no I/O), `common/` (protocol, serialisation, sockets,
logging), `server/` and `client/`. Dependencies only point "downwards", so the
two most bug-prone parts, the game rules and the protocol parser, are pure
functions that we could unit-test without sockets or threads.

**Higher-level C constructs used.** POSIX threads and a mutex; C11 atomics
(`atomic_bool` for the stop flag, `atomic_int` to pass the bot's decision
between threads); BSD sockets with `getaddrinfo` (IPv4 and IPv6), `poll`,
`SO_RCVTIMEO`/`SO_SNDTIMEO`, `TCP_NODELAY`; signals via `sigaction`; termios
for raw terminal mode; enums for every closed set of values (message types,
directions, status codes); opaque structs for encapsulation; the preprocessor
for portability (`MSG_NOSIGNAL` vs `SO_NOSIGPIPE`), compiler attributes
(`SA_NODISCARD`, printf-format checking) and logging macros that capture
`__FILE__`/`__LINE__`.

**Iterations ("design it twice").**

1. *Server concurrency.* We compared a single-threaded `poll()` event loop
   with thread-per-client. The event loop avoids locks, but it needs a
   resumable parser for partial reads/writes on every connection. For 8
   players we chose threads plus **one** mutex: each connection's code
   stays linear and the locking rules are trivial. We documented the known
   cost: snapshots are sent while the lock is held, so we bound every send
   and drop clients that cannot keep up.
2. *Simulation.* The obvious design moves snakes one by one and checks
   collisions immediately, but then head-on collisions depend on player
   order (player 0 would always win). We designed the tick in phases
   instead: decide every move, move everyone at once, then resolve
   collisions. The game is fair and the edge cases are testable.
3. *Protocol.* We first considered a text protocol (`MOVE LEFT\n`) because
   it is easy to debug. We chose a binary length-prefixed format because
   parsing untrusted text in C is error-prone and the length prefix lets
   us reject oversized messages before reading them.
4. *Rendering.* We considered ncurses but chose raw ANSI escape codes and
   termios: no external dependency, and the renderer returns a string, so
   it can be unit-tested.

**Failed or dropped ideas.** Delta-compressed snapshots (extra state that
can desynchronise, bandwidth we don't need); UDP with our own
retransmissions; client-side prediction; a third-party test framework.

**Error handling.** One `sa_status` enum for the whole program, with
`warn_unused_result` so ignored errors break the `-Werror` build.
Pointless operations are *defined out of existence* (removing an absent
player and reversing into yourself are no-ops). The serialisation buffers
use a *sticky* error flag, checked once. Every network message is validated
at the boundary (lengths, ranges, duplicate ids, trailing bytes), and player
names are sanitised so nobody can inject terminal escape codes into other
players' screens. Command-line numbers are parsed strictly, not with `atoi`.

**Quality assurance.** 7 CTest suites: unit tests for every module, plus
end-to-end tests that start a real server on a loopback port and connect
both hand-written protocol clients and the real client library. We checked
that the tests catch bugs by deliberately inserting three bugs (mutation
testing): each one turned a suite red. CI on GitHub Actions builds on
Linux and macOS in debug, release, AddressSanitizer/UBSan and
ThreadSanitizer configurations, builds inside the conda environment and
produces a coverage report. We also ran an automated code review and a
security review. The security review reproduced a real denial-of-service
attack: eight clients trickling their handshake one byte at a time locked
every real player out. We fixed it with total deadlines instead of
per-`recv` timeouts. While writing the regression test for the
non-blocking broadcast we found that `MSG_DONTWAIT` is not reliable on
macOS. Each fix has a test that fails without it (`docs/DESIGN.md` §7).

**Second iteration: the graphical client.** The first client was
terminal-only, and its thread blocked for the whole game. That design could
not drive a window, which must redraw every frame even while `connect()`
waits for an unreachable host. We redesigned the client around a polled,
reference-counted *session* object that does all blocking I/O on a
background thread. "Cancel" is therefore instant. The handshake code is now
shared by both clients. "Host game" reuses the server library in-process.
We chose raylib over SDL (needs an extra text library), GTK/Qt (too heavy)
and a browser front end (needs a WebSocket bridge). The GUI is optional in
CMake, so the core never depends on graphics.

**Division of responsibilities and cooperation.** *(fill in: how you split
the modules, how you used branches/pull requests, what worked and what you
would do differently.)*

**What we learned.** *(fill in, for example: the value of separating pure
logic from I/O, why fd lifetime matters with threads, writing a protocol
spec before the code.)*

## Contributions

*(Be honest, as the template asks. Example format:)*

- Member A (xx%): ...
- Member B (xx%): ...
- Member C (xx%): ...
- Member D (xx%): ...

## AI statement

We used an LLM-based coding assistant (Anthropic Claude, through Claude Code
with the ECC plugin) during development. It generated a large part of the
initial implementation, tests, build configuration and documentation from our
requirements, and it ran automated code and security reviews whose findings
we then fixed. *(Describe your own experience here: what you reviewed and
changed yourselves, where the AI was wrong or needed correction, and what
you learned from checking its output.)*
