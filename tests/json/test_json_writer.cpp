#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string_view>

#include "takt/json/json_reader.hpp"
#include "takt/json/json_writer.hpp"
#include "takt/protocol/text.hpp"
#include "test_framework.hpp"

namespace {

/// The text written so far, as a view.
std::string_view view_of(const takt::JsonWriter& writer) noexcept {
    const takt::Span<const char> text{writer.text()};
    return std::string_view{text.data(), text.size()};
}

/// The document of the pretty-printing tests.
void write_document(takt::JsonWriter& writer) noexcept {
    writer.begin_object();
    writer.key("name");
    writer.string("RSI \"fast\"");
    writer.key("rules");
    writer.begin_array();
    writer.begin_object();
    writer.key("value");
    writer.unsigned_number(30U);
    writer.key("empty");
    writer.begin_object();
    writer.end_object();
    writer.key("list");
    writer.begin_array();
    writer.end_array();
    writer.end_object();
    writer.end_array();
    writer.key("ok");
    writer.boolean(true);
    writer.end_object();
}

}  // namespace

TEST_CASE(json_writer_pretty_prints) {
    // In a variable: MSVC's preprocessor misreads a raw string with \" in a macro argument.
    const std::string_view expected{R"({
  "name": "RSI \"fast\"",
  "rules": [
    {
      "value": 30,
      "empty": {},
      "list": []
    }
  ],
  "ok": true
}
)"};
    std::array<char, 256U> buffer{};
    takt::JsonWriter writer{takt::Span<char>{buffer}};
    write_document(writer);
    const takt::Result<std::size_t> size{writer.finish()};
    REQUIRE(size.has_value());
    CHECK(size.value() == expected.size());
    CHECK(view_of(writer) == expected);
    // The final newline is written once.
    CHECK(writer.finish().value_or(0U) == expected.size());
}

TEST_CASE(json_writer_writes_compact_text) {
    const std::string_view expected{R"({"name":"RSI \"fast\"","rules":[{"value":30,"empty":{},"list":[]}],"ok":true})"};
    std::array<char, 256U> buffer{};
    takt::JsonWriter writer{takt::Span<char>{buffer}, 0U};
    write_document(writer);
    CHECK(writer.finish().value_or(0U) == expected.size());
    CHECK(view_of(writer) == expected);
}

TEST_CASE(json_writer_lays_out_inline_containers) {
    const std::string_view expected{R"({
  "left": { "indicator": "macd", "periods": [12, 26, 9], "options": { "a": [], "b": {} } },
  "list": [1, 2],
  "empty": {}
}
)"};
    std::array<char, 256U> buffer{};
    takt::JsonWriter writer{takt::Span<char>{buffer}};
    writer.begin_object();
    writer.key("left");
    writer.begin_object(takt::JsonLayout::kInline);
    writer.key("indicator");
    writer.string("macd");
    writer.key("periods");
    writer.begin_array();  // Inline inside an inline object, whatever is asked.
    writer.unsigned_number(12U);
    writer.unsigned_number(26U);
    writer.unsigned_number(9U);
    writer.end_array();
    writer.key("options");
    writer.begin_object();
    writer.key("a");
    writer.begin_array();
    writer.end_array();
    writer.key("b");
    writer.begin_object();
    writer.end_object();
    writer.end_object();
    writer.end_object();
    writer.key("list");
    writer.begin_array(takt::JsonLayout::kInline);
    writer.unsigned_number(1U);
    writer.unsigned_number(2U);
    writer.end_array();
    writer.key("empty");
    writer.begin_object(takt::JsonLayout::kInline);
    writer.end_object();
    writer.end_object();
    CHECK(writer.finish().value_or(0U) == expected.size());
    CHECK(view_of(writer) == expected);
}

