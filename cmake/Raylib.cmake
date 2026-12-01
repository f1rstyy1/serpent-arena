# Locates raylib for the graphical client and sets raylib_FOUND.
#
#   1. an installed raylib >= 5.0 (Homebrew, apt, conda, vcpkg ... ), or
#   2. with -DSA_FETCH_RAYLIB=ON, the pinned 5.5 release is downloaded and
#      built (checksum-verified, so the build stays reproducible).
#
# Without either, the caller skips the GUI; the rest of the project never
# depends on graphics.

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
