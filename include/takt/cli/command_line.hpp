/// @file command_line.hpp
/// @brief A command-line interpreter without heap: projects register their own commands, and the
/// interpreter runs them from main()'s arguments or from lines typed on a console.

#ifndef TAKT_CLI_COMMAND_LINE_HPP
#define TAKT_CLI_COMMAND_LINE_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string_view>
#include <type_traits>
#include <utility>

#include "takt/containers/span.hpp"
#include "takt/core/assert.hpp"
#include "takt/core/status.hpp"
#include "takt/functional/inplace_function.hpp"
#include "takt/protocol/text.hpp"

namespace takt {

/// Most tokens of one command line (the command name included).
inline constexpr std::size_t kMaxCommandTokens{32U};

/// Storage of a command's handler: room for a lambda capturing a few pointers.
inline constexpr std::size_t kCommandHandlerCapacity{4U * sizeof(void*)};

/// Splits @p line into tokens separated by spaces and tabs. A token in double quotes may contain
/// spaces ("set name \"front left\""); the quotes are not part of it, and there are no escapes.
/// The tokens refer to @p line, which must outlive them.
/// @return the number of tokens written to @p tokens; kInvalidArgument for an unterminated quote;
///         kResourceLimit if @p tokens has no room for all of them.
// NOLINTNEXTLINE(readability-function-cognitive-complexity): a state machine; splitting it would hide the grammar
[[nodiscard]] inline Result<std::size_t> tokenize(const std::string_view line,
                                                  const Span<std::string_view> tokens) noexcept {
    Status status{Status::kOk};
    std::size_t count{0U};
    std::size_t index{0U};
    // Each pass consumes at least one character, so the loop ends after at most line.size() passes.
    while (is_ok(status) && (index < line.size())) {
        const char character{line[index]};
        if ((character == ' ') || (character == '\t')) {
            ++index;
        } else {
            const bool quoted{character == '"'};
            const std::size_t begin{quoted ? (index + 1U) : index};
            std::size_t end{begin};
            while ((end < line.size()) && (quoted ? (line[end] != '"') : ((line[end] != ' ') && (line[end] != '\t')))) {
                ++end;
            }
            if (quoted && (end == line.size())) {
                status = Status::kInvalidArgument;
            } else if (count == tokens.size()) {
                status = Status::kResourceLimit;
            } else {
                tokens[count] = line.substr(begin, end - begin);
                ++count;
                index = quoted ? (end + 1U) : end;
            }
        }
    }
    return is_ok(status) ? Result<std::size_t>::success(count) : Result<std::size_t>::failure(status);
}

/// The arguments of a command: the tokens after its name.
///
/// Two kinds of argument, told apart by their form alone, so a command needs no declaration of them:
/// - options start with "--": a flag ("--verbose") or a named value ("--rate=100");
/// - every other token is positional. A token "--" ends the options: the tokens after it are
///   positional even when they start with "--".
class CommandArguments final {
public:
    CommandArguments() noexcept = default;

    explicit CommandArguments(const Span<const std::string_view> tokens) noexcept : tokens_{tokens} {}

    /// @return all tokens, options included.
    [[nodiscard]] Span<const std::string_view> tokens() const noexcept {
        return tokens_;
    }

    /// @return the number of positional arguments.
    [[nodiscard]] std::size_t positional_count() const noexcept {
        std::size_t count{0U};
        bool options{true};
        for (std::size_t index{0U}; index < tokens_.size(); ++index) {
            if (is_positional(tokens_[index], options)) {
                ++count;
            }
        }
        return count;
    }

    /// @return the positional argument @p position (from 0); kNotFound if there are not that many.
    [[nodiscard]] Result<std::string_view> positional(const std::size_t position) const noexcept {
        Result<std::string_view> result{Result<std::string_view>::failure(Status::kNotFound)};
        std::size_t seen{0U};
        bool options{true};
        for (std::size_t index{0U}; (index < tokens_.size()) && !result.has_value(); ++index) {
            if (is_positional(tokens_[index], options)) {
                if (seen == position) {
                    result = Result<std::string_view>::success(tokens_[index]);
                }
                ++seen;
            }
        }
        return result;
    }

    /// @param name the option without its dashes, e.g. "verbose" for "--verbose".
    /// @return true if the flag "--name" is given (a named value "--name=..." does not count).
    [[nodiscard]] bool has_flag(const std::string_view name) const noexcept {
        bool found{false};
        for (std::size_t index{0U}; (index < option_end()) && !found; ++index) {
            const std::string_view token{tokens_[index]};
            found = is_option(token) && (token.substr(2U) == name);
        }
        return found;
    }

