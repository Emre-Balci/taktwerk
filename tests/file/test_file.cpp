#if !defined(_WIN32)
#include <sys/stat.h>
#endif

#include <array>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>
#include <utility>

#include "takt/containers/span.hpp"
#include "takt/core/config.hpp"
#include "takt/core/status.hpp"
#include "takt/file/file.hpp"
#if defined(_WIN32)
#include "detail/win32.hpp"
#include "detail/win32_status.hpp"
#endif
#include "temp_directory.hpp"
#include "test_framework.hpp"
#include "test_platform.hpp"

namespace {

using test::TempDirectory;

takt::Span<const std::uint8_t> bytes_of(const char* const text) {
    return takt::Span<const std::uint8_t>{reinterpret_cast<const std::uint8_t*>(text), std::strlen(text)};
}

takt::FileOptions options(const takt::FileAccess access, const takt::FileCreation creation) {
    takt::FileOptions result{};
    result.access = access;
    result.creation = creation;
    return result;
}

std::string read_all(const std::string& path) {
    takt::File file{};
    std::string text{};
    if (takt::is_ok(file.open(path.c_str(), takt::FileOptions{}))) {
        std::array<std::uint8_t, 256U> buffer{};
        const takt::Result<std::size_t> count{file.read(takt::Span<std::uint8_t>{buffer})};
        if (count.has_value()) {
            text.assign(reinterpret_cast<const char*>(buffer.data()), count.value());
        }
    }
    return text;
}

}  // namespace

TEST_CASE(file_open_modes) {
    const TempDirectory directory{};
    REQUIRE(directory.valid());
    const std::string path{directory.entry("data")};

    takt::File file{};
    CHECK(file.open(path.c_str(), takt::FileOptions{}) == takt::Status::kNotFound);
    CHECK(!file.is_open());
    CHECK(file.descriptor() == takt::kInvalidNativeHandle);
    CHECK(file.open(nullptr, takt::FileOptions{}) == takt::Status::kInvalidArgument);

    const takt::FileOptions create_new{options(takt::FileAccess::kWriteOnly, takt::FileCreation::kCreateNew)};
    REQUIRE(takt::is_ok(file.open(path.c_str(), create_new)));
    CHECK(file.is_open());
    CHECK(file.open(path.c_str(), create_new) == takt::Status::kInvalidArgument);  // Already open.

    takt::File second{};
    CHECK(second.open(path.c_str(), create_new) == takt::Status::kAlreadyExists);

    // Contradictory options are rejected before any system call.
    CHECK(second.open(path.c_str(), options(takt::FileAccess::kReadOnly, takt::FileCreation::kCreateOrTruncate)) ==
          takt::Status::kInvalidArgument);
    takt::FileOptions append_read_only{};
    append_read_only.append = true;
    CHECK(second.open(path.c_str(), append_read_only) == takt::Status::kInvalidArgument);
    takt::FileOptions bad_permissions{create_new};
    bad_permissions.permissions = 0x1000U;
    CHECK(second.open(directory.entry("other").c_str(), bad_permissions) == takt::Status::kInvalidArgument);
    CHECK(!second.is_open());
    CHECK(takt::is_ok(file.close()));
}

