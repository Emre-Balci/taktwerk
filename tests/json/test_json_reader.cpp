#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string_view>

#include "takt/json/json_reader.hpp"
#include "takt/protocol/text.hpp"
#include "test_framework.hpp"
#include "text_helpers.hpp"

using test::span_of;

namespace {

/// Skips the whole of @p text as one value. @return the status of skip_value(), or of finish() after it.
takt::Status skip_all(const std::string_view text) noexcept {
    takt::JsonReader reader{span_of(text)};
    takt::Status status{reader.skip_value()};
    if (takt::is_ok(status)) {
        status = reader.finish();
    }
    return status;
}

}  // namespace

TEST_CASE(json_visits_members_and_elements_in_order) {
    takt::JsonReader reader{span_of(R"( {"a": 7, "list": [1, 2, 3], "flag": true, "none": null} )")};
    std::uint64_t a{0U};
    std::uint64_t sum{0U};
    std::size_t elements{0U};
    bool flag{false};
    std::uint32_t members{0U};
    const takt::Status status{takt::for_each_member(reader, [&](const takt::Span<const char> name) noexcept {
        ++members;
        takt::Status member{takt::Status::kOk};
        if (takt::equals(name, "a")) {
            member = takt::read_unsigned(reader, a);
        } else if (takt::equals(name, "list")) {
            member = takt::for_each_element(reader, [&](const std::size_t index) noexcept {
                std::uint64_t value{0U};
                const takt::Status element{takt::read_unsigned(reader, value)};
                sum += value;
                elements = index + 1U;
                return element;
            });
        } else if (takt::equals(name, "flag")) {
            member = reader.read_bool(flag);
        } else {
            member = reader.read_null();
        }
        return member;
    })};
    CHECK(takt::is_ok(status));
    CHECK(takt::is_ok(reader.finish()));
    CHECK(members == 4U);
    CHECK(a == 7U);
    CHECK(sum == 6U);
    CHECK(elements == 3U);
    CHECK(flag);
}

TEST_CASE(json_empty_containers_visit_nothing) {
    takt::JsonReader object{span_of("{ }")};
    std::uint32_t calls{0U};
    CHECK(takt::is_ok(takt::for_each_member(object, [&calls](const takt::Span<const char> /*name*/) noexcept {
        ++calls;
        return takt::Status::kOk;
    })));
    takt::JsonReader array{span_of("[]")};
    CHECK(takt::is_ok(takt::for_each_element(array, [&calls](const std::size_t) noexcept {
        ++calls;
        return takt::Status::kOk;
    })));
    CHECK(calls == 0U);
}

TEST_CASE(json_visitor_error_ends_the_object) {
    takt::JsonReader reader{span_of(R"({"a":1,"b":2})")};
    std::uint32_t calls{0U};
    const takt::Status status{takt::for_each_member(reader, [&](const takt::Span<const char> /*name*/) noexcept {
        ++calls;
        return takt::Status::kNotFound;
    })};
    CHECK(status == takt::Status::kNotFound);
    CHECK(calls == 1U);
}

TEST_CASE(json_rejects_malformed_containers) {
    for (const std::string_view text : std::array<std::string_view, 8U>{
             {R"({"a":1)", R"({"a" 1})", R"({"a":1,})", R"({a:1})", R"([1,2)", R"([1,,2])", R"([1 2])", ""}}) {
        takt::JsonReader reader{span_of(text)};
        const takt::Status status{takt::for_each_member(
            reader, [&reader](const takt::Span<const char> /*name*/) noexcept { return reader.skip_value(); })};
        const takt::Status skipped{skip_all(text)};
        CHECK(!takt::is_ok(status) || !takt::is_ok(reader.finish()));
        CHECK(!takt::is_ok(skipped));
    }
}

TEST_CASE(json_skips_any_value) {
    // Outside the macro: MSVC's preprocessor misreads a raw string with \" in a macro argument.
    constexpr std::string_view kNested{R"({"a":[1,{"b":[[],{}]},"x\"]"],"c":{"d":null,"e":-0.5e-3},"f":false})"};
    CHECK(takt::is_ok(skip_all(kNested)));
    CHECK(takt::is_ok(skip_all("[]")));
    CHECK(takt::is_ok(skip_all("  42  ")));
    CHECK(takt::is_ok(skip_all(R"("text")")));
    CHECK(skip_all(R"({"a":[1,2}})") == takt::Status::kInvalidArgument);
    CHECK(skip_all(R"([1]])") == takt::Status::kInvalidArgument);  // Trailing text: finish() rejects it.
    CHECK(skip_all("nul") == takt::Status::kInvalidArgument);
}