    /// @param name the option without its dashes, e.g. "rate" for "--rate=100".
    /// @return the value of the first "--name=value" (it may be empty); kNotFound if none is given.
    [[nodiscard]] Result<std::string_view> option(const std::string_view name) const noexcept {
        Result<std::string_view> result{Result<std::string_view>::failure(Status::kNotFound)};
        for (std::size_t index{0U}; (index < option_end()) && !result.has_value(); ++index) {
            const std::string_view token{tokens_[index]};
            if (is_option(token)) {
                const std::string_view body{token.substr(2U)};
                if ((body.size() > name.size()) && (body.substr(0U, name.size()) == name) &&
                    (body[name.size()] == '=')) {
                    result = Result<std::string_view>::success(body.substr(name.size() + 1U));
                }
            }
        }
        return result;
    }

    /// The value of "--name=value" as a decimal unsigned number.
    /// @return kNotFound if the option is not given; parse_unsigned's errors for a bad value.
    template <typename T>
    [[nodiscard]] Result<T> unsigned_option(const std::string_view name) const noexcept {
        const Result<std::string_view> text{option(name)};
        Result<T> result{Result<T>::failure(text.status())};
        if (text.has_value()) {
            result = parse_unsigned<T>(Span<const char>{text.value().data(), text.value().size()});
        }
        return result;
    }

    /// @return the option's value, or @p fallback if the option is not given. A bad value is still
    ///         an error, so that a typo is not silently replaced by the default.
    template <typename T>
    [[nodiscard]] Result<T> unsigned_option(const std::string_view name, const T fallback) const noexcept {
        Result<T> result{unsigned_option<T>(name)};
        if (result.status() == Status::kNotFound) {
            result = Result<T>::success(fallback);
        }
        return result;
    }

private:
    static constexpr std::string_view kEndOfOptions{"--"};

    [[nodiscard]] static bool is_option(const std::string_view token) noexcept {
        return (token.size() > 2U) && (token[0U] == '-') && (token[1U] == '-');
    }

    /// Updates @p options when @p token is the end of the options.
    [[nodiscard]] static bool is_positional(const std::string_view token, bool& options) noexcept {
        bool positional{false};
        if (options && (token == kEndOfOptions)) {
            options = false;
        } else {
            positional = !options || !is_option(token);
        }
        return positional;
    }

    /// @return the index of "--", or the number of tokens: options are looked for before it.
    [[nodiscard]] std::size_t option_end() const noexcept {
        std::size_t end{tokens_.size()};
        for (std::size_t index{0U}; (index < tokens_.size()) && (end == tokens_.size()); ++index) {
            if (tokens_[index] == kEndOfOptions) {
                end = index;
            }
        }
        return end;
    }

    Span<const std::string_view> tokens_;
};

/// Where commands write their text: a callable that receives each piece, e.g. one that writes to
/// stdout, a serial port or a socket, or appends to a buffer.
class CommandOutput final {
public:
    using Sink = InplaceFunction<void(std::string_view)>;

    /// An output that drops everything.
    CommandOutput() noexcept = default;

    /// @param sink a noexcept callable taking a std::string_view, e.g. a lambda.
    template <typename F, typename = std::enable_if_t<!std::is_same_v<std::decay_t<F>, CommandOutput>>>
    explicit CommandOutput(F&& sink) noexcept : sink_{std::forward<F>(sink)} {}

    void write(const std::string_view text) const noexcept {
        if (!sink_.empty() && !text.empty()) {
            sink_(text);
        }
    }

    /// Writes @p text and a newline.
    void line(const std::string_view text) const noexcept {
        write(text);
        write(std::string_view{"\n"});
    }

private:
    Sink sink_;
};

/// A command's handler. Its Status is execute()'s result; on an error the handler writes the reason.
using CommandHandler = InplaceFunction<Status(const CommandArguments&, const CommandOutput&), kCommandHandlerCapacity>;

/// One command. The texts are not copied: give string literals or other texts that outlive the
/// command line, e.g. members of the module that registers the command.
struct Command final {
    std::string_view name;     ///< What the user types: no spaces, tabs or quotes; not "help".
    std::string_view summary;  ///< One line for "help".
    std::string_view usage;    ///< Arguments for "help <name>", e.g. "<unit> [--rate=<hz>]"; may be empty.
    CommandHandler handler;
};

/// The interface a module registers its commands through, so that it does not depend on the
/// capacity of the CommandLine it is added to:
///
/// @code
///   // engine_commands.cpp, in the engine module:
///   takt::Status add_engine_commands(takt::CommandRegistry& registry, Engine& engine) noexcept {
///       return registry.add("engine.rpm", "Prints the engine speed", "",
///           [&engine](const takt::CommandArguments&, const takt::CommandOutput& out) noexcept {
///               out.line(engine.rpm_text());
///               return takt::Status::kOk;
///           });
///   }
/// @endcode
class CommandRegistry {
public:
    /// Registers @p command.
    /// @return kInvalidArgument for an empty or malformed name, "help", or an empty handler;
    ///         kAlreadyExists for a name already registered; kResourceLimit when the registry is full.
    virtual Status add_command(Command command) noexcept = 0;

