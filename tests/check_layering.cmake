# Checks that takt-base builds on its own: none of its files (headers, sources and tests) may
# include a header of a group of takt or of takt-net. CTest runs it as
#   cmake -DSOURCE_DIR=<repository> -DTAKT_GROUPS=<group>,<group>,... -P check_layering.cmake

if((NOT DEFINED SOURCE_DIR) OR (NOT DEFINED TAKT_GROUPS))
    message(FATAL_ERROR "usage: cmake -DSOURCE_DIR=<repository> -DTAKT_GROUPS=<group>,... -P check_layering.cmake")
endif()

string(REPLACE "," "|" groups "${TAKT_GROUPS}")
file(GLOB_RECURSE candidates
    "${SOURCE_DIR}/include/takt/*.hpp"
    "${SOURCE_DIR}/src/*.hpp"
    "${SOURCE_DIR}/src/*.cpp"
    "${SOURCE_DIR}/tests/*.hpp"
    "${SOURCE_DIR}/tests/*.cpp")

set(violations "")
foreach(file IN LISTS candidates)
    file(RELATIVE_PATH relative "${SOURCE_DIR}" "${file}")
    # The files of takt and takt-net: their groups, their tests and their umbrella headers.
    if((relative MATCHES "^(include/takt|src|tests)/(${groups})/") OR (relative STREQUAL "include/takt/takt.hpp")
       OR (relative STREQUAL "include/takt/net.hpp"))
        continue()
    endif()
    file(STRINGS "${file}" lines REGEX "^[ \t]*#[ \t]*include[ \t]*[\"<]takt/(${groups})/")
    foreach(line IN LISTS lines)
        string(APPEND violations "\n  ${relative}: ${line}")
    endforeach()
endforeach()

if(violations)
    message(FATAL_ERROR "files of takt-base include headers of takt or takt-net:${violations}")
endif()
list(LENGTH candidates count)
message(STATUS "checked ${count} files: takt-base includes no header of takt or takt-net")
