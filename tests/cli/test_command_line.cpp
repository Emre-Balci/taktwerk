/// @file test_command_line.cpp
/// @brief Tests of tokenize(), CommandArguments and CommandLine.

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

#include "takt/cli/command_line.hpp"
#include "takt/containers/span.hpp"
#include "takt/core/status.hpp"
#include "test_framework.hpp"

namespace {

using Tokens = std::array<std::string_view, 4U>;

takt::Result<std::size_t> split(const std::string_view line, Tokens& tokens) noexcept {
    return takt::tokenize(line, takt::Span<std::string_view>{tokens.data(), tokens.size()});
}

/// Collects what the commands write.
struct Capture final {
    std::array<char, 1024U> text{};
    std::size_t size{0U};

    void append(const std::string_view piece) noexcept {
        for (std::size_t index{0U}; (index < piece.size()) && (size < text.size()); ++index) {
            text[size] = piece[index];
            ++size;
        }
    }

    [[nodiscard]] std::string_view view() const noexcept {
        return std::string_view{text.data(), size};
    }

    [[nodiscard]] bool contains(const std::string_view pattern) const noexcept {
        return view().find(pattern) != std::string_view::npos;
    }
};

takt::CommandOutput output_to(Capture& capture) noexcept {
    return takt::CommandOutput{[&capture](const std::string_view piece) noexcept { capture.append(piece); }};
}

/// The arguments the argument tests share: two positional, a flag, an option, and after "--" a
/// token that looks like an option.
constexpr std::array<std::string_view, 6U> kArgumentTokens{"a", "--verbose", "--rate=100", "b", "--", "--c"};

takt::CommandArguments make_arguments() noexcept {
    return takt::CommandArguments{takt::Span<const std::string_view>{kArgumentTokens.data(), kArgumentTokens.size()}};
}

takt::Status succeed(const takt::CommandArguments& /*arguments*/, const takt::CommandOutput& out) noexcept {
    out.line(std::string_view{"done"});
    return takt::Status::kOk;
}

TEST_CASE(tokenize_splits_on_blanks) {
    Tokens tokens{};
    const takt::Result<std::size_t> result{split("  set  a\tb ", tokens)};
    CHECK(result.has_value());
    CHECK(result.value() == 3U);
    CHECK(tokens[0U] == "set");
    CHECK(tokens[1U] == "a");
    CHECK(tokens[2U] == "b");
}

TEST_CASE(tokenize_empty_line) {
    Tokens tokens{};
    const takt::Result<std::size_t> result{split(" ", tokens)};
    CHECK(result.has_value());
    CHECK(result.value() == 0U);
    CHECK(split("", tokens).value() == 0U);
}

TEST_CASE(tokenize_quoted) {
    Tokens tokens{};
    const takt::Result<std::size_t> result{split("say \"a b\" c", tokens)};
    CHECK(result.has_value());
    CHECK(result.value() == 3U);
    CHECK(tokens[0U] == "say");
    CHECK(tokens[1U] == "a b");
    CHECK(tokens[2U] == "c");

    Tokens empty{};
    const takt::Result<std::size_t> quotes{split("\"\"", empty)};
    CHECK(quotes.has_value());
    CHECK(quotes.value() == 1U);
    CHECK(empty[0U].empty());
}

TEST_CASE(tokenize_unterminated_quote) {
    Tokens tokens{};
    CHECK(split("\"abc", tokens).status() == takt::Status::kInvalidArgument);
}

TEST_CASE(tokenize_too_many) {
    Tokens tokens{};
    CHECK(split("a b c d e", tokens).status() == takt::Status::kResourceLimit);
    CHECK(split("a b c d", tokens).value() == 4U);
}

TEST_CASE(arguments_positional) {
    const takt::CommandArguments arguments{make_arguments()};
    CHECK(arguments.tokens().size() == 6U);
    CHECK(arguments.positional_count() == 3U);
    CHECK(arguments.positional(0U).value() == "a");
    CHECK(arguments.positional(1U).value() == "b");
    CHECK(arguments.positional(2U).value() == "--c");
    CHECK(arguments.positional(3U).status() == takt::Status::kNotFound);
    CHECK(takt::CommandArguments{}.positional_count() == 0U);
}

TEST_CASE(arguments_flags) {
    const takt::CommandArguments arguments{make_arguments()};
    CHECK(arguments.has_flag("verbose"));
    CHECK(!arguments.has_flag("rate"));
    CHECK(!arguments.has_flag("c"));
}

TEST_CASE(arguments_option) {
    const takt::CommandArguments arguments{make_arguments()};
    CHECK(arguments.option("rate").value() == "100");
    CHECK(arguments.option("verbose").status() == takt::Status::kNotFound);
    CHECK(arguments.option("ra").status() == takt::Status::kNotFound);
    CHECK(arguments.option("c").status() == takt::Status::kNotFound);

    const std::array<std::string_view, 1U> empty_value{"--name="};
    const takt::CommandArguments named{takt::Span<const std::string_view>{empty_value.data(), 1U}};
    CHECK(named.option("name").has_value());
    CHECK(named.option("name").value().empty());
}

TEST_CASE(arguments_unsigned_option) {
    const takt::CommandArguments arguments{make_arguments()};
    CHECK(arguments.unsigned_option<std::uint32_t>("rate").value() == 100U);
    CHECK(arguments.unsigned_option<std::uint32_t>("missing").status() == takt::Status::kNotFound);
    CHECK(arguments.unsigned_option<std::uint32_t>("missing", 7U).value() == 7U);
    CHECK(arguments.unsigned_option<std::uint8_t>("rate").value() == 100U);

    const std::array<std::string_view, 2U> bad{"--rate=x", "--big=300"};
    const takt::CommandArguments wrong{takt::Span<const std::string_view>{bad.data(), bad.size()}};
    // A bad value is an error even with a fallback, so that a typo is not replaced by the default.
    CHECK(wrong.unsigned_option<std::uint32_t>("rate", 7U).status() == takt::Status::kInvalidArgument);
    CHECK(wrong.unsigned_option<std::uint8_t>("big").status() == takt::Status::kOverflow);
}

TEST_CASE(output_default_drops_text) {
    const takt::CommandOutput out{};
    out.line(std::string_view{"nowhere"});  // Must not crash.
    Capture capture{};
    const takt::CommandOutput captured{output_to(capture)};
    captured.write(std::string_view{""});
    captured.line(std::string_view{"x"});
    CHECK(capture.view() == "x\n");
}

TEST_CASE(command_line_add_checks) {
    takt::CommandLine<2U> cli{};
    CHECK(cli.add("run", "Runs", "", &succeed) == takt::Status::kOk);
    CHECK(cli.add("run", "Again", "", &succeed) == takt::Status::kAlreadyExists);
    CHECK(cli.add("", "Empty", "", &succeed) == takt::Status::kInvalidArgument);
    CHECK(cli.add("help", "Built in", "", &succeed) == takt::Status::kInvalidArgument);
    CHECK(cli.add("two words", "Blank", "", &succeed) == takt::Status::kInvalidArgument);
    CHECK(cli.add("--run", "Option", "", &succeed) == takt::Status::kInvalidArgument);
    using Function = takt::Status (*)(const takt::CommandArguments&, const takt::CommandOutput&) noexcept;
    CHECK(cli.add("null", "Null", "", Function{nullptr}) == takt::Status::kInvalidArgument);
    CHECK(cli.add("engine.rpm", "Grouped", "", &succeed) == takt::Status::kOk);
    CHECK(cli.add("full", "No room", "", &succeed) == takt::Status::kResourceLimit);
    CHECK(cli.size() == 2U);
    CHECK(cli.find("engine.rpm") != nullptr);
    CHECK(cli.find("engine") == nullptr);
}

TEST_CASE(command_line_executes_line) {
    takt::CommandLine<4U> cli{};
    std::uint32_t rate{0U};
    std::size_t positional{0U};
    CHECK(cli.add("set", "Sets the rate", "<name> [--rate=<hz>]",
                  [&rate, &positional](const takt::CommandArguments& arguments,
                                       const takt::CommandOutput& /*out*/) noexcept {
                      const takt::Result<std::uint32_t> value{arguments.unsigned_option<std::uint32_t>("rate", 1U)};
                      rate = value.value();
                      positional = arguments.positional_count();
                      return value.status();
                  }) == takt::Status::kOk);
    Capture capture{};
    const takt::CommandOutput out{output_to(capture)};
    CHECK(cli.execute("set \"front left\" --rate=50", out) == takt::Status::kOk);
    CHECK(rate == 50U);
    CHECK(positional == 1U);
    CHECK(cli.execute("set x", out) == takt::Status::kOk);
    CHECK(rate == 1U);
    CHECK(cli.execute("   ", out) == takt::Status::kOk);
    CHECK(capture.size == 0U);
}

TEST_CASE(command_line_returns_handler_status) {
    takt::CommandLine<2U> cli{};
    CHECK(cli.add("fail", "Fails", "",
                  [](const takt::CommandArguments& /*arguments*/, const takt::CommandOutput& out) noexcept {
                      out.line(std::string_view{"error: broken"});
                      return takt::Status::kSystemError;
                  }) == takt::Status::kOk);
    Capture capture{};
    CHECK(cli.execute("fail", output_to(capture)) == takt::Status::kSystemError);
    CHECK(capture.view() == "error: broken\n");
}

TEST_CASE(command_line_reports_errors) {
    takt::CommandLine<2U, 3U> cli{};
    CHECK(cli.add("run", "Runs", "", &succeed) == takt::Status::kOk);
    Capture capture{};
    const takt::CommandOutput out{output_to(capture)};
    CHECK(cli.execute("walk", out) == takt::Status::kNotFound);
    CHECK(capture.contains("unknown command: walk"));
    CHECK(cli.execute("run \"open", out) == takt::Status::kInvalidArgument);
    CHECK(capture.contains("unterminated quote"));
    CHECK(cli.execute("run a b c", out) == takt::Status::kResourceLimit);
    CHECK(capture.contains("too many arguments"));
}

TEST_CASE(command_line_help) {
    takt::CommandLine<2U> cli{};
    CHECK(cli.add("run", "Runs the thing", "<what> [--fast]", &succeed) == takt::Status::kOk);
    CHECK(cli.add("engine.rpm", "Prints the speed", "", &succeed) == takt::Status::kOk);
    Capture list{};
    CHECK(cli.execute("help", output_to(list)) == takt::Status::kOk);
    CHECK(list.view() ==
          "commands:\n"
          "  help        Lists the commands, or shows how to use one\n"
          "  run         Runs the thing\n"
          "  engine.rpm  Prints the speed\n");
    Capture one{};
    CHECK(cli.execute("help run", output_to(one)) == takt::Status::kOk);
    CHECK(one.view() == "usage: run <what> [--fast]\n  Runs the thing\n");
    Capture unknown{};
    CHECK(cli.execute("help walk", output_to(unknown)) == takt::Status::kNotFound);
    CHECK(unknown.contains("unknown command: walk"));
}

TEST_CASE(command_line_executes_argv) {
    takt::CommandLine<2U, 3U> cli{};
    CHECK(cli.add("run", "Runs", "", &succeed) == takt::Status::kOk);
    Capture capture{};
    const takt::CommandOutput out{output_to(capture)};
    const std::array<const char*, 3U> run{"tool", "run", "--fast"};
    CHECK(cli.execute(3, run.data(), out) == takt::Status::kOk);
    CHECK(capture.view() == "done\n");

    Capture help{};
    const std::array<const char*, 1U> program{"tool"};
    CHECK(cli.execute(1, program.data(), output_to(help)) == takt::Status::kInvalidArgument);
    CHECK(help.contains("commands:"));

    const std::array<const char*, 5U> many{"tool", "run", "a", "b", "c"};
    CHECK(cli.execute(5, many.data(), out) == takt::Status::kResourceLimit);
}

/// A module adds its commands through the interface, whatever the CommandLine's capacity.
takt::Status add_counter_commands(takt::CommandRegistry& registry, std::uint32_t& counter) noexcept {
    return registry.add(
        "count", "Counts", "",
        [&counter](const takt::CommandArguments& /*arguments*/, const takt::CommandOutput& /*out*/) noexcept {
            ++counter;
            return takt::Status::kOk;
        });
}

TEST_CASE(command_line_modules_register_through_registry) {
    takt::CommandLine<3U> small{};
    takt::CommandLine<8U> large{};
    std::uint32_t counter{0U};
    CHECK(add_counter_commands(small, counter) == takt::Status::kOk);
    CHECK(add_counter_commands(large, counter) == takt::Status::kOk);
    const takt::CommandOutput out{};
    CHECK(small.execute("count", out) == takt::Status::kOk);
    CHECK(large.execute("count", out) == takt::Status::kOk);
    CHECK(counter == 2U);
}

}  // namespace
