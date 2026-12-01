# Each test file is a standalone executable registered with CTest.
# Usage: ctest --test-dir build --output-on-failure

function(sa_add_test name)
    cmake_parse_arguments(ARG "" "TIMEOUT" "LIBS" ${ARGN})
    add_executable(${name} ${name}.c)
    target_link_libraries(${name} PRIVATE ${ARG_LIBS})
    add_test(NAME ${name} COMMAND ${name})
    if(ARG_TIMEOUT)
        set_tests_properties(${name} PROPERTIES TIMEOUT ${ARG_TIMEOUT})
    else()
        set_tests_properties(${name} PROPERTIES TIMEOUT 30)
    endif()
endfunction()

sa_add_test(test_buffer   LIBS sa_common)
sa_add_test(test_args     LIBS sa_common)
sa_add_test(test_protocol LIBS sa_common)
sa_add_test(test_net      LIBS sa_common)
sa_add_test(test_game     LIBS sa_game)
sa_add_test(test_client_logic LIBS sa_client)
sa_add_test(test_server   LIBS sa_server sa_client TIMEOUT 60)
sa_add_test(test_gui_net  LIBS sa_host TIMEOUT 60)

set_tests_properties(test_buffer test_args test_protocol test_game test_client_logic
    PROPERTIES LABELS unit)
set_tests_properties(test_net test_server test_gui_net PROPERTIES LABELS integration)
