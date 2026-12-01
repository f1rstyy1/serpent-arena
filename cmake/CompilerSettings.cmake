# Compiler flags shared by every target, exposed as the INTERFACE library
# `sa_build_settings`: warnings, optional -Werror, sanitizers and coverage.
# Included from the top-level CMakeLists.txt after the options are declared.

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
        # Atomic counter updates: our code is multi-threaded, and racing
        # non-atomic gcov counters produce corrupt (negative) hit counts.
        target_compile_options(sa_build_settings INTERFACE
            --coverage -O0 -g -fprofile-update=atomic)
        target_link_options(sa_build_settings INTERFACE --coverage)
    endif()
endif()

target_link_libraries(sa_build_settings INTERFACE Threads::Threads)
