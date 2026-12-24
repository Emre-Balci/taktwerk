#include <cstddef>
#include <cstdint>

#include "takt/containers/span.hpp"
#include "takt/numeric/number_text.hpp"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size);

namespace {

takt::Span<const char> text_of(const std::uint8_t* const data, const std::size_t size) noexcept {
    const char* const text{(data != nullptr) ? reinterpret_cast<const char*>(data) : ""};
    return takt::Span<const char>{text, size};
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    double value{0.0};
    (void)takt::parse_number(text_of(data, size), value);

    const std::uint32_t decimals{(size == 0U) ? 0U : (static_cast<std::uint32_t>(data[0U]) % 14U)};
    takt::NumberText formatted{};
    (void)takt::format_fixed(value, decimals, formatted);
    return 0;
}