TEST_CASE(json_skip_value_limits_the_depth) {
    std::array<char, (2U * takt::JsonReader::kMaxDepth) + 2U> deep{};
    for (std::size_t index{0U}; index <= takt::JsonReader::kMaxDepth; ++index) {
        deep[index] = '[';
        deep[deep.size() - 1U - index] = ']';
    }
    CHECK(skip_all(std::string_view{deep.data(), deep.size()}) == takt::Status::kOutOfRange);
    CHECK(takt::is_ok(skip_all(std::string_view{deep.data() + 1, deep.size() - 2U})));
}

TEST_CASE(json_reads_numbers_as_written) {
    for (const std::string_view text : std::array<std::string_view, 6U>{{"0", "-0", "12", "-12.50", "1e9", "2.5E-3"}}) {
        takt::JsonReader reader{span_of(text)};
        takt::Span<const char> number{};
        CHECK(takt::is_ok(reader.read_number(number)));
        CHECK(takt::equals(number, text));
    }
    for (const std::string_view text : std::array<std::string_view, 6U>{{"-", "1.", ".5", "1e", "+1", "x"}}) {
        takt::JsonReader reader{span_of(text)};
        takt::Span<const char> number{};
        CHECK(!takt::is_ok(reader.read_number(number)) || !takt::is_ok(reader.finish()));
    }
}