TEST_CASE(file_read_write_round_trip) {
    const TempDirectory directory{};
    REQUIRE(directory.valid());
    const std::string path{directory.entry("data")};

    takt::File file{};
    REQUIRE(takt::is_ok(
        file.open(path.c_str(), options(takt::FileAccess::kReadWrite, takt::FileCreation::kCreateOrTruncate))));
    CHECK(takt::is_ok(file.write_all(bytes_of("hello, file"))));
    CHECK(file.size().value_or(0U) == 11U);

    CHECK(file.seek(0, takt::SeekOrigin::kBegin).value_or(99U) == 0U);
    std::array<std::uint8_t, 5U> five{};
    CHECK(takt::is_ok(file.read_exact(takt::Span<std::uint8_t>{five})));
    CHECK(std::memcmp(five.data(), "hello", 5U) == 0);
    CHECK(file.seek(2, takt::SeekOrigin::kCurrent).value_or(0U) == 7U);
    CHECK(file.seek(-1, takt::SeekOrigin::kEnd).value_or(0U) == 10U);

    // End of file: read() returns 0, read_exact() reports kOutOfRange.
    CHECK(file.seek(0, takt::SeekOrigin::kEnd).value_or(0U) == 11U);
    std::array<std::uint8_t, 16U> big{};
    CHECK(file.read(takt::Span<std::uint8_t>{big}).value_or(99U) == 0U);
    CHECK(file.seek(0, takt::SeekOrigin::kBegin).has_value());
    CHECK(file.read_exact(takt::Span<std::uint8_t>{big}) == takt::Status::kOutOfRange);
    CHECK(takt::is_ok(file.read_exact(takt::Span<std::uint8_t>{})));  // Nothing to read.

    // Positional I/O leaves the file position alone.
    CHECK(file.seek(0, takt::SeekOrigin::kBegin).has_value());
    CHECK(takt::is_ok(file.write_all_at(bytes_of("HELLO"), 0U)));
    std::array<std::uint8_t, 4U> four{};
    CHECK(takt::is_ok(file.read_exact_at(takt::Span<std::uint8_t>{four}, 7U)));
    CHECK(std::memcmp(four.data(), "file", 4U) == 0);
    CHECK(file.read_at(takt::Span<std::uint8_t>{four}, 11U).value_or(99U) == 0U);
    CHECK(file.read_exact_at(takt::Span<std::uint8_t>{four}, 9U) == takt::Status::kOutOfRange);
    CHECK(file.read_at(takt::Span<std::uint8_t>{four}, ~std::uint64_t{0U}).status() == takt::Status::kOutOfRange);
    CHECK(file.seek(0, takt::SeekOrigin::kCurrent).value_or(99U) == 0U);

    CHECK(takt::is_ok(file.truncate(5U)));
    CHECK(file.size().value_or(0U) == 5U);
    CHECK(takt::is_ok(file.sync()));
    CHECK(takt::is_ok(file.sync_data()));
    CHECK(takt::is_ok(file.close()));
    CHECK(read_all(path) == "HELLO");
}

TEST_CASE(file_append_and_preallocate) {
    const TempDirectory directory{};
    REQUIRE(directory.valid());
    const std::string path{directory.entry("log")};

    takt::FileOptions append{options(takt::FileAccess::kReadWrite, takt::FileCreation::kCreateOrTruncate)};
    append.append = true;
    takt::File file{};
    REQUIRE(takt::is_ok(file.open(path.c_str(), append)));
    CHECK(takt::is_ok(file.write_all(bytes_of("ab"))));
    CHECK(file.seek(0, takt::SeekOrigin::kBegin).has_value());
    CHECK(takt::is_ok(file.write_all(bytes_of("cd"))));  // Still appended.
    CHECK(takt::is_ok(file.close()));
    CHECK(read_all(path) == "abcd");

    const takt::FileOptions existing{options(takt::FileAccess::kReadWrite, takt::FileCreation::kOpenExisting)};
    REQUIRE(takt::is_ok(file.open(path.c_str(), existing)));
    const takt::Status reserved{file.preallocate(4096U)};
    CHECK((reserved == takt::Status::kOk) || (reserved == takt::Status::kNotSupported));
    if (takt::is_ok(reserved)) {
        CHECK(file.size().value_or(0U) == 4096U);
    }
    CHECK(takt::is_ok(file.preallocate(0U)));
}

TEST_CASE(file_ownership_transfer) {
    std::array<takt::NativeHandle, 2U> pipe_ends{takt::kInvalidNativeHandle, takt::kInvalidNativeHandle};
    REQUIRE(test::create_pipe(pipe_ends[0U], pipe_ends[1U]));

    takt::File reader{};
    takt::File writer{};
    CHECK(reader.adopt(takt::kInvalidNativeHandle) == takt::Status::kInvalidArgument);
    REQUIRE(takt::is_ok(reader.adopt(pipe_ends[0U])));
    REQUIRE(takt::is_ok(writer.adopt(pipe_ends[1U])));
    CHECK(writer.adopt(pipe_ends[1U]) == takt::Status::kInvalidArgument);  // Already open.

    takt::File moved{std::move(writer)};
    CHECK(!writer.is_open());  // NOLINT: deliberately checks the moved-from state.
    CHECK(moved.descriptor() == pipe_ends[1U]);
    CHECK(takt::is_ok(moved.write_all(bytes_of("ping"))));

    takt::File assigned{};
    assigned = std::move(reader);
    std::array<std::uint8_t, 4U> received{};
    CHECK(takt::is_ok(assigned.read_exact(takt::Span<std::uint8_t>{received})));
    CHECK(std::memcmp(received.data(), "ping", 4U) == 0);

    const takt::NativeHandle raw{assigned.release()};
    CHECK(raw == pipe_ends[0U]);
    CHECK(!assigned.is_open());
    CHECK(assigned.release() == takt::kInvalidNativeHandle);
    CHECK(test::close_native(raw));
}

