#include <array>
#include <cstddef>
#include <cstdint>

#include "takt/containers/span.hpp"
#include "takt/json/json_reader.hpp"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size);

namespace {

takt::Span<const char> text_of(const std::uint8_t* const data, const std::size_t size) noexcept {
    const char* const text{(data != nullptr) ? reinterpret_cast<const char*>(data) : ""};
    return takt::Span<const char>{text, size};
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    const takt::Span<const char> text{text_of(data, size)};

    takt::JsonReader skipper{text};
    (void)skipper.skip_value();
    (void)skipper.finish();

    takt::JsonReader object_reader{text};
    (void)takt::for_each_member(
        object_reader, [&object_reader](const takt::Span<const char>) noexcept { return object_reader.skip_value(); });

    takt::JsonReader array_reader{text};
    (void)takt::for_each_element(array_reader,
                                 [&array_reader](const std::size_t) noexcept { return array_reader.skip_value(); });

    takt::JsonReader string_reader{text};
    takt::Span<const char> raw{};
    (void)string_reader.read_string(raw);
    std::array<char, 256U> decoded{};
    (void)takt::unescape(raw, takt::Span<char>{decoded});
    takt::JsonReader text_reader{text};
    takt::StaticString<64U> word{};
    (void)takt::read_text(text_reader, word);

    takt::JsonReader number_reader{text};
    takt::Span<const char> number{};
    (void)number_reader.read_number(number);

    takt::JsonReader bool_reader{text};
    bool boolean{false};
    (void)bool_reader.read_bool(boolean);

    takt::JsonReader null_reader{text};
    (void)null_reader.read_null();

    takt::JsonReader unsigned_reader{text};
    std::uint64_t unsigned_value{0U};
    (void)takt::read_unsigned(unsigned_reader, unsigned_value);

    takt::JsonReader unsigned32_reader{text};
    std::uint32_t unsigned32_value{0U};
    (void)takt::read_unsigned32(unsigned32_reader, unsigned32_value);

    takt::JsonReader signed_reader{text};
    std::int64_t signed_value{0};
    (void)takt::read_signed(signed_reader, signed_value);

    takt::JsonReader double_reader{text};
    double double_value{0.0};
    (void)takt::read_double(double_reader, double_value);

    takt::JsonReader decimal_reader{text};
    takt::Decimal<8U> decimal{};
    (void)takt::read_decimal(decimal_reader, decimal);

    takt::JsonReader peek_reader{text};
    (void)peek_reader.peek();
    (void)peek_reader.consume_if('{');
    (void)peek_reader.expect('{');

    return 0;
}
