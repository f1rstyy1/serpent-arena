# Serpent Arena

[![CI](https://github.com/f1rstyy1/serpent-arena/actions/workflows/ci.yml/badge.svg)](https://github.com/f1rstyy1/serpent-arena/actions/workflows/ci.yml)

A real-time **multiplayer snake arena**, written in C11 with POSIX sockets
and threads. Up to 8 players connect to one authoritative server over TCP,
steer their snakes with the keyboard, eat food to grow and try to make
everybody else crash.

There are two clients that speak the same protocol and can play together:

- **`arena-gui`**: a graphical client (raylib) with a menu, a one-click
  "Host game" button and on-screen instructions for joining over the network;
- **`arena-client`**: the original terminal client (no dependencies).

The terminal client looks like this:

```
+------------------------------------------------------------+
|                    <>                                      |
|        aaaaaaaa@@                       <>                 |
|                                                            |
|                             ()bbbbbbbbbbbb                 |
|   <>                                                       |
+------------------------------------------------------------+
 tick 1532     players 2/8
 >    alice           score    12  len  14
      bob             score     9  len  11
```

*(ASCII mode shown; by default every player gets their own colour.)*

## Features

- **Authoritative server** running a fixed-rate simulation (default 10 ticks/s);
  clients only send intentions ("turn left") and render what the server says,
  so cheating by editing the client is impossible.
- **Custom binary protocol** with length-prefixed frames, versioning and
  strict validation of every field ([docs/PROTOCOL.md](docs/PROTOCOL.md)).
- **Multi-threaded server**: accept loop, one tick thread, one thread per
  client, a single mutex ([docs/DESIGN.md](docs/DESIGN.md)).
- **Graphical client** (`arena-gui`): menu with name/address/port, "Host
  game" runs the server inside the window and shows the LAN address to share,
  bots on one key press, friendly error messages ("nobody is hosting at that
  address...") instead of error codes. Networking runs on background threads,
  so the window never freezes, not even while connecting.
- **Terminal client** with raw-mode keyboard input, flicker-free ANSI
  rendering and a built-in **bot** (`--bot`) for demos.
- **Robustness**: input sanitising (no terminal-escape injection through
  player names), timeouts against stalled peers, graceful shutdown on Ctrl-C.
- **Project hygiene**: CMake + presets, 7 CTest suites (unit + end-to-end),
  sanitizer builds (ASan/UBSan/TSan), coverage, GitHub Actions CI, conda env.

## Quick start

Requirements: a C11 compiler (GCC or Clang), CMake >= 3.21, a POSIX system
(Linux or macOS).

```sh
cmake --preset release
cmake --build --preset release
```

### Graphical client (recommended)

The GUI needs [raylib](https://www.raylib.com/) 5.0 or newer. Install it with
your package manager, or let CMake download and build it:

```sh
brew install raylib                       # macOS
# or: cmake --preset release -DSA_FETCH_RAYLIB=ON   (any OS, downloads raylib 5.5)
cmake --preset release && cmake --build --preset release
./build/release/arena-gui
```

If raylib is not available, the GUI is skipped and everything else still
builds. The terminal client below works without it.

### Playing over the network

1. **Host:** one player opens `arena-gui` and clicks **Host game on this
   computer**. The sidebar shows *"Friends join with: 192.168.1.23 : 5555"*.
   Press **B** to add bots.
2. **Friends:** open `arena-gui` on their own computer, type that address
   into *Server address*, keep port `5555`, and click **Join game**.
3. Everyone must be on the same network (Wi-Fi/LAN). If nobody can connect,
   allow `arena-gui` (or `arena-server`) in the host's firewall. On macOS,
   click *Allow* when the system asks about incoming connections.

The menu also shows this computer's address, so the host does not need a
terminal to find it. Shortcuts for demos:

```sh
./build/release/arena-gui --host --bots 3 --name Denis      # host + 3 bots right away
./build/release/arena-gui --connect 192.168.1.23 --name Bob # join right away
```

A dedicated server works too: run `arena-server` on any machine, then
everyone clicks **Join game** with that machine's address. GUI and terminal
clients can share one game.

### Terminal client

Start a server and join it from two terminals:

```sh
./build/release/arena-server                  # terminal 1
./build/release/arena-client --name alice     # terminal 2
./build/release/arena-client --name bob       # terminal 3 (or another machine)
```

Add a few bots to have company:

```sh
./build/release/arena-client --name robo --bot
```

### Using conda

```sh
conda env create -f environment.yml
conda activate serpent-arena
cmake --preset release && cmake --build --preset release
```

### Installing

```sh
cmake --install build/release --prefix ~/.local   # installs arena-server, arena-client
```

## Controls

| Key | Action |
|-----|--------|
| `W` `A` `S` `D`, arrow keys, or `h` `j` `k` `l` | steer |
| `q` | quit |

## Command-line reference

`arena-server [options]`

| Option | Default | Meaning |
|--------|---------|---------|
| `-b, --bind HOST` | all interfaces | address to listen on |
| `-p, --port PORT` | 5555 | TCP port |
| `-t, --tick-ms MS` | 100 | simulation period (20..1000) |
| `-W, --width N` / `-H, --height N` | 30 / 20 | board size (10..64 / 10..32) |
| `-f, --food N` | 6 | food items on the board (0..16) |
| `-s, --seed N` | 0 | RNG seed (same seed = same food/spawn sequence) |
| `-v, --verbose` | off | debug logging |

`arena-client [options]`

| Option | Default | Meaning |
|--------|---------|---------|
| `-c, --connect HOST` | 127.0.0.1 | server address |
| `-p, --port PORT` | 5555 | server port |
| `-n, --name NAME` | `$USER` | 1..15 printable characters |
| `-b, --bot` | off | let the autopilot play |
| `--no-color` | off | plain ASCII output |
| `--headless` | off | don't render (useful with `--bot`) |
| `--frames N` | 0 (never) | quit after N snapshots |

## Game rules

- Every tick each snake moves one cell forward.
- Hitting a wall, any snake's body or your own body kills you; two heads
  colliding kill both snakes.
- Eating food (`<>`) grows you by one segment and scores a point.
- Dead snakes respawn after 1.5 s (15 ticks) at a random free spot; your
  score is kept.

## Development

```sh
cmake --preset debug          # -Werror, all warnings
cmake --build --preset debug
ctest --preset debug          # all tests

ctest --preset debug -L unit          # only unit tests
ctest --preset debug -L integration   # sockets + real server

cmake --preset asan && cmake --build --preset asan && ctest --preset asan   # ASan+UBSan
cmake --preset tsan && cmake --build --preset tsan && ctest --preset tsan   # data races
```

Coverage (needs `gcovr`, included in the conda environment):

```sh
cmake --preset coverage && cmake --build --preset coverage && ctest --preset coverage
gcovr --root . --filter src/ --print-summary build/coverage
```

Packaging the submission zip (committed files only):

```sh
./scripts/package.sh          # -> dist/serpent-arena-1.0.0.zip
```

## Project layout

```
src/
  common/   protocol, framing, sockets, logging, arg parsing, status codes
  game/     pure deterministic game simulation (no I/O, no threads)
  server/   multi-threaded server + arena-server entry point
  client/   terminal, input, renderer, bot, client session + arena-client,
            session.c: non-blocking connection used by the GUI
  gui/      arena-gui (raylib): screens, widgets, board view;
            host.c: in-process server + bots for "Host game" (no raylib)
tests/      CTest suites (unit + end-to-end on loopback)
docs/       DESIGN.md, PROTOCOL.md, REPORT.md
```

See [CONTRIBUTING.md](CONTRIBUTING.md) for the workflow and coding conventions.

## License

MIT, see [LICENSE](LICENSE).