    /// Registers a command whose handler is @p handler, a noexcept callable
    /// Status(const CommandArguments&, const CommandOutput&) that fits kCommandHandlerCapacity.
    /// @return as add_command().
    template <typename F>
    Status add(const std::string_view name, const std::string_view summary, const std::string_view usage,
               F&& handler) noexcept {
        return add_command(Command{name, summary, usage, CommandHandler{std::forward<F>(handler)}});
    }

protected:
    CommandRegistry() noexcept = default;
    ~CommandRegistry() = default;
    CommandRegistry(const CommandRegistry&) = delete;
    CommandRegistry(CommandRegistry&&) = delete;
    CommandRegistry& operator=(const CommandRegistry&) = delete;
    CommandRegistry& operator=(CommandRegistry&&) = delete;
};

/// A command-line interpreter for up to @p MaxCommands commands.
///
/// - Commands are registered during initialisation, by the application or by its modules through
///   CommandRegistry, and looked up by exact name. Names may group commands, e.g. "engine.rpm".
/// - execute(line) runs a line typed on a console (tokenize() splits it); execute(argc, argv) runs
///   main()'s arguments, the first one being the command. The built-in "help" lists the commands, and
///   "help <name>" shows one command's usage.
/// - An unknown command, a malformed line or too many tokens write a message and return an error
///   (kNotFound, kInvalidArgument, kResourceLimit); otherwise the result is the handler's.
///
/// Every member is O(MaxCommands + tokens) and never allocates or throws; how long execute() takes
/// and whether it blocks depends on the handler and the output. Not thread-safe: run commands on one
/// thread, e.g. a console ActiveObject, and reach the real-time parts through queues.
///
/// @code
///   takt::CommandLine<16U> cli{};
///   (void)cli.add("version", "Prints the version", "",
///       [](const takt::CommandArguments&, const takt::CommandOutput& out) noexcept {
///           out.line("1.0");
///           return takt::Status::kOk;
///       });
///   (void)add_engine_commands(cli, engine);
///   const takt::CommandOutput out{[](const std::string_view text) noexcept {
///       (void)std::fwrite(text.data(), 1U, text.size(), stdout);
///   }};
///   return takt::is_ok(cli.execute(argc, argv, out)) ? 0 : 1;
/// @endcode
template <std::size_t MaxCommands, std::size_t MaxTokens = kMaxCommandTokens>
class CommandLine final : public CommandRegistry {
    static_assert(MaxCommands > 0U, "MaxCommands must be positive");
    static_assert(MaxTokens > 0U, "MaxTokens must be positive");

public:
    CommandLine() noexcept = default;
    ~CommandLine() = default;

    CommandLine(const CommandLine&) = delete;
    CommandLine(CommandLine&&) = delete;
    CommandLine& operator=(const CommandLine&) = delete;
    CommandLine& operator=(CommandLine&&) = delete;

    Status add_command(Command command) noexcept override {
        Status status{Status::kOk};
        if (!valid_name(command.name) || (command.name == kHelp) || command.handler.empty()) {
            status = Status::kInvalidArgument;
        } else if (find(command.name) != nullptr) {
            status = Status::kAlreadyExists;
        } else if (size_ == MaxCommands) {
            status = Status::kResourceLimit;
        } else {
            commands_[size_] = std::move(command);
            ++size_;
        }
        return status;
    }

    /// @return the number of registered commands ("help" not included).
    [[nodiscard]] std::size_t size() const noexcept {
        return size_;
    }

    /// @return the command called @p name, or nullptr.
    [[nodiscard]] const Command* find(const std::string_view name) const noexcept {
        const Command* found{nullptr};
        for (std::size_t index{0U}; (index < size_) && (found == nullptr); ++index) {
            if (commands_[index].name == name) {
                found = &commands_[index];
            }
        }
        return found;
    }

    /// Runs the command line @p line. An empty line (or only blanks) does nothing and returns kOk.
    Status execute(const std::string_view line, const CommandOutput& out) const noexcept {
        std::array<std::string_view, MaxTokens> tokens{};
        const Result<std::size_t> count{tokenize(line, Span<std::string_view>{tokens.data(), tokens.size()})};
        Status status{count.status()};
        if (status == Status::kInvalidArgument) {
            out.line(std::string_view{"error: unterminated quote"});
        } else if (status == Status::kResourceLimit) {
            out.line(std::string_view{"error: too many arguments"});
        } else if (count.value() > 0U) {
            status = run(Span<const std::string_view>{tokens.data(), count.value()}, out);
        } else {
            // An empty line.
        }
        return status;
    }

