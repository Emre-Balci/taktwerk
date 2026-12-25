#include "takt/json/json_reader.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string_view>

#include "takt/numeric/integer.hpp"
#include "takt/numeric/number_text.hpp"
#include "takt/protocol/text.hpp"

namespace takt {

namespace {

/// The white space JSON allows between tokens.
constexpr std::string_view kJsonSpaces{" \t\n\r"};

/// The characters after a backslash that form a two-character escape sequence, and the characters
/// they stand for, at the same positions. \\uXXXX is handled apart.
constexpr std::string_view kEscapeNames{"\"\\/bfnrt"};
constexpr std::string_view kEscapeValues{"\"\\/\b\f\n\r\t"};

/// Characters of a \\uXXXX escape sequence.
constexpr std::size_t kUnicodeEscapeLength{6U};

// The UTF-16 surrogates of \\uXXXX: a high one (D800 to DBFF) and a low one (DC00 to DFFF) stand together for
// a character beyond U+FFFF.
constexpr std::uint32_t kHighSurrogate{0xD800U};
constexpr std::uint32_t kLowSurrogate{0xDC00U};
constexpr std::uint32_t kSurrogateEnd{0xE000U};
constexpr std::uint32_t kSupplementary{0x10000U};

/// |INT64_MIN|, the largest magnitude of a std::int64_t.
constexpr std::uint64_t kMaxSignedMagnitude{std::uint64_t{1U} << 63U};

}  // namespace

void JsonReader::skip_space() noexcept {
    while ((position_ < text_.size()) && (kJsonSpaces.find(text_[position_]) != std::string_view::npos)) {
        ++position_;
    }
}

JsonType JsonReader::peek() noexcept {
    skip_space();
    JsonType type{JsonType::kEnd};
    if (position_ < text_.size()) {
        const char character{text_[position_]};
        if (character == '{') {
            type = JsonType::kObject;
        } else if (character == '[') {
            type = JsonType::kArray;
        } else if (character == '"') {
            type = JsonType::kString;
        } else if ((character == '-') || is_decimal_digit(character)) {
            type = JsonType::kNumber;
        } else if ((character == 't') || (character == 'f')) {
            type = JsonType::kBool;
        } else if (character == 'n') {
            type = JsonType::kNull;
        } else {
            type = JsonType::kInvalid;
        }
    }
    return type;
}

bool JsonReader::take(const char character) noexcept {
    const bool taken{(position_ < text_.size()) && (text_[position_] == character)};
    if (taken) {
        ++position_;
    }
    return taken;
}

Status JsonReader::expect(const char character) noexcept {
    skip_space();
    return take(character) ? Status::kOk : Status::kInvalidArgument;
}

bool JsonReader::consume_if(const char character) noexcept {
    skip_space();
    return take(character);
}

Status JsonReader::skip_escape() noexcept {
    // At a backslash: two characters, or six for \uXXXX.
    Status status{Status::kInvalidArgument};
    if ((position_ + 1U) < text_.size()) {
        const char name{text_[position_ + 1U]};
        if (kEscapeNames.find(name) != std::string_view::npos) {
            position_ += 2U;
            status = Status::kOk;
        } else if ((name == 'u') && text_.in_bounds(position_, kUnicodeEscapeLength)) {
            bool hex{true};
            for (std::size_t index{2U}; index < kUnicodeEscapeLength; ++index) {
                hex = hex && is_hex_digit(text_[position_ + index]);
            }
            if (hex) {
                position_ += kUnicodeEscapeLength;
                status = Status::kOk;
            }
        } else {
            // Not an escape sequence of JSON: keep kInvalidArgument.
        }
    }
    return status;
}

Status JsonReader::read_string(Span<const char>& raw) noexcept {
    Status status{expect('"')};
    const std::size_t start{position_};
    bool closed{false};
    while (is_ok(status) && (!closed) && (position_ < text_.size())) {
        const char character{text_[position_]};
        if (character == '"') {
            raw = text_.subspan(start, position_ - start);
            ++position_;
            closed = true;
        } else if (character == '\\') {
            status = skip_escape();
        } else {
            ++position_;
        }
    }
    return (is_ok(status) && (!closed)) ? Status::kInvalidArgument : status;
}

std::size_t JsonReader::skip_digits() noexcept {
    std::size_t count{0U};
    while ((position_ < text_.size()) && is_decimal_digit(text_[position_])) {
        ++position_;
        ++count;
    }
    return count;
}

Status JsonReader::read_number(Span<const char>& text) noexcept {
    skip_space();
    const std::size_t start{position_};
    static_cast<void>(take('-'));  // The sign is optional.
    // The integer part is 0 or starts with another digit; a fraction and an exponent have digits.
    bool valid{take('0') || (skip_digits() > 0U)};
    if (valid && take('.')) {
        valid = skip_digits() > 0U;
    }
    if (valid && (take('e') || take('E'))) {
        if (!take('+')) {
            static_cast<void>(take('-'));  // The sign is optional.
        }
        valid = skip_digits() > 0U;
    }
    if (valid) {
        text = text_.subspan(start, position_ - start);
    }
    return valid ? Status::kOk : Status::kInvalidArgument;
}

bool JsonReader::read_literal(const std::string_view literal) noexcept {
    const bool matches{starts_with(text_.subspan(position_), literal)};
    if (matches) {
        position_ += literal.size();
    }
    return matches;
}

Status JsonReader::read_bool(bool& value) noexcept {
    skip_space();
    Status status{Status::kOk};
    if (read_literal("true")) {
        value = true;
    } else if (read_literal("false")) {
        value = false;
    } else {
        status = Status::kInvalidArgument;
    }
    return status;
}

Status JsonReader::read_null() noexcept {
    skip_space();
    return read_literal("null") ? Status::kOk : Status::kInvalidArgument;
}

Status JsonReader::read_name() noexcept {
    Span<const char> name{};
    Status status{read_string(name)};
    if (is_ok(status)) {
        status = expect(':');
    }
    return status;
}

Status JsonReader::skip_scalar(const JsonType type) noexcept {
    Status status{Status::kInvalidArgument};
    Span<const char> text{};
    bool flag{false};
    switch (type) {
        case JsonType::kString:
            status = read_string(text);
            break;
        case JsonType::kNumber:
            status = read_number(text);
            break;
        case JsonType::kBool:
            status = read_bool(flag);
            break;
        case JsonType::kNull:
            status = read_null();
            break;
        case JsonType::kObject:
        case JsonType::kArray:
        case JsonType::kEnd:
        case JsonType::kInvalid:
            // Not a scalar: keep kInvalidArgument.
            break;
    }
    return status;
}

// NOLINTNEXTLINE(readability-function-cognitive-complexity): a state machine; splitting it would hide the grammar
Status JsonReader::skip_value() noexcept {
    // An explicit stack instead of recursion: bit d of `objects` tells whether the container at depth
    // d is an object (1) or an array (0).
    std::uint64_t objects{0U};
    std::size_t depth{0U};
    bool expect_value{true};
    bool done{false};
    Status status{Status::kOk};
    // Each round but the last consumes at least one character.
    for (std::size_t round{0U}; (!done) && is_ok(status) && (round <= text_.size()); ++round) {
        if (expect_value) {
            const JsonType type{peek()};
            if ((type == JsonType::kObject) || (type == JsonType::kArray)) {
                const bool object{type == JsonType::kObject};
                if (depth >= kMaxDepth) {
                    status = Status::kOutOfRange;
                } else {
                    ++position_;  // The '{' or '['.
                    const std::uint64_t bit{std::uint64_t{1U} << depth};
                    objects = object ? (objects | bit) : (objects & (~bit));
                    ++depth;
                    if (consume_if(object ? '}' : ']')) {
                        --depth;  // Empty: a complete value.
                        expect_value = false;
                    } else if (object) {
                        status = read_name();
                    } else {
                        // The first element follows.
                    }
                }
            } else {
                status = skip_scalar(type);
                expect_value = false;
            }
        } else if (depth == 0U) {
            done = true;
        } else {
            const bool object{((objects >> (depth - 1U)) & 1U) != 0U};
            if (consume_if(',')) {
                if (object) {
                    status = read_name();
                }
                expect_value = true;
            } else if (consume_if(object ? '}' : ']')) {
                --depth;  // The container is a complete value.
            } else {
                status = Status::kInvalidArgument;
            }
        }
    }
    return (is_ok(status) && (!done)) ? Status::kInvalidArgument : status;
}

Status JsonReader::finish() noexcept {
    skip_space();
    return (position_ == text_.size()) ? Status::kOk : Status::kInvalidArgument;
}

Status read_unsigned(JsonReader& reader, std::uint64_t& value) noexcept {
    Span<const char> text{};
    Status status{reader.read_number(text)};
    if (is_ok(status)) {
        const Result<std::uint64_t> parsed{parse_unsigned<std::uint64_t>(text)};
        status = parsed.status();
        if (parsed.has_value()) {
            value = parsed.value();
        }
    }
    return status;
}

Status read_unsigned32(JsonReader& reader, std::uint32_t& value) noexcept {
    std::uint64_t wide{0U};
    Status status{read_unsigned(reader, wide)};
    if (is_ok(status)) {
        const Result<std::uint32_t> narrow{checked_narrow<std::uint32_t>(wide)};
        status = narrow.status();
        if (narrow.has_value()) {
            value = narrow.value();
        }
    }
    return status;
}

Status read_signed(JsonReader& reader, std::int64_t& value) noexcept {
    Span<const char> text{};
    Status status{reader.read_number(text)};
    if (is_ok(status)) {
        const bool negative{text[0U] == '-'};  // read_number() never returns an empty number.
        const Result<std::uint64_t> magnitude{parse_unsigned<std::uint64_t>(negative ? text.subspan(1U) : text)};
        status = magnitude.status();
        if (!magnitude.has_value()) {
            // A fraction, an exponent (kInvalidArgument) or too many digits (kOverflow).
        } else if (magnitude.value() < kMaxSignedMagnitude) {
            const std::int64_t positive{static_cast<std::int64_t>(magnitude.value())};
            value = negative ? -positive : positive;
        } else if (negative && (magnitude.value() == kMaxSignedMagnitude)) {
            value = std::numeric_limits<std::int64_t>::min();
        } else {
            status = Status::kOverflow;
        }
    }
    return status;
}

namespace {

/// The code unit of the \\uXXXX sequence at @p index of @p raw (its backslash). @return false if there is none.
bool unicode_escape(const Span<const char> raw, const std::size_t index, std::uint32_t& code) noexcept {
    bool valid{(index < raw.size()) && ((raw.size() - index) >= kUnicodeEscapeLength) && (raw[index] == '\\') &&
               (raw[index + 1U] == 'u')};
    code = 0U;
    for (std::size_t digit{2U}; valid && (digit < kUnicodeEscapeLength); ++digit) {
        const Result<std::uint8_t> value{hex_digit_value(raw[index + digit])};
        valid = value.has_value();
        code = (code << 4U) | value.value_or(0U);
    }
    return valid;
}

/// Writes @p character at @p written of @p out. @return kOk, or kOutOfRange if it is full.
Status put(const Span<char> out, std::size_t& written, const char character) noexcept {
    const bool fits{written < out.size()};
    if (fits) {
        out[written] = character;
        ++written;
    }
    return fits ? Status::kOk : Status::kOutOfRange;
}

/// Writes the UTF-8 bytes of the code point @p code at @p written of @p out, all or none.
/// @return kOk, or kOutOfRange if they do not fit.
Status put_utf8(const Span<char> out, std::size_t& written, const std::uint32_t code) noexcept {
    std::array<std::uint8_t, 4U> bytes{};
    std::size_t count{4U};
    if (code < 0x80U) {
        bytes[0U] = static_cast<std::uint8_t>(code);
        count = 1U;
    } else if (code < 0x800U) {
        bytes[0U] = static_cast<std::uint8_t>(0xC0U | (code >> 6U));
        bytes[1U] = static_cast<std::uint8_t>(0x80U | (code & 0x3FU));
        count = 2U;
    } else if (code < kSupplementary) {
        bytes[0U] = static_cast<std::uint8_t>(0xE0U | (code >> 12U));
        bytes[1U] = static_cast<std::uint8_t>(0x80U | ((code >> 6U) & 0x3FU));
        bytes[2U] = static_cast<std::uint8_t>(0x80U | (code & 0x3FU));
        count = 3U;
    } else {
        bytes[0U] = static_cast<std::uint8_t>(0xF0U | (code >> 18U));
        bytes[1U] = static_cast<std::uint8_t>(0x80U | ((code >> 12U) & 0x3FU));
        bytes[2U] = static_cast<std::uint8_t>(0x80U | ((code >> 6U) & 0x3FU));
        bytes[3U] = static_cast<std::uint8_t>(0x80U | (code & 0x3FU));
    }
    const bool fits{count <= (out.size() - written)};
    if (fits) {
        // The bytes are numbers, not characters: they are stored through a pointer to unsigned char, which may
        // access the bytes of any object (exception to MISRA C++:2023 Rule 8.2.5).
        std::uint8_t* const target{reinterpret_cast<std::uint8_t*>(out.data())};
        for (std::size_t index{0U}; index < count; ++index) {
            target[written + index] = bytes[index];
        }
        written += count;
    }
    return fits ? Status::kOk : Status::kOutOfRange;
}

}  // namespace

// NOLINTNEXTLINE(readability-function-cognitive-complexity): a state machine; splitting it would hide the grammar
Result<std::size_t> unescape(const Span<const char> raw, const Span<char> out) noexcept {
    std::size_t written{0U};
    std::size_t index{0U};
    Status status{Status::kOk};
    while (is_ok(status) && (index < raw.size())) {
        const bool escaped{(raw[index] == '\\') && ((index + 1U) < raw.size())};
        const std::size_t named{escaped ? kEscapeNames.find(raw[index + 1U]) : std::string_view::npos};
        std::size_t consumed{1U};
        if (named != std::string_view::npos) {
            status = put(out, written, kEscapeValues[named]);
            consumed = 2U;
        } else if (escaped && (raw[index + 1U] == 'u')) {
            std::uint32_t code{0U};
            std::uint32_t low{0U};
            consumed = kUnicodeEscapeLength;
            if (!unicode_escape(raw, index, code)) {
                status = Status::kInvalidArgument;
            } else if ((code >= kHighSurrogate) && (code < kLowSurrogate)) {
                // A high surrogate: a low one must follow, and the two make one character.
                const bool paired{unicode_escape(raw, index + kUnicodeEscapeLength, low) && (low >= kLowSurrogate) &&
                                  (low < kSurrogateEnd)};
                code = kSupplementary + ((code - kHighSurrogate) << 10U) + (low - kLowSurrogate);
                consumed = 2U * kUnicodeEscapeLength;
                status = paired ? Status::kOk : Status::kInvalidArgument;
            } else if (((code >= kLowSurrogate) && (code < kSurrogateEnd)) || (code == 0U)) {
                // A low surrogate alone; or NUL, which would cut the text short as a C string.
                status = Status::kInvalidArgument;
            } else {
                // A character of the basic plane.
            }
            if (is_ok(status)) {
                status = put_utf8(out, written, code);
            }
        } else {
            status = put(out, written, raw[index]);
        }
        index += consumed;
    }
    return is_ok(status) ? Result<std::size_t>::success(written) : Result<std::size_t>::failure(status);
}

Status read_double(JsonReader& reader, double& value) noexcept {
    Span<const char> text{};
    Status status{reader.read_number(text)};
    if (is_ok(status)) {
        status = parse_number(text, value);  // The grammar of a JSON number is one it reads.
    }
    return status;
}

}  // namespace takt
