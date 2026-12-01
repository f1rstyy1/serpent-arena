<div align="center">

# 🐍 Serpent Arena

**Real-time multiplayer snake over TCP, written in C.**

[![CI](https://github.com/f1rstyy1/serpent-arena/actions/workflows/ci.yml/badge.svg)](https://github.com/f1rstyy1/serpent-arena/actions/workflows/ci.yml)
![C11](https://img.shields.io/badge/language-C11-blue)
![Platforms](https://img.shields.io/badge/platform-Linux%20%7C%20macOS-lightgrey)
[![License: MIT](https://img.shields.io/badge/license-MIT-green)](LICENSE)

<img src="docs/images/gameplay.png" alt="Serpent Arena gameplay: five snakes on the board, scoreboard and network panel on the right" width="820">

</div>

Up to **8 players** connect to one authoritative server, steer their snakes,
eat food to grow and try to make everybody else crash. One player can host
the game straight from the app. Friends on the same Wi-Fi join with the
address shown on the host's screen.

The project is built for the *Socket programming* course (idea #4, "Online
Multiplayer Game"). It uses POSIX sockets, threads, a custom binary protocol,
CMake, tests and CI.

## Contents

- [Features](#features)
- [Quick start](#quick-start)
- [Playing over the network](#playing-over-the-network)
- [Controls and rules](#controls-and-rules)
- [Terminal client and dedicated server](#terminal-client-and-dedicated-server)
- [Command-line reference](#command-line-reference)
- [Development](#development)
- [Project layout](#project-layout)
- [Documentation](#documentation)

## Features

| | |
|---|---|
| 🖥️ **Graphical client** | Menu, one-click **Host game**, bots on a key press, and readable errors such as *"Nobody is hosting a game at that address"*. Networking runs on background threads, so the window never freezes. |
| 🌐 **Authoritative server** | Fixed-rate simulation (10 ticks/s). Clients send only intentions ("turn left"), so editing a client cannot be used to cheat. |
| 📦 **Custom binary protocol** | Length-prefixed frames, version check, every field validated ([PROTOCOL.md](docs/PROTOCOL.md)). |
| 🧵 **Multi-threaded** | Accept loop, tick thread and one thread per client on the server. Background session thread in the GUI. |
| 🛡️ **Robust** | Total deadlines against slow peers, sanitized player names, clean shutdown. |
| ⌨️ **Terminal client** | Dependency-free ANSI client with a built-in autopilot (`--bot`). |
| ✅ **Project hygiene** | CMake presets, 8 test suites (unit + end-to-end), ASan/UBSan/TSan, coverage, GitHub Actions, conda. |

## Quick start

**Requirements:** a C11 compiler (Clang or GCC), CMake ≥ 3.21, Linux or
macOS. For the graphical client you also need [raylib](https://www.raylib.com/) ≥ 5.0.

```sh
# 1. Get raylib (pick one)
brew install raylib                    # macOS
# or let CMake download it: add -DSA_FETCH_RAYLIB=ON to the next command

# 2. Build
cmake --preset release
cmake --build --preset release

# 3. Play
./build/release/arena-gui
```

Without raylib, CMake skips the GUI and still builds the server and the
terminal client.

<details>
<summary>Using conda</summary>

```sh
conda env create -f environment.yml
conda activate serpent-arena
cmake --preset release && cmake --build --preset release
```
</details>

<details>
<summary>Installing system-wide</summary>

```sh
cmake --install build/release --prefix ~/.local   # arena-server, arena-client, arena-gui
```
</details>

## Playing over the network

<img src="docs/images/menu.png" alt="Main menu: name, server address and port fields, Join and Host buttons, and network instructions" width="720">

1. **Host.** One player clicks **Host game on this computer**. The game
   server starts inside their window, and the sidebar shows
   **Friends join with: `192.168.1.23 : 5555`**. Press **B** to add bots.
2. **Friends.** Everyone else opens `arena-gui`, types that address into
   *Server address*, keeps port `5555` and clicks **Join game**.
3. **Same network.** All computers must be on the same Wi-Fi or LAN. On
   macOS, click **Allow** when the host is asked about incoming
   connections. If nobody can connect, check the host's firewall.

Shortcuts, handy for a live demo:

```sh
./build/release/arena-gui --host --bots 3            # host with 3 bots, skip the menu
./build/release/arena-gui --connect 192.168.1.23     # join a host directly
```

## Controls and rules

| Key | Action |
|-----|--------|
| `←` `↑` `→` `↓` / `W` `A` `S` `D` / `h` `j` `k` `l` | steer |
| `B` | add a bot (host only, GUI) |
| `Esc` (GUI) / `q` (terminal) | leave the game |

- Every tick, each snake moves one cell forward.
- Hitting a wall, another snake or yourself kills you. Two heads colliding
  kill both snakes.
- Eating food grows your snake by one segment and scores a point.
- Dead snakes respawn after 1.5 s at a random free spot, and you keep your score.

## Terminal client and dedicated server

The server also runs standalone, for example on a machine that nobody plays
on. GUI and terminal clients can play in the same game.

```sh
./build/release/arena-server                              # on the server machine
./build/release/arena-gui --connect <server-ip>           # graphical player
./build/release/arena-client --connect <server-ip>        # terminal player
./build/release/arena-client --name robo --bot            # a bot for company
```

```
+------------------------------------------------------------+
|                    <>                                      |
|        aaaaaaaa@@                       <>                 |
|                             ()bbbbbbbbbbbb                 |
+------------------------------------------------------------+
 tick 1532     players 2/8
 >    alice           score    12  len  14
      bob             score     9  len  11
```

## Command-line reference

<details>
<summary><code>arena-gui</code>: graphical client</summary>

| Option | Default | Meaning |
|--------|---------|---------|
| `-n, --name NAME` | `$USER` | player name (1..15 characters) |
| `-p, --port PORT` | 5555 | port to host on / connect to |
| `-c, --connect HOST` | | join HOST immediately |
| `--host` | | host a game immediately |
| `--bots N` | 0 | with `--host`: add N bots (0..7) |
</details>

<details>
<summary><code>arena-server</code>: dedicated server</summary>

| Option | Default | Meaning |
|--------|---------|---------|
| `-b, --bind HOST` | all interfaces | address to listen on |
| `-p, --port PORT` | 5555 | TCP port |
| `-t, --tick-ms MS` | 100 | simulation period (20..1000) |
| `-W, --width N` / `-H, --height N` | 30 / 20 | board size (10..64 / 10..32) |
| `-f, --food N` | 6 | food items on the board (0..16) |
| `-s, --seed N` | 0 | RNG seed (same seed, same game) |
| `-v, --verbose` | off | debug logging |
</details>

<details>
<summary><code>arena-client</code>: terminal client</summary>

| Option | Default | Meaning |
|--------|---------|---------|
| `-c, --connect HOST` | 127.0.0.1 | server address |
| `-p, --port PORT` | 5555 | server port |
| `-n, --name NAME` | `$USER` | 1..15 printable characters |
| `-b, --bot` | off | let the autopilot play |
| `--no-color` | off | plain ASCII output |
| `--headless` | off | don't render (useful with `--bot`) |
| `--frames N` | 0 (never) | quit after N snapshots |
</details>

## Development

```sh
cmake --preset debug && cmake --build --preset debug   # warnings are errors
ctest --preset debug                                   # all 8 suites
ctest --preset debug -L unit                           # fast, pure logic
ctest --preset debug -L integration                    # real sockets on loopback
```

| Preset | Purpose |
|--------|---------|
| `debug` | `-Wall -Wextra -Werror …` |
| `release` | optimized build |
| `asan` | AddressSanitizer + UBSan |
| `tsan` | ThreadSanitizer |
| `coverage` | gcov instrumentation, report with `gcovr --root . --filter src/ build/coverage` |

`./scripts/package.sh` builds the submission zip from committed files only.
See [CONTRIBUTING.md](CONTRIBUTING.md) for the workflow and coding style.

## Project layout

```
serpent-arena/
├── src/
│   ├── common/        protocol, framing, sockets, logging, status codes
│   ├── game/          pure, deterministic game rules (no I/O, no threads)
│   ├── server/        multi-threaded server            → arena-server
│   ├── client/        terminal client, bot, session    → arena-client
│   └── gui/           raylib front end, in-app hosting  → arena-gui
├── tests/
│   ├── unit/          protocol, game, args, buffers, client logic
│   ├── integration/   real servers and clients on loopback
│   └── framework/     tiny CHECK / RUN_TEST harness
├── cmake/             compiler settings, raylib lookup
├── docs/              design, protocol, report, screenshots
├── scripts/           packaging
└── .github/workflows  CI: Linux + macOS, sanitizers, coverage, GUI, conda
```

Dependencies point downwards only: `gui → client/server → game → common`.
Every directory is built as a small static library, so each test links
exactly the module it checks.

## Documentation

- [docs/DESIGN.md](docs/DESIGN.md): architecture, threading model and the alternatives we rejected
- [docs/PROTOCOL.md](docs/PROTOCOL.md): the byte-level wire format
- [docs/REPORT.md](docs/REPORT.md): the course report

## License

MIT. See [LICENSE](LICENSE).