TEST_CASE(file_closed_handle) {
    takt::File file{};
    std::array<std::uint8_t, 4U> buffer{};
    CHECK(file.read(takt::Span<std::uint8_t>{buffer}).status() == takt::Status::kInvalidArgument);
    CHECK(file.write(bytes_of("x")).status() == takt::Status::kInvalidArgument);
    CHECK(file.read_exact(takt::Span<std::uint8_t>{buffer}) == takt::Status::kInvalidArgument);
    CHECK(file.write_all(bytes_of("x")) == takt::Status::kInvalidArgument);
    CHECK(file.seek(0, takt::SeekOrigin::kBegin).status() == takt::Status::kInvalidArgument);
    CHECK(file.size().status() == takt::Status::kInvalidArgument);
    CHECK(file.truncate(0U) == takt::Status::kInvalidArgument);
    CHECK(file.sync() == takt::Status::kInvalidArgument);
    CHECK(takt::is_ok(file.close()));
    CHECK(takt::is_ok(file.close()));
}

TEST_CASE(file_system_operations) {
    const TempDirectory directory{};
    REQUIRE(directory.valid());
    const std::string first{directory.entry("first")};
    const std::string second{directory.entry("second")};
    const std::string folder{directory.entry("folder")};

    CHECK(!takt::file_exists(first.c_str()).value_or(true));
    CHECK(takt::file_size(first.c_str()).status() == takt::Status::kNotFound);
    CHECK(takt::remove_file(first.c_str()) == takt::Status::kNotFound);

    takt::FileOptions create{options(takt::FileAccess::kWriteOnly, takt::FileCreation::kCreateNew)};
    create.permissions = 0600U;
    takt::File file{};
    REQUIRE(takt::is_ok(file.open(first.c_str(), create)));
    CHECK(takt::is_ok(file.write_all(bytes_of("new"))));
    CHECK(takt::is_ok(file.close()));
    REQUIRE(takt::is_ok(file.open(second.c_str(), create)));
    CHECK(takt::is_ok(file.write_all(bytes_of("old contents"))));
    CHECK(takt::is_ok(file.close()));

#if !defined(_WIN32)  // Windows has no permission bits.
    struct stat info{};
    REQUIRE(::stat(first.c_str(), &info) == 0);
    CHECK((info.st_mode & 0777U) == 0600U);
#endif
    CHECK(takt::file_exists(first.c_str()).value_or(false));
    CHECK(takt::file_size(first.c_str()).value_or(0U) == 3U);

    // rename_file atomically replaces an existing target.
    CHECK(takt::is_ok(takt::rename_file(first.c_str(), second.c_str())));
    CHECK(!takt::file_exists(first.c_str()).value_or(true));
    CHECK(read_all(second) == "new");
    CHECK(takt::rename_file(first.c_str(), second.c_str()) == takt::Status::kNotFound);

    CHECK(takt::is_ok(takt::create_directory(folder.c_str(), 0755U)));
    CHECK(takt::create_directory(folder.c_str(), 0755U) == takt::Status::kAlreadyExists);
    CHECK(takt::file_exists(folder.c_str()).value_or(false));
    CHECK(takt::file_size(folder.c_str()).status() == takt::Status::kInvalidArgument);
    CHECK(takt::is_ok(takt::sync_directory(folder.c_str())));
    CHECK(takt::sync_directory(second.c_str()) == takt::Status::kInvalidArgument);  // Not a directory.
    CHECK(!takt::file_exists((second + "/below").c_str()).value_or(true));

    CHECK(takt::is_ok(takt::remove_file(second.c_str())));
    CHECK(takt::remove_file(nullptr) == takt::Status::kInvalidArgument);
    CHECK(takt::file_exists(nullptr).status() == takt::Status::kInvalidArgument);
}

