/// @file json_writer.hpp
/// @brief A writer of JSON text into a caller's buffer: no allocation, no recursion, every error a Status.
///
/// Values are added in document order; objects and arrays are opened and closed explicitly, so nothing
/// recurses. Pretty printing (the default) is meant for files that people read and edit:
///
/// @code
///   std::array<char, 256U> buffer{};
///   takt::JsonWriter writer{takt::Span<char>{buffer}};
///   writer.begin_object();
///   writer.key("name");
///   writer.string("RSI");
///   writer.key("left");
///   writer.begin_object(takt::JsonLayout::kInline);
///   writer.key("period");
///   writer.unsigned_number(14U);
///   writer.end_object();
///   writer.end_object();
///   const takt::Result<std::size_t> size{writer.finish()};
///   // {
///   //   "name": "RSI",
///   //   "left": { "period": 14 }
///   // }
/// @endcode
///
/// Not thread-safe.

#ifndef TAKT_JSON_JSON_WRITER_HPP
#define TAKT_JSON_JSON_WRITER_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

#include "takt/containers/span.hpp"
#include "takt/core/status.hpp"
#include "takt/numeric/decimal.hpp"

namespace takt {

/// How a pretty-printed object or array is laid out.
enum class JsonLayout : std::uint8_t {
    kBlock,   ///< Each member or element on a line of its own, indented.
    kInline,  ///< On one line: { "a": 1, "b": [1, 2] }. The objects and arrays inside it are inline too.
};

/// Writes JSON text into a caller's buffer. Pretty printing puts each member and element of a block
/// container on a line of its own, indented by @p indent spaces per level, and ends the document with
/// a newline; an indent of 0 writes compact text, all on one line without spaces. The first error
/// sticks: later calls do nothing, and status() and finish() report it.
///
/// Strings are written as given (UTF-8 passes through), with '"', '\\' and the control characters
/// escaped; '/' is not.
class JsonWriter final {
public:
    /// Most objects and arrays open at once.
    static constexpr std::size_t kMaxDepth{16U};

    /// Writes into @p out, which must outlive the writer.
    explicit JsonWriter(Span<char> out, std::uint32_t indent = 2U) noexcept;

    void begin_object(JsonLayout layout = JsonLayout::kBlock) noexcept;
    void end_object() noexcept;
    void begin_array(JsonLayout layout = JsonLayout::kBlock) noexcept;
    void end_array() noexcept;

    /// The name of the next member: only inside an object, once before each value.
    void key(std::string_view name) noexcept;

    void string(std::string_view text) noexcept;
    void unsigned_number(std::uint64_t value) noexcept;
    void signed_number(std::int64_t value) noexcept;

    /// @p value rounded to @p decimals digits after the point (at most 12), without the trailing zeros of its
    /// fraction: number(39.930000001, 7) is 39.93, number(-2.5, 3) -2.5, number(100.0, 2) 100, number(-0.0001, 3) 0.
    /// kInvalidArgument for a value that is not finite (JSON has no NaN or infinity), or whose magnitude times
    /// 10^decimals reaches 2^63.
    void number(double value, std::uint32_t decimals) noexcept;

    /// @p value as a JSON number, exactly, without the trailing zeros of its fraction: 100, 0.001, -2.5, 78314.01.
    template <std::uint32_t Decimals>
    void decimal(const Decimal<Decimals> value) noexcept {
        std::array<char, Decimal<Decimals>::kMaxFormattedSize> buffer{};
        // Cannot fail: the buffer holds kMaxFormattedSize characters.
        // NOLINTNEXTLINE(misc-const-correctness): assigned in a branch of if constexpr
        std::size_t size{value.format(Span<char>{buffer}).value_or(0U)};
        if constexpr (Decimals > 0U) {
            // The zeros of the fraction (never the integer part's: the point stops the loop), then the point itself.
            for (std::uint32_t round{0U}; (round < Decimals) && (size > 0U) && (buffer[size - 1U] == '0'); ++round) {
                --size;
            }
            if ((size > 0U) && (buffer[size - 1U] == '.')) {
                --size;
            }
        }
        raw_value(Span<const char>{buffer.data(), size});
    }

    void boolean(bool value) noexcept;
    void null() noexcept;

    /// kOk, or the first error: kOutOfRange when the buffer is full; kInvalidArgument for a call out of
    /// place (a value without its key inside an object, a key outside an object or twice in a row, an
    /// end that does not match the open container, more than kMaxDepth levels, a second top-level value).
    [[nodiscard]] Status status() const noexcept {
        return status_;
    }

    /// After the top-level value is complete (every container closed): pretty printing adds the final
    /// newline (once, however often finish() is called).
    /// @return the number of characters written; the error of status(); kInvalidArgument if the
    ///         document is incomplete (nothing is changed then).
    [[nodiscard]] Result<std::size_t> finish() noexcept;

    /// The text written so far.
    [[nodiscard]] Span<const char> text() const noexcept {
        return Span<const char>{out_.data(), size_};
    }

private:
    enum class Container : std::uint8_t {
        kObject,
        kArray,
    };

    /// An open object or array.
    struct Frame final {
        Container container{Container::kObject};
        bool inline_layout{false};
        bool has_items{false};    ///< A member or element was written.
        bool key_pending{false};  ///< Objects: a key waits for its value.
    };

    /// Writes @p text, or nothing and kOutOfRange if it does not fit.
    void put(std::string_view text) noexcept;
    void put(char character) noexcept;
    /// A newline and the indentation of @p depth levels.
    void new_line(std::size_t depth) noexcept;
    /// Where a value goes: checks that it may come now and writes the separator before an element.
    /// @return true if the value may be written.
    [[nodiscard]] bool begin_value() noexcept;
    /// After a scalar value.
    void end_value() noexcept;
    /// The separator before a member or element of @p frame.
    void separate(const Frame& frame) noexcept;
    void begin_container(Container container, JsonLayout layout) noexcept;
    void end_container(Container container) noexcept;
    /// A string with its escape sequences, between quotes.
    void quoted(std::string_view text) noexcept;
    /// A number already formatted.
    void raw_value(Span<const char> text) noexcept;
    void fail(Status status) noexcept;

    Span<char> out_;
    std::size_t size_{0U};
    std::uint32_t indent_;
    Status status_{Status::kOk};
    std::array<Frame, kMaxDepth> frames_{};
    std::size_t depth_{0U};
    bool complete_{false};  ///< The top-level value is written.
    bool finished_{false};  ///< finish() wrote the final newline.
};

}  // namespace takt

#endif  // TAKT_JSON_JSON_WRITER_HPP
