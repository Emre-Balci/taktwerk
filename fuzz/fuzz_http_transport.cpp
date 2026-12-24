#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <string_view>

#include "takt/containers/span.hpp"
#include "takt/net/http_transport.hpp"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size);

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    if ((data == nullptr) || (size == 0U)) {
        return 0;
    }

    const char* const text{reinterpret_cast<const char*>(data)};
    const takt::Span<const char> line{text, size};
    takt::Span<const char> value{};
    (void)takt::match_header(line, "date", value);
    (void)takt::match_header(line, "content-length", value);

    // A name taken from the input matches an arbitrary prefix of the line.
    const std::size_t name_length{static_cast<std::size_t>(data[0U]) % (size + 1U)};
    (void)takt::match_header(line, std::string_view{text, name_length}, value);

    // An address taken from the input: the parts are views of it, within the request limits.
    std::string_view host{};
    std::string_view target{};
    if (takt::split_https_url(std::string_view{text, size}, host, target)) {
        if ((host.size() > takt::kMaxHostLength) || (target.size() > takt::kMaxTargetLength) ||
            (!takt::is_header_text(target))) {
            std::abort();
        }
    }
    return 0;
}
