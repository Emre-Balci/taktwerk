/// @file json_reader.hpp
/// @brief A pull reader of JSON text in a caller's buffer: no allocation, no recursion, every loop
///        bounded by the length of the text.
///
/// The services' responses have a known shape, so they are read as that shape: the parser of a
/// response asks for an object, visits its members by name, reads the values it needs and skips the
/// others. Text is never copied: strings and numbers are returned as views into the buffer.
///
/// @code
///   takt::JsonReader reader{body};
///   takt::Status status{takt::for_each_member(reader, [&](const takt::Span<const char> name) noexcept {
///       takt::Status member{takt::Status::kOk};
///       if (takt::equals(name, "lat")) {
///           member = takt::read_double(reader, point.lat_deg);
///       } else {
///           member = reader.skip_value();
///       }
///       return member;
///   })};
///   if (takt::is_ok(status)) {
///       status = reader.finish();  // Nothing may follow the value.
///   }
/// @endcode
///
/// Text outside the grammar of RFC 8259 is rejected with kInvalidArgument, except that control
/// characters inside strings are accepted. After an error, the position of the reader is unspecified:
/// stop reading. Not thread-safe.

#ifndef TAKT_JSON_JSON_READER_HPP
#define TAKT_JSON_JSON_READER_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <type_traits>

#include "takt/containers/span.hpp"
#include "takt/containers/static_string.hpp"
#include "takt/core/status.hpp"
#include "takt/numeric/decimal.hpp"

namespace takt {

/// The kind of the next value.
enum class JsonType : std::uint8_t {
    kObject,
    kArray,
    kString,
    kNumber,
    kBool,
    kNull,
    kEnd,      ///< Only white space is left.
    kInvalid,  ///< A character that cannot start a value.
};

class JsonReader final {
public:
    /// Most objects and arrays nested in a value that skip_value() accepts.
    static constexpr std::size_t kMaxDepth{64U};

    /// Reads @p text, which must outlive the reader and the views it returns.
    explicit JsonReader(const Span<const char> text) noexcept : text_{text} {}

    /// The kind of the next value, after white space; consumes nothing else.
    [[nodiscard]] JsonType peek() noexcept;

    /// Consumes @p character, the next one after white space.
    /// @return kOk, or kInvalidArgument (nothing is consumed) if another character, or none, comes.
    [[nodiscard]] Status expect(char character) noexcept;

    /// Consumes @p character if it is the next one after white space. @return true if it was.
    [[nodiscard]] bool consume_if(char character) noexcept;

    /// Reads a string. @p raw receives its characters between the quotes, with escape sequences as
    /// they are (see read_text()). @return kOk or kInvalidArgument.
    [[nodiscard]] Status read_string(Span<const char>& raw) noexcept;

    /// Reads a number. @p text receives it as written, e.g. "-12.5e3". @return kOk or kInvalidArgument.
    [[nodiscard]] Status read_number(Span<const char>& text) noexcept;

    /// Reads true or false. @return kOk or kInvalidArgument.
    [[nodiscard]] Status read_bool(bool& value) noexcept;

    /// Reads null. @return kOk or kInvalidArgument.
    [[nodiscard]] Status read_null() noexcept;

    /// Skips the next value, objects and arrays included, checking its syntax.
    /// @return kOk; kInvalidArgument for malformed text; kOutOfRange if it nests deeper than kMaxDepth.
    [[nodiscard]] Status skip_value() noexcept;

    /// After the top-level value. @return kOk if only white space is left, kInvalidArgument otherwise.
    [[nodiscard]] Status finish() noexcept;

    /// Characters consumed so far.
    [[nodiscard]] std::size_t position() const noexcept {
        return position_;
    }

    /// Length of the whole text.
    [[nodiscard]] std::size_t size() const noexcept {
        return text_.size();
    }

private:
    void skip_space() noexcept;
    /// Consumes @p character if it is the next one, without skipping white space.
    [[nodiscard]] bool take(char character) noexcept;
    /// An escape sequence of a string, at its backslash.
    [[nodiscard]] Status skip_escape() noexcept;
    [[nodiscard]] bool read_literal(std::string_view literal) noexcept;
    [[nodiscard]] std::size_t skip_digits() noexcept;
    /// A member name and its ':'.
    [[nodiscard]] Status read_name() noexcept;
    /// A string, number, true, false or null.
    [[nodiscard]] Status skip_scalar(JsonType type) noexcept;

