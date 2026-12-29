# One executable per parser: libFuzzer supplies main() and the input loop; the target feeds one input
# to the component's parsing entry points. Test code like tests/, so it may allocate.
function(takt_add_fuzzer name library)
    add_executable(fuzz_${name} fuzz_${name}.cpp)
    target_link_libraries(fuzz_${name} PRIVATE ${library} ${TAKT_TEST_OPTIONS})
    target_compile_options(fuzz_${name} PRIVATE -fsanitize=fuzzer)
    target_link_options(fuzz_${name} PRIVATE -fsanitize=fuzzer)
endfunction()

# The parsers are compiled into the libraries: without this, libFuzzer does not see which of their code an input
# reaches, and mutates blindly.
foreach(library IN ITEMS takt-base takt takt-net)
    if(TARGET ${library})
        target_compile_options(${library} PRIVATE -fsanitize=fuzzer-no-link)
        # Also for the tests and examples of such a build, which otherwise link only with a sanitizer.
        target_link_options(${library} INTERFACE $<BUILD_INTERFACE:-fsanitize=fuzzer-no-link>)
    endif()
endforeach()

takt_add_fuzzer(json_reader takt::base)
takt_add_fuzzer(number_text takt::base)
takt_add_fuzzer(delimited_framer takt::base)
takt_add_fuzzer(command_line takt::takt)

if(TARGET takt-net)
    takt_add_fuzzer(http_transport takt::net)
endif()
