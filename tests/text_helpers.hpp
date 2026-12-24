/// @file text_helpers.hpp
/// @brief Small helpers of the tests for text.

#ifndef TAKT_TESTS_TEXT_HELPERS_HPP
#define TAKT_TESTS_TEXT_HELPERS_HPP

#include <string_view>

#include "takt/containers/span.hpp"

namespace test {

/// The characters of @p text as a span.
[[nodiscard]] inline takt::Span<const char> span_of(const std::string_view text) noexcept {
    return takt::Span<const char>{text.data(), text.size()};
}

}  // namespace test

#endif  // TAKT_TESTS_TEXT_HELPERS_HPP
