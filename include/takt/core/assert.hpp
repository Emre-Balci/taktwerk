/// @file assert.hpp
/// @brief Contract checks that never throw and never allocate.

#ifndef TAKT_CORE_ASSERT_HPP
#define TAKT_CORE_ASSERT_HPP

#include <cstdint>

#include "takt/core/config.hpp"

namespace takt {

/// Called when a TAKT_ASSERT fails. The process is aborted after the handler returns.
/// Handlers run on the failing (possibly real-time) thread: they must not allocate or block.
using AssertHandler = void (*)(const char* expression, const char* file, std::int32_t line) noexcept;

/// Installs a custom handler; nullptr restores the default (async-signal-safe write to stderr).
void set_assert_handler(AssertHandler handler) noexcept;

namespace detail {
[[noreturn]] void assert_fail(const char* expression, const char* file, std::int32_t line) noexcept TAKT_NONBLOCKING;
}  // namespace detail

}  // namespace takt

// Deviation (MISRA C++:2023 Rule 19.0.2): a function-like macro is required to capture the call site
// and the stringified expression. Checks stay enabled in release builds unless explicitly disabled.
#if defined(TAKT_DISABLE_ASSERTS)
// Not evaluated: sizeof only keeps the names in it used.
#define TAKT_ASSERT(expr) static_cast<void>(sizeof(expr))
#else
// The conditional operator needs an operand of type void.
#define TAKT_ASSERT(expr) ((expr) ? static_cast<void>(0) : ::takt::detail::assert_fail(#expr, __FILE__, __LINE__))
#endif

#endif  // TAKT_CORE_ASSERT_HPP
