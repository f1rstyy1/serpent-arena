# Each test file is a standalone executable registered with CTest.
#
#   unit/         pure logic, no sockets or threads (fast, deterministic)
#   integration/  real sockets and servers on loopback
#   framework/    the tiny CHECK/RUN_TEST harness shared by all tests
#
# Usage: ctest --preset debug            (all)
#        ctest --preset debug -L unit    (one label)

function(sa_add_test kind name)
    cmake_parse_arguments(ARG "" "TIMEOUT" "LIBS" ${ARGN})
    add_executable(${name} ${kind}/${name}.c)
    target_include_directories(${name} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/framework)
    target_link_libraries(${name} PRIVATE ${ARG_LIBS})
    add_test(NAME ${name} COMMAND ${name})
    if(NOT ARG_TIMEOUT)
        set(ARG_TIMEOUT 30)
    endif()
    set_tests_properties(${name} PROPERTIES TIMEOUT ${ARG_TIMEOUT} LABELS ${kind})
endfunction()

# Unit tests
sa_add_test(unit test_buffer       LIBS sa_common)
sa_add_test(unit test_args         LIBS sa_common)
sa_add_test(unit test_protocol     LIBS sa_common)
sa_add_test(unit test_game         LIBS sa_game)
sa_add_test(unit test_client_logic LIBS sa_client)

# Integration tests
sa_add_test(integration test_net     LIBS sa_common)
sa_add_test(integration test_server  LIBS sa_server sa_client TIMEOUT 60)
sa_add_test(integration test_gui_net LIBS sa_host TIMEOUT 60)
