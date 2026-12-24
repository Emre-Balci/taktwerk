#include <cstddef>
#include <cstdint>

#include "takt/containers/span.hpp"
#include "takt/protocol/delimited_framer.hpp"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size);

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    if ((data == nullptr) || (size == 0U)) {
        return 0;
    }

    const takt::ByteSet delimiters{takt::ByteSet{}.with('\r').with('>')};
    const takt::ByteSet ignored{takt::ByteSet{}.with('\n').with('\0')};
    takt::DelimitedFramer<64U> framer{delimiters, ignored};

    // The first byte chooses how the rest is split into reads, so that frame boundaries fall in
    // different places.
    const std::size_t piece{1U + (static_cast<std::size_t>(data[0U]) % 16U)};
    std::size_t offset{1U};
    while (offset < size) {
        const std::size_t remaining{size - offset};
        const std::size_t chunk{(remaining < piece) ? remaining : piece};
        takt::Span<const std::uint8_t> part{data + offset, chunk};
        while (!part.empty()) {
            const std::size_t consumed{framer.consume(part)};
            part = part.subspan(consumed);
            if (framer.has_frame()) {
                (void)framer.text();
                (void)framer.bytes();
                (void)framer.delimiter();
                (void)framer.truncated();
            }
        }
        (void)framer.pending_size();
        offset += chunk;
    }
    (void)framer.truncated_count();
    return 0;
}
