#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

#include "takt/cli/command_line.hpp"
#include "takt/containers/span.hpp"
#include "takt/core/status.hpp"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size);

namespace {

takt::Span<const char> text_of(const std::uint8_t* const data, const std::size_t size) noexcept {
    const char* const text{(data != nullptr) ? reinterpret_cast<const char*>(data) : ""};
    return takt::Span<const char>{text, size};
}

takt::Status run_command(const takt::CommandArguments& arguments, const takt::CommandOutput& out) noexcept {
    (void)arguments.unsigned_option<std::uint32_t>("rate", 1U);
    (void)arguments.positional(0U);
    (void)arguments.has_flag("verbose");
    out.line(std::string_view{"run"});
    return takt::Status::kOk;
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    const takt::Span<const char> text{text_of(data, size)};
    const std::string_view line{text.data(), text.size()};

    std::array<std::string_view, 8U> tokens{};
    const takt::Result<std::size_t> count{
        takt::tokenize(line, takt::Span<std::string_view>{tokens.data(), tokens.size()})};
    if (count.has_value()) {
        const takt::CommandArguments arguments{takt::Span<const std::string_view>{tokens.data(), count.value()}};
        (void)arguments.positional_count();
        (void)arguments.positional(0U);
        (void)arguments.positional(1U);
        (void)arguments.has_flag("verbose");
        (void)arguments.option("rate");
        (void)arguments.unsigned_option<std::uint32_t>("rate", 1U);
    }

    takt::CommandLine<4U> command_line{};
    (void)command_line.add("run", "Runs it", "<name> [--rate=<hz>]", &run_command);
    const takt::CommandOutput output{[](const std::string_view) noexcept {}};
    (void)command_line.execute(line, output);
    command_line.write_help(output);
    return 0;
}
