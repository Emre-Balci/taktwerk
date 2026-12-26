/// @file number_text.hpp
/// @brief Decimal numbers as text and back without stdio: rounded fixed-point output and strict parsing (the JSON
///        writer and reader use them).

#ifndef TAKT_NUMERIC_NUMBER_TEXT_HPP
#define TAKT_NUMERIC_NUMBER_TEXT_HPP

#include <cstdint>

#include "takt/containers/span.hpp"
#include "takt/containers/static_string.hpp"
#include "takt/core/status.hpp"

namespace takt {

/// The text of a number: a sign, 19 digits, a point and 12 more fit with room to spare.
using NumberText = StaticString<47U>;

/// The most digits after the point that format_fixed() writes.
inline constexpr std::uint32_t kMaxFixedDecimals{12U};

/// Writes @p value rounded to @p decimals digits after the point (half away from zero), without the trailing zeros of
/// its fraction and without a point when nothing follows it: 39.93, -2.5, 100, 0.001; never "-0".
/// @return false (@p text then unchanged) for a value that is not finite, more than kMaxFixedDecimals decimals, or a
///         magnitude whose product with 10^decimals reaches 2^63.
[[nodiscard]] bool format_fixed(double value, std::uint32_t decimals, NumberText& text) noexcept;

/// Reads the whole of @p text as a decimal number: an optional '-', digits with an optional point, an optional
/// exponent ("1e-3", "-12.5", ".5", "7."). Converted by std::strtod to the nearest double; the point is a point
/// whatever the locale of the process.
/// @return kOk; kInvalidArgument for anything else (spaces, "inf", "nan", hexadecimal, empty); kOutOfRange for a
///         number beyond a double (1e400).
[[nodiscard]] Status parse_number(Span<const char> text, double& value) noexcept;

}  // namespace takt

#endif  // TAKT_NUMERIC_NUMBER_TEXT_HPP