TEST_CASE(json_writer_escapes_strings) {
    // Control characters built from pieces: written inside a raw string, a tool may turn them into
    // something else.
    std::array<char, 16U> text{};
    const std::string_view plain{"a\"b\\c/"};
    std::size_t length{0U};
    for (const char character : plain) {
        text[length] = character;
        ++length;
    }
    const std::array<char, 8U> controls{{'\n', '\r', '\t', '\b', '\f', '\x01', '\x1F', '\x00'}};
    for (const char character : controls) {
        text[length] = character;
        ++length;
    }
    // "ü" in UTF-8 (0xC3 0xBC) passes through unchanged.
    const std::string_view umlaut{"\xC3\xBC"};
    text[length] = umlaut[0U];
    text[length + 1U] = umlaut[1U];
    length += 2U;

    std::array<char, 128U> buffer{};
    takt::JsonWriter writer{takt::Span<char>{buffer}, 0U};
    writer.string(std::string_view{text.data(), length});
    const takt::Result<std::size_t> size{writer.finish()};
    REQUIRE(size.has_value());
    const std::string_view expected{"\"a\\\"b\\\\c/\\n\\r\\t\\b\\f\\u0001\\u001f\\u0000\xC3\xBC\""};
    CHECK(view_of(writer) == expected);

    // JsonReader refuses the NUL (it would cut the text short as a C string), and reads back everything else.
    takt::JsonReader reader{writer.text()};
    takt::StaticString<64U> read{};
    CHECK(takt::read_text(reader, read) == takt::Status::kInvalidArgument);
    std::array<char, 16U> without{};  // The text without its NUL (the last control), the UTF-8 after it included.
    const std::size_t nul{(plain.size() + controls.size()) - 1U};
    std::size_t kept{0U};
    for (std::size_t index{0U}; index < length; ++index) {
        if (index != nul) {
            without[kept] = text[index];
            ++kept;
        }
    }
    const std::string_view written{without.data(), kept};
    std::array<char, 128U> other{};
    takt::JsonWriter without_nul{takt::Span<char>{other}, 0U};
    without_nul.string(written);
    REQUIRE(without_nul.finish().has_value());
    takt::JsonReader again{without_nul.text()};
    CHECK(takt::is_ok(takt::read_text(again, read)));
    CHECK(read.view() == written);
}

