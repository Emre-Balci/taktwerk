#include "takt/json/json_writer.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

#include "takt/numeric/number_text.hpp"
#include "takt/protocol/text.hpp"

namespace takt {

namespace {

// Characters are only compared for equality (std::string_view::find()) and digits come from a table
// indexed by their value, so the numerical value of a character is never used (MISRA C++:2023 Rule 7.0.3).

/// The characters written as a backslash and a letter, and those letters, at the same positions.
constexpr std::string_view kNamedCharacters{"\"\\\b\f\n\r\t"};
constexpr std::string_view kEscapeLetters{"\"\\bfnrt"};

/// The other control characters, written as \\u00XX, and their codes, at the same positions.
constexpr std::size_t kControlCount{27U};
constexpr std::string_view kControlCharacters{
    "\x00\x01\x02\x03\x04\x05\x06\x07\x0B\x0E\x0F\x10\x11\x12\x13\x14\x15\x16\x17\x18\x19\x1A\x1B\x1C\x1D\x1E\x1F",
    kControlCount};
constexpr std::array<std::uint32_t, kControlCount> kControlCodes{
    {0x00U, 0x01U, 0x02U, 0x03U, 0x04U, 0x05U, 0x06U, 0x07U, 0x0BU, 0x0EU, 0x0FU, 0x10U, 0x11U, 0x12U,
     0x13U, 0x14U, 0x15U, 0x16U, 0x17U, 0x18U, 0x19U, 0x1AU, 0x1BU, 0x1CU, 0x1DU, 0x1EU, 0x1FU}};

/// Hexadecimal digits, indexed by their value.
constexpr std::string_view kHexDigits{"0123456789abcdef"};

/// Most characters of a std::int64_t: a sign and 19 digits (20 for a std::uint64_t).
constexpr std::size_t kMaxNumberLength{21U};

}  // namespace

JsonWriter::JsonWriter(const Span<char> out, const std::uint32_t indent) noexcept : out_{out}, indent_{indent} {}

void JsonWriter::fail(const Status status) noexcept {
    if (is_ok(status_)) {
        status_ = status;
    }
}

void JsonWriter::put(const std::string_view text) noexcept {
    if (is_ok(status_)) {
        if (text.size() > (out_.size() - size_)) {
            fail(Status::kOutOfRange);
        } else {
            for (const char character : text) {
                out_[size_] = character;
                ++size_;
            }
        }
    }
}

void JsonWriter::put(const char character) noexcept {
    put(std::string_view{&character, 1U});
}

void JsonWriter::new_line(const std::size_t depth) noexcept {
    put('\n');
    const std::size_t spaces{depth * static_cast<std::size_t>(indent_)};
    for (std::size_t index{0U}; is_ok(status_) && (index < spaces); ++index) {
        put(' ');
    }
}

void JsonWriter::separate(const Frame& frame) noexcept {
    if (frame.has_items) {
        put(',');
    }
    if (indent_ > 0U) {
        if (!frame.inline_layout) {
            new_line(depth_);
        } else if ((frame.container == Container::kObject) || frame.has_items) {
            put(' ');  // { "a": 1, "b": 2 } and [1, 2].
        } else {
            // The first element of an inline array follows its '['.
        }
    }
}

bool JsonWriter::begin_value() noexcept {
    bool allowed{is_ok(status_)};
    if (allowed) {
        if (depth_ == 0U) {
            allowed = !complete_;
        } else {
            Frame& frame{frames_[depth_ - 1U]};
            if (frame.container == Container::kObject) {
                allowed = frame.key_pending;  // key() wrote the separator.
                frame.key_pending = false;
            } else {
                separate(frame);
                frame.has_items = true;
            }
        }
        if (!allowed) {
            fail(Status::kInvalidArgument);
        }
    }
    return allowed && is_ok(status_);
}

void JsonWriter::end_value() noexcept {
    if (depth_ == 0U) {
        complete_ = true;
    }
}

void JsonWriter::begin_container(const Container container, const JsonLayout layout) noexcept {
    if (depth_ >= kMaxDepth) {
        fail(Status::kInvalidArgument);
    } else if (begin_value()) {
        const bool parent_inline{(depth_ > 0U) && frames_[depth_ - 1U].inline_layout};
        put((container == Container::kObject) ? '{' : '[');
        frames_[depth_] = Frame{container, parent_inline || (layout == JsonLayout::kInline), false, false};
        ++depth_;
    } else {
        // begin_value() recorded the error.
    }
}

void JsonWriter::end_container(const Container container) noexcept {
    if (is_ok(status_)) {
        const bool matches{(depth_ > 0U) && (frames_[depth_ - 1U].container == container) &&
                           (!frames_[depth_ - 1U].key_pending)};
        if (!matches) {
            fail(Status::kInvalidArgument);
        } else {
            const Frame frame{frames_[depth_ - 1U]};
            --depth_;
            if (frame.has_items && (indent_ > 0U)) {
                if (!frame.inline_layout) {
                    new_line(depth_);
                } else if (container == Container::kObject) {
                    put(' ');
                } else {
                    // ']' follows the last element.
                }
            }
            put((container == Container::kObject) ? '}' : ']');
            end_value();
        }
    }
}

void JsonWriter::begin_object(const JsonLayout layout) noexcept {
    begin_container(Container::kObject, layout);
}

void JsonWriter::end_object() noexcept {
    end_container(Container::kObject);
}

void JsonWriter::begin_array(const JsonLayout layout) noexcept {
    begin_container(Container::kArray, layout);
}

void JsonWriter::end_array() noexcept {
    end_container(Container::kArray);
}

void JsonWriter::key(const std::string_view name) noexcept {
    if (is_ok(status_)) {
        const bool allowed{(depth_ > 0U) && (frames_[depth_ - 1U].container == Container::kObject) &&
                           (!frames_[depth_ - 1U].key_pending)};
        if (!allowed) {
            fail(Status::kInvalidArgument);
        } else {
            Frame& frame{frames_[depth_ - 1U]};
            separate(frame);
            frame.has_items = true;
            quoted(name);
            put((indent_ > 0U) ? std::string_view{": "} : std::string_view{":"});
            frame.key_pending = true;
        }
    }
}

void JsonWriter::quoted(const std::string_view text) noexcept {
    put('"');
    for (std::size_t index{0U}; is_ok(status_) && (index < text.size()); ++index) {
        const char character{text[index]};
        const std::size_t named{kNamedCharacters.find(character)};
        const std::size_t control{(named == std::string_view::npos) ? kControlCharacters.find(character)
                                                                    : std::string_view::npos};
        if (named != std::string_view::npos) {
            const std::array<char, 2U> escape{{'\\', kEscapeLetters[named]}};
            put(std::string_view{escape.data(), escape.size()});
        } else if (control != std::string_view::npos) {
            const std::uint32_t code{kControlCodes[control]};
            const std::array<char, 6U> escape{{'\\', 'u', '0', '0', kHexDigits[code / 16U], kHexDigits[code % 16U]}};
            put(std::string_view{escape.data(), escape.size()});
        } else {
            put(character);
        }
    }
    put('"');
}

void JsonWriter::raw_value(const Span<const char> text) noexcept {
    if (begin_value()) {
        put(std::string_view{text.data(), text.size()});
        end_value();
    }
}

void JsonWriter::string(const std::string_view text) noexcept {
    if (begin_value()) {
        quoted(text);
        end_value();
    }
}

void JsonWriter::unsigned_number(const std::uint64_t value) noexcept {
    std::array<char, kMaxNumberLength> digits{};
    // Cannot fail: 20 digits at most.
    const std::size_t length{format_unsigned(value, Span<char>{digits}).value_or(0U)};
    raw_value(Span<const char>{digits.data(), length});
}

void JsonWriter::signed_number(const std::int64_t value) noexcept {
    std::array<char, kMaxNumberLength> digits{};
    const bool negative{value < 0};
    // The magnitude in unsigned arithmetic, which is defined for INT64_MIN too.
    const std::uint64_t magnitude{negative ? (std::uint64_t{0U} - static_cast<std::uint64_t>(value))
                                           : static_cast<std::uint64_t>(value)};
    const std::size_t offset{negative ? 1U : 0U};
    digits[0U] = '-';
    const std::size_t length{format_unsigned(magnitude, Span<char>{digits}.subspan(offset)).value_or(0U)};
    raw_value(Span<const char>{digits.data(), offset + length});
}

void JsonWriter::number(const double value, const std::uint32_t decimals) noexcept {
    NumberText text{};
    if (format_fixed(value, decimals, text)) {
        raw_value(text.text());
    } else {
        fail(Status::kInvalidArgument);
    }
}

void JsonWriter::boolean(const bool value) noexcept {
    const std::string_view text{value ? "true" : "false"};
    raw_value(Span<const char>{text.data(), text.size()});
}

void JsonWriter::null() noexcept {
    const std::string_view text{"null"};
    raw_value(Span<const char>{text.data(), text.size()});
}

Result<std::size_t> JsonWriter::finish() noexcept {
    Result<std::size_t> result{Result<std::size_t>::failure(Status::kInvalidArgument)};
    if (!is_ok(status_)) {
        result = Result<std::size_t>::failure(status_);
    } else if (complete_ && (depth_ == 0U)) {
        if ((!finished_) && (indent_ > 0U)) {
            put('\n');
        }
        finished_ = is_ok(status_);
        result = finished_ ? Result<std::size_t>::success(size_) : Result<std::size_t>::failure(status_);
    } else {
        // Incomplete: an open container, or no value at all.
    }
    return result;
}

}  // namespace takt
