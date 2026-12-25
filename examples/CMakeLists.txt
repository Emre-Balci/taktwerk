# rt_periodic_loop and latency_bench show the real-time foundation alone, so they link takt-base only;
# unit_application shows the application patterns of takt built on it; cli_tool shows CommandLine.
add_executable(rt_periodic_loop rt_periodic_loop.cpp)
target_link_libraries(rt_periodic_loop PRIVATE takt::base ${TAKT_TEST_OPTIONS})

add_executable(latency_bench latency_bench.cpp)
target_link_libraries(latency_bench PRIVATE takt::base ${TAKT_TEST_OPTIONS})

add_executable(unit_application unit_application.cpp)
target_link_libraries(unit_application PRIVATE takt::takt ${TAKT_TEST_OPTIONS})

add_executable(cli_tool cli_tool.cpp)
target_link_libraries(cli_tool PRIVATE takt::takt ${TAKT_TEST_OPTIONS})

if(WIN32 AND BUILD_SHARED_LIBS)
    # Windows finds a DLL next to the executable (there is no rpath).
    add_custom_command(TARGET rt_periodic_loop POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:takt-base> $<TARGET_FILE_DIR:rt_periodic_loop>)
    add_custom_command(TARGET latency_bench POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:takt-base> $<TARGET_FILE_DIR:latency_bench>)
    add_custom_command(TARGET unit_application POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:takt-base> $<TARGET_FILE:takt>
                $<TARGET_FILE_DIR:unit_application>)
    add_custom_command(TARGET cli_tool POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:takt-base> $<TARGET_FILE:takt>
                $<TARGET_FILE_DIR:cli_tool>)
endif()
