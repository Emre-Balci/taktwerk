# One executable per parser: libFuzzer supplies main() and the input loop; the target feeds one input
# to the component's parsing entry points. Test code like tests/, so it may allocate.
function(takt_add_fuzzer name library)
    add_executable(fuzz_${name} fuzz_${name}.cpp)
    target_link_libraries(fuzz_${name} PRIVATE ${library} ${TAKT_TEST_OPTIONS})
    target_compile_options(fuzz_${name} PRIVATE -fsanitize=fuzzer)
    target_link_options(fuzz_${name} PRIVATE -fsanitize=fuzzer)
endfunction()

takt_add_fuzzer(json_reader takt::base)
takt_add_fuzzer(number_text takt::base)
takt_add_fuzzer(delimited_framer takt::base)
takt_add_fuzzer(command_line takt::takt)

if(TARGET takt-net)
    takt_add_fuzzer(http_transport takt::net)
endif()
