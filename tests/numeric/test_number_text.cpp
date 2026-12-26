#include <array>
#include <clocale>
#include <cmath>
#include <limits>
#include <string>
#include <string_view>

#include "takt/numeric/number_text.hpp"
#include "test_framework.hpp"
#include "text_helpers.hpp"

using test::span_of;

namespace {

[[nodiscard]] bool parses_to(const std::string_view text, const double expected) noexcept {
    double value{0.0};
    return takt::is_ok(takt::parse_number(span_of(text), value)) && (std::fabs(value - expected) < 1e-12);
}

/// Like parses_to(), without a tolerance: the nearest double.
[[nodiscard]] bool parses_exactly_to(const std::string_view text, const double expected) noexcept {
    double value{0.0};
    return takt::is_ok(takt::parse_number(span_of(text), value)) && (!(value < expected)) && (!(value > expected));
}

// NOLINTBEGIN(concurrency-mt-unsafe): the locale belongs to the whole process, and no other thread runs in this test.
/// Switches the numbers of the C library to a locale that writes 1.5 as "1,5", until it is destroyed.
class CommaLocale final {
public:
    CommaLocale() : previous_{std::setlocale(LC_NUMERIC, nullptr)} {
        for (const char* const name : {"de_DE.UTF-8", "de_DE.utf8", "de_DE", "fr_FR.UTF-8", "en_DK.UTF-8", "de-DE"}) {
            if ((!active_) && (std::setlocale(LC_NUMERIC, name) != nullptr)) {
                active_ = std::string_view{std::localeconv()->decimal_point} == ",";
            }
        }
    }
    ~CommaLocale() {
        static_cast<void>(std::setlocale(LC_NUMERIC, previous_.c_str()));
    }
    CommaLocale(const CommaLocale&) = delete;
    CommaLocale& operator=(const CommaLocale&) = delete;
    CommaLocale(CommaLocale&&) = delete;
    CommaLocale& operator=(CommaLocale&&) = delete;

    /// @return false if the system has none of these locales.
    [[nodiscard]] bool active() const noexcept {
        return active_;
    }

private:
    std::string previous_;
    bool active_{false};
};
// NOLINTEND(concurrency-mt-unsafe)

[[nodiscard]] takt::Status parse_status(const std::string_view text) noexcept {
    double value{0.0};
    return takt::parse_number(span_of(text), value);
}

[[nodiscard]] bool formats_as(const double value, const std::uint32_t decimals,
                              const std::string_view expected) noexcept {
    takt::NumberText text{};
    return takt::format_fixed(value, decimals, text) && (text.view() == expected);
}

}  // namespace

TEST_CASE(number_text_parses_decimal_numbers) {
    CHECK(parses_to("0", 0.0));
    CHECK(parses_to("-12.5", -12.5));
    CHECK(parses_to("39.9397", 39.9397));
    CHECK(parses_to(".5", 0.5));
    CHECK(parses_to("7.", 7.0));
    CHECK(parses_to("1e-3", 0.001));
    CHECK(parses_to("-2.5E+2", -250.0));
    CHECK(parses_to("1e-400", 0.0));  // Underflow: a value too.
    constexpr std::array<std::string_view, 14U> kRefused{
        {"", " 1", "1 ", "inf", "nan", "0x10", "1e", "--1", "+1", "1,5", "e5", ".", "-", "1.2.3"}};
    bool refused{true};
    for (const std::string_view text : kRefused) {
        refused = refused && (parse_status(text) == takt::Status::kInvalidArgument);
    }
    CHECK(refused);
    CHECK(parse_status("1e400") == takt::Status::kOutOfRange);
}

TEST_CASE(number_text_parses_to_the_nearest_double) {
    CHECK(parses_exactly_to("0.1", 0.1));
    CHECK(parses_exactly_to("0.30000000000000004", 0.30000000000000004));
    CHECK(parses_exactly_to("-123456789.123456789e-5", -123456789.123456789e-5));
    CHECK(parses_exactly_to("5.e-1", 0.5));
    CHECK(parses_exactly_to(".5e+1", 5.0));
    CHECK(parses_exactly_to("00.50e01", 5.0));
    CHECK(parses_exactly_to("1.7976931348623157e308", std::numeric_limits<double>::max()));
    CHECK(parses_exactly_to("4.9406564584124654e-324", std::numeric_limits<double>::denorm_min()));
    CHECK(parse_status("1.8e308") == takt::Status::kOutOfRange);
    // The point and the exponent cancel out, over the length of the longest number.
    CHECK(parses_exactly_to("0." + std::string(119U, '0') + "1e120", 1.0));
    CHECK(parses_exactly_to("1" + std::string(120U, '0') + "e-120", 1.0));
    CHECK(parses_exactly_to("0." + std::string(125U, '3'), 1.0 / 3.0));
    CHECK(parse_status("0." + std::string(126U, '3')) == takt::Status::kInvalidArgument);  // Too long.
    // Exponents beyond every integer type.
    CHECK(parse_status("0.1e99999999999999999999") == takt::Status::kOutOfRange);
    CHECK(parses_exactly_to("0.1e-99999999999999999999", 0.0));
    CHECK(parses_exactly_to("0.0e99999999999999999999", 0.0));
}

TEST_CASE(number_text_does_not_depend_on_the_locale) {
    // Does nothing where the system has no such locale. (Windows and macOS always have one; Debian and Ubuntu
    // generate those that are asked for: sudo locale-gen de_DE.UTF-8.)
    const CommaLocale locale{};
    if (!locale.active()) {
        return;
    }
    CHECK(parses_exactly_to("1.5", 1.5));
    CHECK(parses_exactly_to("-12.25e1", -122.5));
    CHECK(parses_exactly_to(".5", 0.5));
    CHECK(parse_status("1,5") == takt::Status::kInvalidArgument);
    CHECK(formats_as(1.5, 3U, "1.5"));
}

TEST_CASE(number_text_formats_fixed_decimals) {
    CHECK(formats_as(39.930'000'001, 7U, "39.93"));
    CHECK(formats_as(-2.5, 3U, "-2.5"));
    CHECK(formats_as(100.0, 2U, "100"));
    CHECK(formats_as(0.001, 3U, "0.001"));
    CHECK(formats_as(-0.0001, 3U, "0"));
    CHECK(formats_as(2.5, 0U, "3"));
    CHECK(formats_as(-2.5, 0U, "-3"));
    takt::NumberText text{};
    CHECK(!takt::format_fixed(std::numeric_limits<double>::quiet_NaN(), 2U, text));
    CHECK(!takt::format_fixed(1e18, 2U, text));
    CHECK(!takt::format_fixed(1.0, 13U, text));
    CHECK(text.empty());
}
