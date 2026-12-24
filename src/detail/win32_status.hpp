/// @file win32_status.hpp
/// @brief Internal (Windows): maps Windows error codes to Status.

#ifndef TAKT_SRC_DETAIL_WIN32_STATUS_HPP
#define TAKT_SRC_DETAIL_WIN32_STATUS_HPP

#include "detail/win32.hpp"
#include "takt/core/status.hpp"

namespace takt {
namespace detail {

/// Maps a GetLastError() code to the Status that the corresponding errno value has on Linux (see
/// posix_status.hpp), so that a failure reports the same Status on both platforms.
[[nodiscard]] inline Status status_from_win32(const DWORD error) noexcept {
    Status status{Status::kSystemError};
    switch (error) {
        case ERROR_SUCCESS:
            status = Status::kOk;
            break;
        case ERROR_ACCESS_DENIED:
        case ERROR_WRITE_PROTECT:
        case ERROR_SHARING_VIOLATION:
        case ERROR_LOCK_VIOLATION:
        case ERROR_PRIVILEGE_NOT_HELD:
            status = Status::kPermissionDenied;
            break;
        case ERROR_NOT_ENOUGH_MEMORY:
        case ERROR_OUTOFMEMORY:
        case ERROR_TOO_MANY_OPEN_FILES:
        case ERROR_HANDLE_DISK_FULL:
        case ERROR_DISK_FULL:
        case ERROR_DISK_QUOTA_EXCEEDED:
        case ERROR_FILE_TOO_LARGE:
        case ERROR_NO_SYSTEM_RESOURCES:
        case ERROR_COMMITMENT_LIMIT:
        case ERROR_WORKING_SET_QUOTA:
        case ERROR_PAGEFILE_QUOTA:
        case ERROR_NOT_ENOUGH_QUOTA:
            status = Status::kResourceLimit;
            break;
        case ERROR_INVALID_PARAMETER:
        case ERROR_INVALID_HANDLE:
        case ERROR_INVALID_NAME:
        case ERROR_BAD_PATHNAME:
        case ERROR_FILENAME_EXCED_RANGE:
        case ERROR_DIRECTORY:
        case ERROR_NEGATIVE_SEEK:
        case ERROR_CANT_RESOLVE_FILENAME:
            status = Status::kInvalidArgument;
            break;
        case ERROR_FILE_NOT_FOUND:
        case ERROR_PATH_NOT_FOUND:
        case ERROR_INVALID_DRIVE:
        case ERROR_BAD_NETPATH:
        case ERROR_BAD_NET_NAME:
            status = Status::kNotFound;
            break;
        case ERROR_FILE_EXISTS:
        case ERROR_ALREADY_EXISTS:
            status = Status::kAlreadyExists;
            break;
        case ERROR_INVALID_FUNCTION:
        case ERROR_NOT_SUPPORTED:
        case ERROR_CALL_NOT_IMPLEMENTED:
            status = Status::kNotSupported;
            break;
        case ERROR_OPERATION_ABORTED:
            status = Status::kInterrupted;
            break;
        case ERROR_TIMEOUT:
        case ERROR_SEM_TIMEOUT:
            status = Status::kTimeout;
            break;
        case ERROR_ARITHMETIC_OVERFLOW:
            status = Status::kOverflow;
            break;
        default:
            status = Status::kSystemError;
            break;
    }
    return status;
}

/// The Status of the calling thread's last Windows error.
[[nodiscard]] inline Status last_win32_error() noexcept {
    return status_from_win32(::GetLastError());
}

// NTSTATUS values behind ERROR_ACCESS_DENIED that a concurrent replacement of a file causes. A POSIX-semantics
// rename that replaces a file deletes the old one (MS-FSCC, FileRenameInformation), so an open that had already
// found the old file can fail with STATUS_FILE_DELETED; one that finds the old name marked deleted (a
// replacement without POSIX semantics, MoveFileExW) fails with STATUS_DELETE_PENDING.
constexpr std::uint32_t kStatusFileDeleted{0xC0000123U};
constexpr std::uint32_t kStatusDeletePending{0xC0000056U};

/// @return true if a CreateFileW() that failed with @p error and the NTSTATUS @p nt_status met a file being
///         replaced or deleted, so that trying again finds the new file (or none). A real denial (an ACL, a
///         read-only file, a directory: STATUS_ACCESS_DENIED, STATUS_FILE_IS_A_DIRECTORY) and every other error,
///         ERROR_FILE_NOT_FOUND included, are final.
[[nodiscard]] constexpr bool is_replacement_race(const DWORD error, const std::uint32_t nt_status) noexcept {
    return (error == ERROR_ACCESS_DENIED) && ((nt_status == kStatusFileDeleted) || (nt_status == kStatusDeletePending));
}

/// ntdll's RtlGetLastNtStatus, which every Windows NT exports but the SDK does not declare: the calling thread's
/// last NTSTATUS.
using LastNtStatusFunction = LONG(WINAPI*)();

/// @return RtlGetLastNtStatus, looked up once (ntdll is loaded in every process), or nullptr if it is missing.
///         Get it before the call whose status it is to read: the first lookup makes Windows calls of its own.
[[nodiscard]] inline LastNtStatusFunction last_nt_status_function() noexcept {
    // Deviation (MISRA C++:2023 Rules 8.2.4, 8.2.5): GetProcAddress returns a generic function pointer
    // (FARPROC), converted with reinterpret_cast to the function's real type.
    static const LastNtStatusFunction function{[]() noexcept {
        const HMODULE ntdll{::GetModuleHandleW(L"ntdll.dll")};
        return (ntdll != nullptr)
                   ? reinterpret_cast<LastNtStatusFunction>(::GetProcAddress(ntdll, "RtlGetLastNtStatus"))
                   : nullptr;
    }()};
    return function;
}

/// The last NTSTATUS through @p function (from last_nt_status_function()), or 0 without it.
[[nodiscard]] inline std::uint32_t last_nt_status(const LastNtStatusFunction function) noexcept {
    return (function != nullptr) ? static_cast<std::uint32_t>(function()) : 0U;
}

}  // namespace detail
}  // namespace takt

#endif  // TAKT_SRC_DETAIL_WIN32_STATUS_HPP