// As with unlink(2), the name goes at once while the file is open (on Windows where remove_file has
// POSIX semantics, as on NTFS), and the open File keeps the old file.
TEST_CASE(file_remove_while_open) {
    const TempDirectory directory{};
    REQUIRE(directory.valid());
    const std::string path{directory.entry("open")};
    const takt::FileOptions create{options(takt::FileAccess::kReadWrite, takt::FileCreation::kCreateNew)};
    takt::File old_file{};
    REQUIRE(takt::is_ok(old_file.open(path.c_str(), create)));
    CHECK(takt::is_ok(old_file.write_all(bytes_of("old contents"))));

    CHECK(takt::is_ok(takt::remove_file(path.c_str())));
    CHECK(!takt::file_exists(path.c_str()).value_or(true));
    CHECK(takt::remove_file(path.c_str()) == takt::Status::kNotFound);

    // The name is free for a new file while the old one is still open.
    takt::File new_file{};
    REQUIRE(takt::is_ok(new_file.open(path.c_str(), create)));
    CHECK(takt::is_ok(new_file.write_all(bytes_of("new"))));
    CHECK(takt::is_ok(new_file.close()));
    CHECK(read_all(path) == "new");

    std::array<std::uint8_t, 32U> buffer{};
    const takt::Result<std::size_t> count{old_file.read_at(takt::Span<std::uint8_t>{buffer}, 0U)};
    REQUIRE(count.has_value());
    const std::string old_contents{reinterpret_cast<const char*>(buffer.data()), count.value()};
    CHECK(old_contents == "old contents");
    CHECK(takt::is_ok(old_file.close()));
}

#if defined(_WIN32)
// File::open() tries CreateFileW() again only where an open met a file being replaced (a concurrent rename that
// deleted the old file): every other failure, a real denial and a missing file included, is final at once.
TEST_CASE(file_open_retries_only_a_replacement_race) {
    CHECK(takt::detail::is_replacement_race(ERROR_ACCESS_DENIED, takt::detail::kStatusFileDeleted));
    CHECK(takt::detail::is_replacement_race(ERROR_ACCESS_DENIED, takt::detail::kStatusDeletePending));
    CHECK(!takt::detail::is_replacement_race(ERROR_ACCESS_DENIED, 0xC0000022U));   // STATUS_ACCESS_DENIED
    CHECK(!takt::detail::is_replacement_race(ERROR_ACCESS_DENIED, 0xC00000BAU));   // STATUS_FILE_IS_A_DIRECTORY
    CHECK(!takt::detail::is_replacement_race(ERROR_ACCESS_DENIED, 0U));            // No NTSTATUS
    CHECK(!takt::detail::is_replacement_race(ERROR_FILE_NOT_FOUND, 0xC0000034U));  // STATUS_OBJECT_NAME_NOT_FOUND
    CHECK(!takt::detail::is_replacement_race(ERROR_SHARING_VIOLATION, 0xC0000043U));
    CHECK(!takt::detail::is_replacement_race(ERROR_FILE_NOT_FOUND, takt::detail::kStatusFileDeleted));

    // The NTSTATUS is found and read: a missing file is STATUS_OBJECT_NAME_NOT_FOUND.
    const takt::detail::LastNtStatusFunction nt_status{takt::detail::last_nt_status_function()};
    REQUIRE(nt_status != nullptr);
    const TempDirectory directory{};
    REQUIRE(directory.valid());
    const std::string missing{directory.entry("missing")};
    takt::detail::WidePath wide{};
    REQUIRE(takt::is_ok(wide.assign(missing.c_str())));
    const HANDLE handle{::CreateFileW(wide.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                                      FILE_ATTRIBUTE_NORMAL, nullptr)};
    CHECK(handle == INVALID_HANDLE_VALUE);
    CHECK(takt::detail::last_nt_status(nt_status) == 0xC0000034U);

    // A missing file and a directory are reported as before.
    takt::File file{};
    CHECK(file.open(missing.c_str(), takt::FileOptions{}) == takt::Status::kNotFound);
    CHECK(file.open(directory.path().c_str(), takt::FileOptions{}) == takt::Status::kInvalidArgument);
}
#endif
