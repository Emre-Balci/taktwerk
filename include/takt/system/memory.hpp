/// @file memory.hpp
/// @brief Process memory set-up that removes page faults from the real-time phase.

#ifndef TAKT_SYSTEM_MEMORY_HPP
#define TAKT_SYSTEM_MEMORY_HPP

#include <array>
#include <cstddef>
#include <cstdint>

#include "takt/core/config.hpp"
#include "takt/core/status.hpp"

namespace takt {

/// Locks all current and future pages in RAM (mlockall(MCL_CURRENT | MCL_FUTURE)).
/// @return kResourceLimit if RLIMIT_MEMLOCK is too small, kPermissionDenied without privilege;
///         kNotSupported on Windows, macOS and iOS, which have no equivalent (MappedFile::lock()
///         locks a mapping).
Status lock_process_memory() noexcept;

/// Stops glibc malloc from returning memory to the OS (trim) and from serving requests with
/// mmap, so memory allocated during initialisation stays mapped and locked.
/// @return kNotSupported on non-glibc systems, including Windows.
Status configure_allocator_for_rt() noexcept;

// The large frame is what this function is for.
TAKT_LARGE_FRAME_BEGIN
/// Touches @p Bytes of the calling thread's stack so later use does not page-fault.
/// Call once at the start of each real-time thread, after lock_process_memory().
template <std::size_t Bytes>
void prefault_stack() noexcept {
    static_assert(Bytes > 0U, "Bytes must be positive");
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-member-init): its contents are never read, only its pages touched.
    std::array<std::uint8_t, Bytes> buffer;
    volatile std::uint8_t* const bytes{buffer.data()};
    for (std::size_t offset{0U}; offset < Bytes; offset += kPageSize) {
        bytes[offset] = 0U;
    }
}
TAKT_LARGE_FRAME_END

}  // namespace takt

#endif  // TAKT_SYSTEM_MEMORY_HPP
