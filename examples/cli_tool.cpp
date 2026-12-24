/// @file cli_tool.cpp
/// @brief A command-line tool built on CommandLine: an application's own commands plus a module's,
/// run from main()'s arguments or, with "shell", from lines typed on stdin.
///
///   cli_tool help                     lists the commands
///   cli_tool math.add 2 40            prints 42
///   cli_tool greet "Ada Lovelace" --times=2 --shout
///   cli_tool shell                    reads commands from stdin until "quit" or end of input

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string_view>

#include "takt/cli/command_line.hpp"
#include "takt/core/status.hpp"
#include "takt/protocol/text.hpp"

namespace {

void write_stdout(const std::string_view text) noexcept {
    (void)std::fwrite(text.data(), 1U, text.size(), stdout);
}

void write_number(const takt::CommandOutput& out, std::uint64_t value) noexcept {
    std::array<char, 24U> digits{};
    std::size_t begin{digits.size()};
    // At most 20 digits in a 64-bit value.
    for (std::size_t count{0U}; (count < 20U) && ((count == 0U) || (value > 0U)); ++count) {
        --begin;
        digits[begin] = static_cast<char>('0' + static_cast<char>(value % 10U));
        value /= 10U;
    }
    out.line(std::string_view{&digits[begin], digits.size() - begin});
}

/// A module of the application: it adds its commands through the registry interface and does not
/// know the capacity of the command line it is part of.
takt::Status add_math_commands(takt::CommandRegistry& registry) noexcept {
    return registry.add("math.add", "Adds two unsigned numbers", "<a> <b>",
                        [](const takt::CommandArguments& arguments, const takt::CommandOutput& out) noexcept {
                            const takt::Result<std::string_view> a{arguments.positional(0U)};
                            const takt::Result<std::string_view> b{arguments.positional(1U)};
                            takt::Status status{takt::Status::kInvalidArgument};
                            if (a.has_value() && b.has_value()) {
                                const takt::Result<std::uint32_t> x{takt::parse_unsigned<std::uint32_t>(
                                    takt::Span<const char>{a.value().data(), a.value().size()})};
                                const takt::Result<std::uint32_t> y{takt::parse_unsigned<std::uint32_t>(
                                    takt::Span<const char>{b.value().data(), b.value().size()})};
                                if (x.has_value() && y.has_value()) {
                                    write_number(out, std::uint64_t{x.value()} + std::uint64_t{y.value()});
                                    status = takt::Status::kOk;
                                }
                            }
                            if (!takt::is_ok(status)) {
                                out.line(std::string_view{"error: give two unsigned numbers"});
                            }
                            return status;
                        });
}

takt::Status greet(const takt::CommandArguments& arguments, const takt::CommandOutput& out) noexcept {
    const takt::Result<std::string_view> name{arguments.positional(0U)};
    const takt::Result<std::uint32_t> times{arguments.unsigned_option<std::uint32_t>("times", 1U)};
    takt::Status status{takt::Status::kOk};
    if (!name.has_value() || !times.has_value() || (times.value() > 10U)) {
        out.line(std::string_view{"error: usage: greet <name> [--times=<1..10>] [--shout]"});
        status = takt::Status::kInvalidArgument;
    } else {
        const std::string_view greeting{arguments.has_flag("shout") ? "HELLO, " : "Hello, "};
        for (std::uint32_t count{0U}; count < times.value(); ++count) {
            out.write(greeting);
            out.line(name.value());
        }
    }
    return status;
}

/// Reads lines from stdin and runs them until "quit" or the end of the input (at most 10000 lines).
template <typename Cli>
takt::Status run_shell(const Cli& cli, const takt::CommandOutput& out) noexcept {
    std::array<char, 256U> line{};
    bool running{true};
    for (std::uint32_t count{0U}; running && (count < 10000U); ++count) {
        out.write(std::string_view{"> "});
        (void)std::fflush(stdout);
        if (std::fgets(line.data(), static_cast<int>(line.size()), stdin) == nullptr) {
            running = false;
        } else {
            std::string_view text{line.data(), std::strlen(line.data())};
            while (!text.empty() && ((text.back() == '\n') || (text.back() == '\r'))) {
                text.remove_suffix(1U);
            }
            if (text == "quit") {
                running = false;
            } else {
                (void)cli.execute(text, out);  // The command writes its own errors.
            }
        }
    }
    return takt::Status::kOk;
}

}  // namespace

int main(const int argc, const char* const* const argv) {
    takt::CommandLine<8U> cli{};
    const takt::CommandOutput out{&write_stdout};
    takt::Status status{cli.add("greet", "Greets someone", "<name> [--times=<n>] [--shout]", &greet)};
    if (takt::is_ok(status)) {
        status = add_math_commands(cli);
    }
    if (takt::is_ok(status)) {
        // "shell" needs the command line itself, so it captures it: commands can call other commands.
        status = cli.add("shell", "Reads commands from stdin until \"quit\"", "",
                         [&cli](const takt::CommandArguments& /*arguments*/,
                                const takt::CommandOutput& shell_out) noexcept { return run_shell(cli, shell_out); });
    }
    if (takt::is_ok(status)) {
        status = cli.execute(argc, argv, out);
    } else {
        out.line(std::string_view{"error: could not register the commands"});
    }
    return takt::is_ok(status) ? 0 : 1;
}
