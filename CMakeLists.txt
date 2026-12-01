cmake_minimum_required(VERSION 3.16)

project(serpent_arena
    VERSION 1.0.0
    DESCRIPTION "Real-time multiplayer snake arena over TCP"
    LANGUAGES C)

# --------------------------------------------------------------------------
# Options
# --------------------------------------------------------------------------
option(SA_BUILD_TESTS          "Build the unit and integration tests"       ON)
option(SA_WARNINGS_AS_ERRORS   "Treat compiler warnings as errors"          OFF)
option(SA_ENABLE_SANITIZERS    "Build with AddressSanitizer + UBSan"        OFF)
option(SA_ENABLE_TSAN          "Build with ThreadSanitizer"                 OFF)
option(SA_ENABLE_COVERAGE      "Instrument for code coverage (gcov/llvm)"   OFF)
option(SA_BUILD_GUI            "Build the graphical client (needs raylib)"  ON)
option(SA_FETCH_RAYLIB         "Download and build raylib if not installed" OFF)

if(SA_ENABLE_SANITIZERS AND SA_ENABLE_TSAN)
    message(FATAL_ERROR "ASan and TSan cannot be combined; enable only one.")
endif()

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Debug CACHE STRING "Build type" FORCE)
endif()

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

find_package(Threads REQUIRED)

# --------------------------------------------------------------------------
# Shared compiler settings, applied through an INTERFACE target so every
# library, executable and test gets exactly the same flags.
# --------------------------------------------------------------------------
add_library(sa_build_settings INTERFACE)

# Request POSIX.1-2008 (sockets, pthreads, termios, clock_gettime...).
target_compile_definitions(sa_build_settings INTERFACE _POSIX_C_SOURCE=200809L)
if(APPLE)
    # Expose BSD extensions such as SO_NOSIGPIPE on macOS.
    target_compile_definitions(sa_build_settings INTERFACE _DARWIN_C_SOURCE)
endif()

if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(sa_build_settings INTERFACE
        -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wstrict-prototypes
        -Wmissing-prototypes -Wformat=2 -Wundef -Wcast-qual -Wpointer-arith
        -Wwrite-strings -Wvla)
    if(SA_WARNINGS_AS_ERRORS)
        target_compile_options(sa_build_settings INTERFACE -Werror)
    endif()

    if(SA_ENABLE_SANITIZERS)
        target_compile_options(sa_build_settings INTERFACE
            -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=all)
        target_link_options(sa_build_settings INTERFACE -fsanitize=address,undefined)
    endif()
    if(SA_ENABLE_TSAN)
        target_compile_options(sa_build_settings INTERFACE -fsanitize=thread -fno-omit-frame-pointer)
        target_link_options(sa_build_settings INTERFACE -fsanitize=thread)
    endif()
    if(SA_ENABLE_COVERAGE)
        target_compile_options(sa_build_settings INTERFACE --coverage -O0 -g)
        target_link_options(sa_build_settings INTERFACE --coverage)
    endif()
endif()

target_link_libraries(sa_build_settings INTERFACE Threads::Threads)

# --------------------------------------------------------------------------
# Libraries: the code is split into small static libraries so tests can link
# exactly the module they exercise.
# --------------------------------------------------------------------------
add_library(sa_common STATIC
    src/common/args.c
    src/common/buffer.c
    src/common/log.c
    src/common/net.c
    src/common/protocol.c
    src/common/status.c)
target_include_directories(sa_common PUBLIC ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(sa_common PUBLIC sa_build_settings)

add_library(sa_game STATIC src/game/game.c)
target_link_libraries(sa_game PUBLIC sa_common)

add_library(sa_server STATIC src/server/server.c)
target_link_libraries(sa_server PUBLIC sa_game sa_common)

add_library(sa_client STATIC
    src/client/bot.c
    src/client/client.c
    src/client/input.c
    src/client/render.c
    src/client/session.c
    src/client/terminal.c)
target_link_libraries(sa_client PUBLIC sa_common)

# --------------------------------------------------------------------------
# Executables
# --------------------------------------------------------------------------
add_executable(arena-server src/server/main.c)
target_link_libraries(arena-server PRIVATE sa_server)

add_executable(arena-client src/client/main.c)
target_link_libraries(arena-client PRIVATE sa_client)

# "Host game" support for the GUI: an in-process server plus bots. It has no
# graphics dependency, so it is always built and unit-tested.
add_library(sa_host STATIC src/gui/host.c)
target_link_libraries(sa_host PUBLIC sa_server sa_client)

include(GNUInstallDirs)
install(TARGETS arena-server arena-client RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})

# --------------------------------------------------------------------------
# Graphical client (optional): raylib from the system / conda / Homebrew, or
# downloaded with -DSA_FETCH_RAYLIB=ON. Without raylib only the GUI is skipped.
# --------------------------------------------------------------------------
if(SA_BUILD_GUI)
    find_package(raylib 5.0 CONFIG QUIET)
    if(NOT raylib_FOUND AND SA_FETCH_RAYLIB)
        include(FetchContent)
        set(BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
        set(BUILD_GAMES OFF CACHE BOOL "" FORCE)
        FetchContent_Declare(raylib
            URL https://github.com/raysan5/raylib/archive/refs/tags/5.5.tar.gz
            URL_HASH SHA256=aea98ecf5bc5c5e0b789a76de0083a21a70457050ea4cc2aec7566935f5e258e)
        FetchContent_MakeAvailable(raylib)
        set(raylib_FOUND TRUE)
    endif()

    if(raylib_FOUND)
        add_executable(arena-gui
            src/gui/main.c
            src/gui/ui.c
            src/gui/board_view.c)
        target_link_libraries(arena-gui PRIVATE sa_host raylib)
        if(APPLE)
            target_link_libraries(arena-gui PRIVATE
                "-framework Cocoa" "-framework IOKit" "-framework OpenGL")
        endif()
        if(NOT WIN32)
            target_link_libraries(arena-gui PRIVATE m)
        endif()
        install(TARGETS arena-gui RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
        message(STATUS "Graphical client arena-gui: enabled")
    else()
        message(STATUS "Graphical client arena-gui: skipped (raylib not found; "
                       "install raylib or configure with -DSA_FETCH_RAYLIB=ON)")
    endif()
endif()

# --------------------------------------------------------------------------
# Tests
# --------------------------------------------------------------------------
if(SA_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
