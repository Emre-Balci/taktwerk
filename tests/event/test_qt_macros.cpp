// Qt defines these macros in its headers, so a program that includes them before takt must still build: nothing in
// takt may have one of their names. Compiling this file is most of the test.

#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <thread>

#define emit
#define signals public
#define slots
#define foreach for

#include "takt/base.hpp"
#include "takt/takt.hpp"
#include "test_framework.hpp"

TEST_CASE(headers_build_after_the_macros_of_qt) {
    takt::Logger<4U> logger{takt::LogLevel::kInfo};
    logger.log(takt::LogLevel::kInfo, "value {}", std::int32_t{7});
    std::uint32_t lines{0U};
    const takt::LogSink count_lines{[](const char* const /*text*/, const std::size_t /*length*/,
                                       void* const context) noexcept { ++*static_cast<std::uint32_t*>(context); }};
    CHECK(logger.drain(count_lines, &lines, 10U) == 1U);
    CHECK(lines == 1U);
}
