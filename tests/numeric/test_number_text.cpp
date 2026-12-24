#include <array>
#include <cmath>
#include <limits>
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
