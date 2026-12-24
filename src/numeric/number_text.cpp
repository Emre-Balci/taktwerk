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
        // strtod needs a NUL-terminated copy; the shape was checked, so it reads all of it.
        std::array<char, kMaxNumberLength + 1U> copy{};
        for (std::size_t index{0U}; index < text.size(); ++index) {
            copy[index] = text[index];
        }
        errno = 0;
        const double parsed{std::strtod(copy.data(), nullptr)};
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
