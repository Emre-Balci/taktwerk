# Test sources mirror the header groups in include/takt/<group>/. takt_base_tests tests the
# groups of takt-base and links only that library; takt_tests tests the groups of takt.
add_executable(takt_base_tests
    test_main.cpp
    concurrency/test_broadcast_queue.cpp
    concurrency/test_queues.cpp
    concurrency/test_seqlock.cpp
    concurrency/test_triple_buffer.cpp
    containers/test_containers.cpp
    containers/test_intrusive_list.cpp
    containers/test_span.cpp
    containers/test_static_string.cpp
    control/test_control.cpp
    core/test_assert.cpp
    core/test_status.cpp
    core/test_version.cpp
    diagnostics/test_latency_histogram.cpp
    diagnostics/test_logger.cpp
    diagnostics/test_watchdog.cpp
    file/test_file.cpp
    file/test_line_reader.cpp
    file/test_mapped_file.cpp
    file/test_serial_port.cpp
    file/test_whole_file.cpp
    json/test_json_reader.cpp
    json/test_json_writer.cpp
    numeric/test_decimal.cpp
    numeric/test_float.cpp
    numeric/test_integer.cpp
    numeric/test_number_text.cpp
    protocol/test_backoff.cpp
    protocol/test_byte_order.cpp
    protocol/test_delimited_framer.cpp
    protocol/test_rate_limiter.cpp
    protocol/test_sequence_tracker.cpp
    protocol/test_text.cpp
    system/test_memory.cpp
    system/test_thread.cpp
    time/test_clock.cpp
    time/test_deadline.cpp
    time/test_timer_wheel.cpp)

# test_framework.hpp lives here; tests in group subdirectories include it by name. The internal
# headers of takt-base (src/detail) are reachable too, for tests of platform helpers.
target_include_directories(takt_base_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(takt_base_tests PRIVATE takt::base ${TAKT_TEST_OPTIONS})

set(TAKT_BASE_TEST_GROUPS concurrency containers control core diagnostics file json numeric protocol system time)
foreach(group IN LISTS TAKT_BASE_TEST_GROUPS)
    add_test(NAME takt_base_tests.${group} COMMAND takt_base_tests --group ${group})
    set_tests_properties(takt_base_tests.${group} PROPERTIES TIMEOUT 300)
endforeach()

add_executable(takt_tests
    test_main.cpp
    app/test_application.cpp
    app/test_unit.cpp
    app/test_unit_manager.cpp
    cli/test_command_line.cpp
    event/test_qt_macros.cpp
    event/test_signal.cpp
    functional/test_inplace_function.cpp
    object/test_object_type.cpp
    object/test_object_type_registry.cpp
    state/test_state_machine.cpp
    task/test_active_object.cpp
    task/test_task.cpp
    task/test_task_executor.cpp
    task/test_task_scheduler.cpp)

target_include_directories(takt_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(takt_tests PRIVATE takt::takt ${TAKT_TEST_OPTIONS})

set(TAKT_TEST_GROUPS app cli event functional object state task)
foreach(group IN LISTS TAKT_TEST_GROUPS)
    add_test(NAME takt_tests.${group} COMMAND takt_tests --group ${group})
    set_tests_properties(takt_tests.${group} PROPERTIES TIMEOUT 300)
endforeach()

if(TAKT_NET_AVAILABLE)
    # The HTTPS client's own program: it links takt-net (libcurl or WinHTTP), which takt-base does not.
    add_executable(takt_net_tests
        test_main.cpp
        net/test_http_client.cpp
        net/test_http_transport.cpp)
    target_include_directories(takt_net_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(takt_net_tests PRIVATE takt::net ${TAKT_TEST_OPTIONS})
    set(TAKT_NET_TEST_GROUPS net)
    foreach(group IN LISTS TAKT_NET_TEST_GROUPS)
        add_test(NAME takt_net_tests.${group} COMMAND takt_net_tests --group ${group})
        set_tests_properties(takt_net_tests.${group} PROPERTIES TIMEOUT 300)
    endforeach()
endif()

# takt-base must build without takt and without takt-net. The groups are passed with commas, which
# survive the command line of the test unchanged.
string(REPLACE ";" "," TAKT_GROUPS_ARGUMENT "${TAKT_GROUPS};${TAKT_NET_GROUPS}")
add_test(NAME takt_base_layering
    COMMAND ${CMAKE_COMMAND} -DSOURCE_DIR=${PROJECT_SOURCE_DIR} -DTAKT_GROUPS=${TAKT_GROUPS_ARGUMENT}
            -P ${CMAKE_CURRENT_SOURCE_DIR}/check_layering.cmake)

if(WIN32 AND BUILD_SHARED_LIBS)
    # Windows finds a DLL next to the executable (there is no rpath).
    add_custom_command(TARGET takt_base_tests POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:takt-base> $<TARGET_FILE_DIR:takt_base_tests>)
    add_custom_command(TARGET takt_tests POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:takt-base> $<TARGET_FILE:takt>
                $<TARGET_FILE_DIR:takt_tests>)
    if(TAKT_NET_AVAILABLE)
        add_custom_command(TARGET takt_net_tests POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:takt-base> $<TARGET_FILE:takt-net>
                    $<TARGET_FILE_DIR:takt_net_tests>)
    endif()
endif()