TEST_CASE(json_reads_integers_with_their_ranges) {
    std::int64_t value{0};
    takt::JsonReader minimum{span_of("-9223372036854775808")};
    CHECK(takt::is_ok(takt::read_signed(minimum, value)));
    CHECK(value == std::numeric_limits<std::int64_t>::min());
    takt::JsonReader code{span_of("-1121")};
    CHECK(takt::is_ok(takt::read_signed(code, value)));
    CHECK(value == -1121);
    takt::JsonReader too_large{span_of("9223372036854775808")};
    CHECK(takt::read_signed(too_large, value) == takt::Status::kOverflow);
    takt::JsonReader fraction{span_of("1.5")};
    CHECK(takt::read_signed(fraction, value) == takt::Status::kInvalidArgument);

    std::uint32_t small{0U};
    takt::JsonReader fits{span_of("4294967295")};
    CHECK(takt::is_ok(takt::read_unsigned32(fits, small)));
    CHECK(small == 4'294'967'295U);
    takt::JsonReader beyond{span_of("4294967296")};
    CHECK(takt::read_unsigned32(beyond, small) == takt::Status::kOverflow);
    std::uint64_t unsigned_value{0U};
    takt::JsonReader negative{span_of("-1")};
    CHECK(takt::read_unsigned(negative, unsigned_value) == takt::Status::kInvalidArgument);
}

TEST_CASE(json_strings_keep_escapes_until_decoded) {
    // A string as written. The backslash-u escape and its digits are apart, so that nothing on the way turns
    // them into the character, and outside the macros: MSVC's preprocessor misreads a raw string with \" in one.
    constexpr std::string_view kRaw{R"(a\"b\\c\/d\n\)"
                                    "u00e9"};
    constexpr std::string_view kQuoted{R"("a\"b\\c\/d\n\)"
                                       "u00e9\""};
    takt::JsonReader reader{span_of(kQuoted)};
    takt::Span<const char> raw{};
    REQUIRE(takt::is_ok(reader.read_string(raw)));
    CHECK(takt::equals(raw, kRaw));
    std::array<char, 32U> decoded{};
    const takt::Result<std::size_t> size{takt::unescape(raw, takt::Span<char>{decoded})};
    REQUIRE(size.has_value());
    CHECK(std::string_view(decoded.data(), size.value()) == "a\"b\\c/d\n\xC3\xA9");  // U+00E9 in UTF-8.
    std::array<char, 4U> small{};
    CHECK(takt::unescape(raw, takt::Span<char>{small}).status() == takt::Status::kOutOfRange);

    for (const std::string_view text :
         std::array<std::string_view, 4U>{{R"("open)", R"("\x")", R"("\u12")", R"("\)"}}) {
        takt::JsonReader bad{span_of(text)};
        CHECK(bad.read_string(raw) == takt::Status::kInvalidArgument);
    }
}

TEST_CASE(json_unicode_escapes_decode_into_utf8) {
    // Each escape is built from pieces: written whole, a tool may turn it into its character.
    std::array<char, 16U> out{};
    takt::Result<std::size_t> size{takt::unescape(span_of("\\"
                                                          "u0041\\"
                                                          "u00fc\\"
                                                          "u20ac"),
                                                  takt::Span<char>{out})};
    REQUIRE(size.has_value());
    CHECK(std::string_view(out.data(), size.value()) == "A\xC3\xBC\xE2\x82\xAC");  // A, u umlaut, euro sign.
    // A surrogate pair is one character: U+1F600, F0 9F 98 80.
    size = takt::unescape(span_of("\\"
                                  "ud83d\\"
                                  "ude00!"),
                          takt::Span<char>{out});
    REQUIRE(size.has_value());
    CHECK(std::string_view(out.data(), size.value()) == "\xF0\x9F\x98\x80!");
    // A lone surrogate, a high one followed by something else, and NUL are no characters.
    for (const std::string_view bad : std::array<std::string_view, 4U>{{std::string_view{"\\"
                                                                                         "ud83d"},
                                                                        std::string_view{"\\"
                                                                                         "ude00"},
                                                                        std::string_view{"\\"
                                                                                         "ud83d\\"
                                                                                         "u0041"},
                                                                        std::string_view{"\\"
                                                                                         "u0000"}}}) {
        CHECK(takt::unescape(span_of(bad), takt::Span<char>{out}).status() == takt::Status::kInvalidArgument);
    }
    // A character that does not fit whole is not written in part.
    std::array<char, 3U> small{};
    CHECK(takt::unescape(span_of("\\"
                                 "ud83d\\"
                                 "ude00"),
                         takt::Span<char>{small})
              .status() == takt::Status::kOutOfRange);
    const std::array<char, 3U> untouched{};
    CHECK(small == untouched);
}

TEST_CASE(json_reads_decimals) {
    // Strings and numbers alike, exact at the decimals of the type; text with more digits is refused, not rounded.
    takt::JsonReader reader{span_of(R"(["78314.01000000", 0.5, "-12", 1e0])")};
    takt::Decimal<8U> price{};
    takt::Decimal<8U> half{};
    takt::Decimal<8U> negative{};
    takt::Decimal<8U> exponent{};
    const takt::Status status{takt::for_each_element(reader, [&](const std::size_t index) noexcept {
        takt::Status element{takt::Status::kOk};
        if (index == 0U) {
            element = takt::read_decimal(reader, price);
        } else if (index == 1U) {
            element = takt::read_decimal(reader, half);
        } else if (index == 2U) {
            element = takt::read_decimal(reader, negative);
        } else {
            // A number with an exponent is not a decimal text.
            element = takt::read_decimal(reader, exponent);
            CHECK(element == takt::Status::kInvalidArgument);
            element = takt::Status::kOk;
        }
        return element;
    })};
    CHECK(takt::is_ok(status));
    CHECK(price.units() == 7'831'401'000'000);
    CHECK(half.units() == 50'000'000);
    CHECK(negative.units() == -1'200'000'000);

    takt::Decimal<8U> value{};
    takt::JsonReader inexact{span_of(R"("1.123456789")")};
    CHECK(takt::read_decimal(inexact, value) == takt::Status::kInvalidArgument);
    takt::JsonReader not_a_number{span_of("true")};
    CHECK(takt::read_decimal(not_a_number, value) == takt::Status::kInvalidArgument);
    // 10^11 at 8 decimals does not fit: kOverflow.
    takt::JsonReader huge{span_of(R"("100000000000")")};
    CHECK(takt::read_decimal(huge, value) == takt::Status::kOverflow);
}

TEST_CASE(json_reads_text_and_doubles) {
    takt::JsonReader reader{
        span_of(R"(["4bab2f", 39.930001, -0.5, 1.7938368E9, 7, 1e400, "TOO_LONG_FOR_THE_STRING"])")};
    takt::StaticString<8U> hex{};
    std::array<double, 4U> values{};
    takt::StaticString<8U> too_long{};
    const takt::Status status{takt::for_each_element(reader, [&](const std::size_t index) noexcept {
        takt::Status element{takt::Status::kOk};
        if (index == 0U) {
            element = takt::read_text(reader, hex);
        } else if (index <= 4U) {
            element = takt::read_double(reader, values[index - 1U]);
        } else if (index == 5U) {
            CHECK(takt::read_double(reader, values[0U]) == takt::Status::kOutOfRange);  // Beyond a double.
        } else {
            CHECK(takt::read_text(reader, too_long) == takt::Status::kOutOfRange);
        }
        return element;
    })};
    CHECK(takt::is_ok(status));
    CHECK(hex.view() == "4bab2f");
    CHECK(std::fabs(values[0U] - 39.930001) < 1e-12);
    CHECK(std::fabs(values[1U] + 0.5) < 1e-15);
    CHECK(std::fabs(values[2U] - 1'793'836'800.0) < 1e-6);
    CHECK(std::fabs(values[3U] - 7.0) < 1e-15);
    CHECK(too_long.empty());

    takt::JsonReader text{span_of(R"("1.5")")};
    double value{0.0};
    CHECK(takt::read_double(text, value) == takt::Status::kInvalidArgument);  // A string, not a number.
}