    /// Runs main()'s arguments: @p argv[1] is the command, the rest its arguments (@p argv[0], the
    /// program, is skipped). Without a command it writes the help and returns kInvalidArgument.
    /// @pre argv holds argc non-null strings
    Status execute(const int argc, const char* const* const argv, const CommandOutput& out) const noexcept {
        TAKT_ASSERT((argc >= 0) && ((argc == 0) || (argv != nullptr)));
        const std::size_t argument_count{(argc > 1) ? (static_cast<std::size_t>(argc) - 1U) : 0U};
        Status status{Status::kOk};
        if (argument_count == 0U) {
            write_help(out);
            status = Status::kInvalidArgument;
        } else if (argument_count > MaxTokens) {
            out.line(std::string_view{"error: too many arguments"});
            status = Status::kResourceLimit;
        } else {
            std::array<std::string_view, MaxTokens> tokens{};
            for (std::size_t index{0U}; index < argument_count; ++index) {
                const char* const argument{argv[index + 1U]};
                TAKT_ASSERT(argument != nullptr);
                tokens[index] = std::string_view{argument, std::strlen(argument)};
            }
            status = run(Span<const std::string_view>{tokens.data(), argument_count}, out);
        }
        return status;
    }

    /// Writes the list of commands, as "help" does.
    void write_help(const CommandOutput& out) const noexcept {
        std::size_t width{kHelp.size()};
        for (std::size_t index{0U}; index < size_; ++index) {
            width = (commands_[index].name.size() > width) ? commands_[index].name.size() : width;
        }
        out.line(std::string_view{"commands:"});
        write_entry(out, kHelp, std::string_view{"Lists the commands, or shows how to use one"}, width);
        for (std::size_t index{0U}; index < size_; ++index) {
            write_entry(out, commands_[index].name, commands_[index].summary, width);
        }
    }

private:
    static constexpr std::string_view kHelp{"help"};

    [[nodiscard]] static bool valid_name(const std::string_view name) noexcept {
        bool valid{!name.empty() && (name.substr(0U, 2U) != std::string_view{"--"})};
        for (std::size_t index{0U}; (index < name.size()) && valid; ++index) {
            const char character{name[index]};
            valid = (character != ' ') && (character != '\t') && (character != '"') && (character != '\n') &&
                    (character != '\r');
        }
        return valid;
    }

    /// Writes "  <name><padding>  <summary>".
    static void write_entry(const CommandOutput& out, const std::string_view name, const std::string_view summary,
                            const std::size_t width) noexcept {
        constexpr std::string_view kSpaces{"                                "};
        out.write(std::string_view{"  "});
        out.write(name);
        // Pads in chunks; each pass writes at least one space, so it ends after `width` passes at most.
        std::size_t padding{width - name.size()};
        while (padding > 0U) {
            const std::size_t chunk{(padding < kSpaces.size()) ? padding : kSpaces.size()};
            out.write(kSpaces.substr(0U, chunk));
            padding -= chunk;
        }
        out.write(std::string_view{"  "});
        out.line(summary);
    }

    void write_usage(const CommandOutput& out, const Command& command) const noexcept {
        out.write(std::string_view{"usage: "});
        out.write(command.name);
        if (!command.usage.empty()) {
            out.write(std::string_view{" "});
            out.write(command.usage);
        }
        out.write(std::string_view{"\n  "});
        out.line(command.summary);
    }

    /// @pre !tokens.empty()
    Status run(const Span<const std::string_view> tokens, const CommandOutput& out) const noexcept {
        const std::string_view name{tokens[0U]};
        const CommandArguments arguments{tokens.subspan(1U)};
        Status status{Status::kOk};
        if (name == kHelp) {
            const Result<std::string_view> topic{arguments.positional(0U)};
            const Command* const command{topic.has_value() ? find(topic.value()) : nullptr};
            if (!topic.has_value()) {
                write_help(out);
            } else if (command != nullptr) {
                write_usage(out, *command);
            } else {
                out.write(std::string_view{"unknown command: "});
                out.line(topic.value());
                status = Status::kNotFound;
            }
        } else {
            const Command* const command{find(name)};
            if (command != nullptr) {
                status = command->handler(arguments, out);
            } else {
                out.write(std::string_view{"unknown command: "});
                out.write(name);
                out.line(std::string_view{" (try \"help\")"});
                status = Status::kNotFound;
            }
        }
        return status;
    }

    std::array<Command, MaxCommands> commands_{};
    std::size_t size_{0U};
};

}  // namespace takt

#endif  // TAKT_CLI_COMMAND_LINE_HPP