TEST_CASE(json_writer_writes_numbers) {
    std::array<char, 256U> buffer{};
    takt::JsonWriter writer{takt::Span<char>{buffer}, 0U};
    writer.begin_array();
    writer.unsigned_number(0U);
    writer.unsigned_number(std::numeric_limits<std::uint64_t>::max());
    writer.signed_number(std::numeric_limits<std::int64_t>::min());
    writer.signed_number(std::numeric_limits<std::int64_t>::max());
    writer.signed_number(-1);
    writer.signed_number(0);
    writer.number(100.0, 3U);
    writer.number(0.001, 3U);
    writer.number(-2.5, 1U);
    writer.number(0.0, 8U);
    writer.number(3.1415, 4U);
    writer.number(78'314.01, 2U);
    writer.boolean(false);
    writer.null();
    writer.end_array();
    const std::string_view expected{
        "[0,18446744073709551615,-9223372036854775808,9223372036854775807,-1,0,100,0.001,-2.5,0,3.1415,78314.01,"
        "false,null]"};
    CHECK(writer.finish().value_or(0U) == expected.size());
    CHECK(view_of(writer) == expected);
}

TEST_CASE(json_writer_writes_decimals_exactly) {
    std::array<char, 256U> buffer{};
    takt::JsonWriter writer{takt::Span<char>{buffer}, 0U};
    writer.begin_array();
    writer.decimal(takt::Decimal<8U>::from_units(10'000'000'000));     // 100: the integer's zeros stay
    writer.decimal(takt::Decimal<8U>::from_units(100'000));            // 0.001
    writer.decimal(takt::Decimal<4U>::from_units(-25'000));            // -2.5
    writer.decimal(takt::Decimal<8U>{});                               // 0
    writer.decimal(takt::Decimal<4U>::from_units(31'415));             // 3.1415
    writer.decimal(takt::Decimal<8U>::from_units(7'831'401'000'000));  // 78314.01
    writer.decimal(takt::Decimal<8U>::from_units(1));                  // 0.00000001: the last digit stays
    writer.decimal(takt::Decimal<8U>::from_units(-1'000'000'000));     // -10
    writer.decimal(takt::Decimal<0U>::from_units(1'200));              // 1200: no point at all
    writer.end_array();
    const std::string_view expected{"[100,0.001,-2.5,0,3.1415,78314.01,0.00000001,-10,1200]"};
    CHECK(writer.finish().value_or(0U) == expected.size());
    CHECK(view_of(writer) == expected);

    // What it writes reads back to the same value.
    takt::JsonReader reader{writer.text()};
    takt::Decimal<8U> price{};
    CHECK(takt::is_ok(takt::for_each_element(reader, [&](const std::size_t index) noexcept {
        takt::Status element{takt::Status::kOk};
        if (index == 5U) {
            element = takt::read_decimal(reader, price);
        } else {
            element = reader.skip_value();
        }
        return element;
    })));
    CHECK(price.units() == 7'831'401'000'000);
}

TEST_CASE(json_writer_rounds_and_refuses_numbers) {
    std::array<char, 256U> buffer{};
    takt::JsonWriter writer{takt::Span<char>{buffer}, 0U};
    writer.begin_array();
    writer.number(39.930'000'001, 7U);  // Rounded: 39.93
    writer.number(-0.000'01, 3U);       // Rounded to zero: no sign.
    writer.number(-122.419'416'5, 7U);
    writer.number(12.5, 0U);  // Half away from zero.
    writer.number(0.0625, 12U);
    writer.number(1e18, 0U);
    writer.end_array();
    CHECK(view_of(writer) == "[39.93,0,-122.4194165,13,0.0625,1000000000000000000]");

    std::array<char, 64U> other{};
    for (const double bad : {std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::infinity(), 1e19}) {
        takt::JsonWriter refusing{takt::Span<char>{other}, 0U};
        refusing.number(bad, 0U);
        CHECK(refusing.status() == takt::Status::kInvalidArgument);
    }
    takt::JsonWriter too_fine{takt::Span<char>{other}, 0U};
    too_fine.number(1.0, 13U);
    CHECK(too_fine.status() == takt::Status::kInvalidArgument);
}

TEST_CASE(json_writer_reports_a_full_buffer) {
    std::array<char, 256U> large{};
    takt::JsonWriter sizing{takt::Span<char>{large}};
    write_document(sizing);
    const std::size_t needed{sizing.finish().value_or(0U)};
    REQUIRE(needed > 0U);

    // One character too small: only the final newline is missing, so finish() fails, and the error sticks.
    std::array<char, 256U> buffer{};
    buffer.fill('#');
    takt::JsonWriter writer{takt::Span<char>{buffer}.first(needed - 1U)};
    write_document(writer);
    CHECK(takt::is_ok(writer.status()));
    CHECK(writer.finish().status() == takt::Status::kOutOfRange);
    CHECK(writer.status() == takt::Status::kOutOfRange);
    CHECK(buffer[needed - 1U] == '#');
    CHECK(writer.text().size() == (needed - 1U));

    // Half the size: the error comes while writing; nothing is written past the end.
    buffer.fill('#');
    takt::JsonWriter half{takt::Span<char>{buffer}.first(needed / 2U)};
    write_document(half);
    CHECK(half.status() == takt::Status::kOutOfRange);
    CHECK(half.finish().status() == takt::Status::kOutOfRange);
    CHECK(buffer[needed / 2U] == '#');
    CHECK(half.text().size() <= (needed / 2U));

    // The exact size works.
    takt::JsonWriter exact{takt::Span<char>{buffer}.first(needed)};
    write_document(exact);
    CHECK(exact.finish().value_or(0U) == needed);
}

TEST_CASE(json_writer_refuses_calls_out_of_place) {
    std::array<char, 256U> buffer{};
    {
        takt::JsonWriter writer{takt::Span<char>{buffer}};
        writer.begin_object();
        writer.unsigned_number(1U);  // A value without its key.
        CHECK(writer.status() == takt::Status::kInvalidArgument);
        writer.key("a");  // Later calls change nothing.
        CHECK(writer.text().size() == 1U);
        CHECK(writer.finish().status() == takt::Status::kInvalidArgument);
    }
    {
        takt::JsonWriter writer{takt::Span<char>{buffer}};
        writer.key("a");  // A key outside an object.
        CHECK(writer.status() == takt::Status::kInvalidArgument);
    }
    {
        takt::JsonWriter writer{takt::Span<char>{buffer}};
        writer.begin_array();
        writer.key("a");  // A key in an array.
        CHECK(writer.status() == takt::Status::kInvalidArgument);
    }
    {
        takt::JsonWriter writer{takt::Span<char>{buffer}};
        writer.begin_object();
        writer.key("a");
        writer.key("b");  // Twice in a row.
        CHECK(writer.status() == takt::Status::kInvalidArgument);
    }
    {
        takt::JsonWriter writer{takt::Span<char>{buffer}};
        writer.begin_object();
        writer.key("a");
        writer.end_object();  // A key without its value.
        CHECK(writer.status() == takt::Status::kInvalidArgument);
    }
    {
        takt::JsonWriter writer{takt::Span<char>{buffer}};
        writer.begin_object();
        writer.end_array();  // Does not match.
        CHECK(writer.status() == takt::Status::kInvalidArgument);
    }
    {
        takt::JsonWriter writer{takt::Span<char>{buffer}};
        writer.end_object();  // Nothing open.
        CHECK(writer.status() == takt::Status::kInvalidArgument);
    }
    {
        takt::JsonWriter writer{takt::Span<char>{buffer}};
        writer.boolean(true);
        writer.boolean(false);  // A second top-level value.
        CHECK(writer.status() == takt::Status::kInvalidArgument);
    }
    {
        takt::JsonWriter writer{takt::Span<char>{buffer}};
        CHECK(writer.finish().status() == takt::Status::kInvalidArgument);  // Empty.
        writer.begin_array();
        CHECK(writer.finish().status() == takt::Status::kInvalidArgument);  // Incomplete.
        CHECK(takt::is_ok(writer.status()));                                // ... which does not stick.
        writer.end_array();
        CHECK(writer.finish().value_or(0U) == 3U);  // "[]\n"
    }
    {
        // kMaxDepth levels work, one more does not.
        takt::JsonWriter writer{takt::Span<char>{buffer}, 0U};
        for (std::size_t level{0U}; level < takt::JsonWriter::kMaxDepth; ++level) {
            writer.begin_array();
        }
        CHECK(takt::is_ok(writer.status()));
        writer.begin_array();
        CHECK(writer.status() == takt::Status::kInvalidArgument);
    }
    {
        takt::JsonWriter writer{takt::Span<char>{buffer}, 0U};
        for (std::size_t level{0U}; level < takt::JsonWriter::kMaxDepth; ++level) {
            writer.begin_array();
        }
        for (std::size_t level{0U}; level < takt::JsonWriter::kMaxDepth; ++level) {
            writer.end_array();
        }
        CHECK(writer.finish().value_or(0U) == (2U * takt::JsonWriter::kMaxDepth));
    }
}

TEST_CASE(json_writer_output_reads_back) {
    std::array<char, 512U> buffer{};
    takt::JsonWriter writer{takt::Span<char>{buffer}};
    writer.begin_object();
    writer.key("text");
    writer.string("line\nbreak \"quoted\"");
    writer.key("price");
    writer.number(78'314.01, 8U);
    writer.key("count");
    writer.unsigned_number(42U);
    writer.key("offset");
    writer.signed_number(-7);
    writer.key("flag");
    writer.boolean(true);
    writer.key("none");
    writer.null();
    writer.key("list");
    writer.begin_array(takt::JsonLayout::kInline);
    writer.unsigned_number(1U);
    writer.unsigned_number(2U);
    writer.end_array();
    writer.end_object();
    const takt::Result<std::size_t> size{writer.finish()};
    REQUIRE(size.has_value());

    takt::JsonReader reader{writer.text()};
    takt::StaticString<32U> text{};
    double price{0.0};
    std::uint64_t count{0U};
    std::int64_t offset{0};
    bool flag{false};
    bool none{false};
    std::uint64_t sum{0U};
    const takt::Status status{takt::for_each_member(reader, [&](const takt::Span<const char> name) noexcept {
        takt::Status member{takt::Status::kOk};
        if (takt::equals(name, "text")) {
            member = takt::read_text(reader, text);
        } else if (takt::equals(name, "price")) {
            member = takt::read_double(reader, price);
        } else if (takt::equals(name, "count")) {
            member = takt::read_unsigned(reader, count);
        } else if (takt::equals(name, "offset")) {
            member = takt::read_signed(reader, offset);
        } else if (takt::equals(name, "flag")) {
            member = reader.read_bool(flag);
        } else if (takt::equals(name, "none")) {
            member = reader.read_null();
            none = takt::is_ok(member);
        } else {
            member = takt::for_each_element(reader, [&](const std::size_t /*index*/) noexcept {
                std::uint64_t value{0U};
                const takt::Status element{takt::read_unsigned(reader, value)};
                sum += value;
                return element;
            });
        }
        return member;
    })};
    CHECK(takt::is_ok(status));
    CHECK(takt::is_ok(reader.finish()));
    CHECK(text.view() == "line\nbreak \"quoted\"");
    CHECK(std::fabs(price - 78'314.01) < 1e-9);
    CHECK(count == 42U);
    CHECK(offset == -7);
    CHECK(flag);
    CHECK(none);
    CHECK(sum == 3U);
}
