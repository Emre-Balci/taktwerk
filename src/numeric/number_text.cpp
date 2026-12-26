#include "takt/numeric/number_text.hpp"

#include <array>
#include <cerrno>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <string_view>

#include "takt/numeric/float.hpp"
#include "takt/protocol/text.hpp"

namespace takt {

namespace {

constexpr std::array<std::uint64_t, kMaxFixedDecimals + 1U> kPowersOfTen{
    {1U, 10U, 100U, 1'000U, 10'000U, 100'000U, 1'000'000U, 10'000'000U, 100'000'000U, 1'000'000'000U, 10'000'000'000U,
     100'000'000'000U, 1'000'000'000'000U}};

/// 2^63, exactly a double: format_fixed() writes scaled magnitudes below it.
constexpr double kLimit{9'223'372'036'854'775'808.0};

/// The digits of a std::uint64_t.
constexpr std::size_t kMaxDigits{20U};

/// The longest number parse_number() reads.
constexpr std::size_t kMaxNumberLength{127U};

/// Larger exponents are read as this one. No number of kMaxNumberLength characters tells them apart: it is zero, or
/// beyond a double.
constexpr std::int64_t kMaxExponent{100'000};

/// A number without a point: the digits of the longest number, and "e-" with an exponent of up to kMaxExponent plus
/// kMaxNumberLength.
using PlainNumber = StaticString<kMaxNumberLength + 8U>;

// Characters are only compared, so the numerical value of a character is never used (MISRA C++:2023 Rule 7.0.3).
constexpr std::string_view kDigits{"0123456789"};

[[nodiscard]] bool is_digit(const char character) noexcept {
    return kDigits.find(character) != std::string_view::npos;
}

/// Whether @p text has the shape -?digits?(.digits?)?([eE][+-]?digits)? with a digit before or after the point.
[[nodiscard]] bool is_number_shape(const Span<const char> text) noexcept {
    std::size_t at{0U};
    if ((at < text.size()) && (text[at] == '-')) {
        ++at;
    }
    std::size_t mantissa_digits{0U};
    for (; (at < text.size()) && is_digit(text[at]); ++at) {
        ++mantissa_digits;
    }
    if ((at < text.size()) && (text[at] == '.')) {
        ++at;
        for (; (at < text.size()) && is_digit(text[at]); ++at) {
            ++mantissa_digits;
        }
    }
    bool valid{mantissa_digits > 0U};
    if (valid && (at < text.size()) && ((text[at] == 'e') || (text[at] == 'E'))) {
        ++at;
        if ((at < text.size()) && ((text[at] == '+') || (text[at] == '-'))) {
            ++at;
        }
        std::size_t exponent_digits{0U};
        for (; (at < text.size()) && is_digit(text[at]); ++at) {
            ++exponent_digits;
        }
        valid = exponent_digits > 0U;
    }
    return valid && (at == text.size());
}

/// Reads the exponent @p text, [+-]?digits (nothing: 0), as at most kMaxExponent in magnitude.
[[nodiscard]] std::int64_t read_exponent(const Span<const char> text) noexcept {
    std::int64_t magnitude{0};
    bool negative{false};
    for (const char character : text) {
        const std::size_t digit{kDigits.find(character)};
        if (digit != std::string_view::npos) {
            magnitude = (magnitude * 10) + static_cast<std::int64_t>(digit);
            magnitude = (magnitude < kMaxExponent) ? magnitude : kMaxExponent;
        } else {
            negative = character == '-';
        }
    }
    return negative ? -magnitude : magnitude;
}

/// Writes the value of @p text without a point, e.g. "-125e1" for "-1.25e3": std::strtod reads a point only where the
/// locale of the process has one, and this library does not decide on that locale.
/// @pre is_number_shape(text) and text.size() <= kMaxNumberLength
[[nodiscard]] PlainNumber without_point(const Span<const char> text) noexcept {
    PlainNumber number{};
    std::int64_t decimals{0};
    bool after_point{false};
    std::size_t at{0U};
    for (; (at < text.size()) && (text[at] != 'e') && (text[at] != 'E'); ++at) {
        if (text[at] == '.') {
            after_point = true;
        } else {
            static_cast<void>(number.append(text[at]));  // It fits: see PlainNumber.
            decimals += after_point ? 1 : 0;
        }
    }
    const bool has_exponent{at < text.size()};
    const std::int64_t exponent{(has_exponent ? read_exponent(text.subspan(at + 1U)) : 0) - decimals};
    static_cast<void>(number.append((exponent < 0) ? "e-" : "e"));  // It fits: see PlainNumber.
    const std::uint64_t magnitude{static_cast<std::uint64_t>((exponent < 0) ? -exponent : exponent)};
    static_cast<void>(append_unsigned(number, magnitude));  // It fits: see PlainNumber.
    return number;
}

}  // namespace

bool format_fixed(const double value, const std::uint32_t decimals, NumberText& text) noexcept {
    const bool valid{std::isfinite(value) && (decimals <= kMaxFixedDecimals)};
    const std::uint64_t power{valid ? kPowersOfTen[decimals] : 1U};
    const double scaled{valid ? std::round(value * static_cast<double>(power)) : 0.0};
    const bool fits{valid && (std::fabs(scaled) < kLimit)};
    if (fits) {
        // The scaled magnitude's digits: the whole part, then the fraction without its trailing zeros.
        const std::uint64_t magnitude{saturating_cast<std::uint64_t>(std::fabs(scaled))};
        std::uint64_t fraction{magnitude % power};
        std::size_t fraction_digits{decimals};
        for (std::size_t round{0U};
             (round < kMaxFixedDecimals) && (fraction_digits > 0U) && (fraction != 0U) && ((fraction % 10U) == 0U);
             ++round) {
            fraction /= 10U;
            --fraction_digits;
        }
        text.clear();
        if ((scaled < 0.0) && (magnitude > 0U)) {  // No "-0".
            static_cast<void>(text.append('-'));   // It fits: see NumberText.
        }
        static_cast<void>(append_unsigned(text, magnitude / power));  // It fits: see NumberText.
        if (fraction != 0U) {
            static_cast<void>(text.append('.'));  // It fits: see NumberText.
            std::array<char, kMaxDigits> digits{};
            const std::size_t length{format_unsigned(fraction, Span<char>{digits}).value_or(0U)};
            for (std::size_t zero{length}; zero < fraction_digits; ++zero) {  // Leading zeros: 0.001.
                static_cast<void>(text.append('0'));                          // It fits: see NumberText.
            }
            static_cast<void>(text.append(Span<const char>{digits.data(), length}));  // It fits: see NumberText.
        }
    }
    return fits;
}

Status parse_number(const Span<const char> text, double& value) noexcept {
    Status status{Status::kOk};
    if ((text.size() > kMaxNumberLength) || (!is_number_shape(text))) {
        status = Status::kInvalidArgument;
    } else {
        const PlainNumber number{without_point(text)};
        errno = 0;
        const double parsed{std::strtod(number.c_str(), nullptr)};  // The shape was checked: it reads all of it.
        errno = 0;
        if (std::isfinite(parsed)) {
            value = parsed;  // An underflow to zero or to a denormal is a value too.
        } else {
            status = Status::kOutOfRange;
        }
    }
    return status;
}

}  // namespace takt