    Span<const char> text_;
    std::size_t position_{0U};
};

/// Reads the object that comes next: calls @p visit(name) for each member, in order, after its ':'.
/// @p visit reads or skips the member's value and returns a Status; the first error ends the
/// object. Takes at most reader.size() rounds, since each member consumes characters.
/// @return kOk, the error of @p visit, or an error of the reader.
template <typename Visit>
// NOLINTNEXTLINE(cppcoreguidelines-missing-std-forward): called as an lvalue, never forwarded
[[nodiscard]] Status for_each_member(JsonReader& reader, Visit&& visit) noexcept {
    static_assert(std::is_same_v<decltype(visit(Span<const char>{})), Status>, "visit(name) must return Status");
    Status status{reader.expect('{')};
    bool more{is_ok(status) && (!reader.consume_if('}'))};
    for (std::size_t round{0U}; more && (round < reader.size()); ++round) {
        Span<const char> name{};
        status = reader.read_string(name);
        if (is_ok(status)) {
            status = reader.expect(':');
        }
        if (is_ok(status)) {
            status = visit(name);
        }
        if (!is_ok(status)) {
            more = false;
        } else if (!reader.consume_if(',')) {
            status = reader.expect('}');
            more = false;
        } else {
            // Another member follows.
        }
    }
    return more ? Status::kInvalidArgument : status;
}

/// Reads the array that comes next: calls @p visit(index) for each element, in order. @p visit reads
/// or skips the element and returns a Status; the first error ends the array. Takes at most
/// reader.size() rounds.
/// @return kOk, the error of @p visit, or an error of the reader.
template <typename Visit>
// NOLINTNEXTLINE(cppcoreguidelines-missing-std-forward): called as an lvalue, never forwarded
[[nodiscard]] Status for_each_element(JsonReader& reader, Visit&& visit) noexcept {
    static_assert(std::is_same_v<decltype(visit(std::size_t{0U})), Status>, "visit(index) must return Status");
    Status status{reader.expect('[')};
    bool more{is_ok(status) && (!reader.consume_if(']'))};
    for (std::size_t index{0U}; more && (index < reader.size()); ++index) {
        status = visit(index);
        if (!is_ok(status)) {
            more = false;
        } else if (!reader.consume_if(',')) {
            status = reader.expect(']');
            more = false;
        } else {
            // Another element follows.
        }
    }
    return more ? Status::kInvalidArgument : status;
}

/// Reads a number that is a non-negative integer, e.g. a time or an id.
/// @return kOk; kInvalidArgument if the value is not such a number; kOverflow above UINT64_MAX.
[[nodiscard]] Status read_unsigned(JsonReader& reader, std::uint64_t& value) noexcept;

/// Reads a number that is an integer, e.g. an error code. @return kOk, kInvalidArgument or kOverflow.
[[nodiscard]] Status read_signed(JsonReader& reader, std::int64_t& value) noexcept;

/// Reads a number that is a non-negative integer of at most 32 bits. @return kOk, kInvalidArgument or kOverflow.
[[nodiscard]] Status read_unsigned32(JsonReader& reader, std::uint32_t& value) noexcept;

/// Writes the characters of the raw string @p raw (see JsonReader::read_string()) to @p out with the
/// escape sequences \\" \\\\ \\/ \\b \\f \\n \\r \\t decoded, and \\uXXXX decoded into the UTF-8 bytes of its
/// character (a surrogate pair, \\uD83D\\uDE00, into one character of four bytes).
/// @return the number of bytes written; kOutOfRange if @p out is too small; kInvalidArgument for a lone
///         surrogate, \\u0000 (which would cut the text short as a C string), or a \\u without four hex
///         digits (@p raw cut inside an escape).
[[nodiscard]] Result<std::size_t> unescape(Span<const char> raw, Span<char> out) noexcept;

/// Reads a string into @p text, decoded by unescape().
/// @return kOk; kInvalidArgument; kOutOfRange if it does not fit (@p text is then unchanged).
template <std::size_t Capacity>
[[nodiscard]] Status read_text(JsonReader& reader, StaticString<Capacity>& text) noexcept {
    Span<const char> raw{};
    Status status{reader.read_string(raw)};
    if (is_ok(status)) {
        std::array<char, Capacity> decoded{};
        const Result<std::size_t> size{unescape(raw, Span<char>{decoded})};
        status = size.status();
        if (size.has_value()) {
            // It fits: decoded has the same capacity.
            static_cast<void>(text.assign(std::string_view{decoded.data(), size.value()}));
        }
    }
    return status;
}

/// Reads a decimal written as a string ("78314.01000000"), as some services send prices and quantities, or as a
/// number, into @p value, exactly. The text must be exact at Decimals digits (see Decimal::parse()).
/// @return kOk; kInvalidArgument for text that is not such a decimal or has more fraction digits than Decimals;
///         kOverflow if it is out of range.
template <std::uint32_t Decimals>
[[nodiscard]] Status read_decimal(JsonReader& reader, Decimal<Decimals>& value) noexcept {
    Span<const char> text{};
    Status status{(reader.peek() == JsonType::kString) ? reader.read_string(text) : reader.read_number(text)};
    if (is_ok(status)) {
        const Result<Decimal<Decimals>> parsed{Decimal<Decimals>::parse(text)};
        status = parsed.status();
        if (parsed.has_value()) {
            value = parsed.value();
        }
    }
    return status;
}

/// Reads a number as a double (the nearest, by std::strtod in the "C" locale, which this library never changes).
/// @return kOk; kInvalidArgument if the value is not a number; kOutOfRange if it is too large for a double (1e400).
[[nodiscard]] Status read_double(JsonReader& reader, double& value) noexcept;

}  // namespace takt

#endif  // TAKT_JSON_JSON_READER_HPP
