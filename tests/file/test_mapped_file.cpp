#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <utility>

#include "takt/containers/span.hpp"
#include "takt/core/status.hpp"
#include "takt/file/file.hpp"
#include "takt/file/mapped_file.hpp"
#include "takt/file/whole_file.hpp"
#include "temp_directory.hpp"
#include "test_framework.hpp"

namespace {

/// 10000 bytes: byte i holds i % 251, so every offset is recognisable.
std::string pattern_contents() {
    std::string text(10000U, '\0');
    for (std::size_t i{0U}; i < text.size(); ++i) {
        text[i] = static_cast<char>(i % 251U);
    }
    return text;
}

takt::Span<const std::uint8_t> bytes_of(const std::string& text) {
    return takt::Span<const std::uint8_t>{reinterpret_cast<const std::uint8_t*>(text.data()), text.size()};
}

std::string text_of(const takt::Span<const std::uint8_t> bytes) {
    return std::string{reinterpret_cast<const char*>(bytes.data()), bytes.size()};
}

std::string contents_of(const std::string& path) {
    std::array<std::uint8_t, 16384U> buffer{};
    const takt::Result<std::size_t> count{takt::read_file(path.c_str(), buffer)};
    return count.has_value() ? text_of(takt::Span<const std::uint8_t>{buffer.data(), count.value()})
                             : std::string{"<error>"};
}

takt::MapOptions options(const takt::MapMode mode, const std::uint64_t offset, const std::uint64_t length) {
    takt::MapOptions result{};
    result.mode = mode;
    result.offset = offset;
    result.length = length;
    return result;
}

}  // namespace

TEST_CASE(mapped_file_read_only_ranges) {
    const test::TempDirectory directory{};
    REQUIRE(directory.valid());
    const std::string path{directory.entry("reference")};
    const std::string contents{pattern_contents()};
    REQUIRE(takt::is_ok(takt::write_file(path.c_str(), bytes_of(contents), 0x1A4U)));

    takt::MappedFile whole{};
    CHECK(!whole.is_mapped());
    CHECK(whole.bytes().empty());
    REQUIRE(takt::is_ok(whole.map(path.c_str(), takt::MapOptions{})));
    CHECK(whole.is_mapped());
    CHECK(whole.mode() == takt::MapMode::kReadOnly);
    CHECK(whole.size() == contents.size());
    CHECK(text_of(whole.bytes()) == contents);
    CHECK(whole.writable_bytes().empty());                                                 // Read-only.
    CHECK(whole.map(path.c_str(), takt::MapOptions{}) == takt::Status::kInvalidArgument);  // Already mapped.

    // An offset that is not a multiple of the page size: bytes() still starts exactly there.
    takt::MappedFile part{};
    REQUIRE(takt::is_ok(part.map(path.c_str(), options(takt::MapMode::kReadOnly, 5000U, 100U))));
    CHECK(text_of(part.bytes()) == contents.substr(5000U, 100U));
    takt::MappedFile tail{};
    REQUIRE(takt::is_ok(tail.map(path.c_str(), options(takt::MapMode::kReadOnly, 9999U, 0U))));
    CHECK(text_of(tail.bytes()) == contents.substr(9999U));

    // The range must lie inside the file.
    takt::MappedFile outside{};
    CHECK(outside.map(path.c_str(), options(takt::MapMode::kReadOnly, 10001U, 0U)) == takt::Status::kOutOfRange);
    CHECK(outside.map(path.c_str(), options(takt::MapMode::kReadOnly, 9000U, 1001U)) == takt::Status::kOutOfRange);
    CHECK(outside.map(path.c_str(), options(takt::MapMode::kReadOnly, 1U, UINT64_MAX)) == takt::Status::kOutOfRange);
    CHECK(!outside.is_mapped());
    // The end of the file is a valid, empty range.
    CHECK(takt::is_ok(outside.map(path.c_str(), options(takt::MapMode::kReadOnly, 10000U, 0U))));
    CHECK(outside.is_mapped());
    CHECK(outside.size() == 0U);

    CHECK(takt::is_ok(whole.unmap()));
    CHECK(!whole.is_mapped());
    CHECK(whole.bytes().empty());
    CHECK(takt::is_ok(whole.unmap()));  // Idempotent.
}

TEST_CASE(mapped_file_errors) {
    const test::TempDirectory directory{};
    REQUIRE(directory.valid());
    const std::string path{directory.entry("file")};
    REQUIRE(takt::is_ok(takt::write_file(path.c_str(), bytes_of("contents"), 0x1A4U)));

    takt::MappedFile mapping{};
    CHECK(mapping.map(nullptr, takt::MapOptions{}) == takt::Status::kInvalidArgument);
    CHECK(mapping.map(directory.entry("missing").c_str(), takt::MapOptions{}) == takt::Status::kNotFound);
    CHECK(mapping.map(directory.path().c_str(), takt::MapOptions{}) == takt::Status::kInvalidArgument);
    CHECK(mapping.map(path.c_str(), options(static_cast<takt::MapMode>(7U), 0U, 0U)) == takt::Status::kInvalidArgument);

    const takt::File closed{};
    CHECK(mapping.map(closed, takt::MapOptions{}) == takt::Status::kInvalidArgument);

    // The descriptor's access mode must allow the mapping.
    takt::File read_only{};
    REQUIRE(takt::is_ok(read_only.open(path.c_str(), takt::FileOptions{})));
    CHECK(mapping.map(read_only, options(takt::MapMode::kReadWrite, 0U, 0U)) == takt::Status::kPermissionDenied);
    takt::FileOptions write_access{};
    write_access.access = takt::FileAccess::kWriteOnly;
    takt::File write_only{};
    REQUIRE(takt::is_ok(write_only.open(path.c_str(), write_access)));
    CHECK(mapping.map(write_only, takt::MapOptions{}) == takt::Status::kPermissionDenied);
    CHECK(!mapping.is_mapped());

    // Operations other than unmap() need a mapping.
    CHECK(mapping.sync() == takt::Status::kInvalidArgument);
    CHECK(mapping.lock() == takt::Status::kInvalidArgument);
    CHECK(mapping.unlock() == takt::Status::kInvalidArgument);
    CHECK(mapping.advise(takt::MappedFile::Advice::kRandom) == takt::Status::kInvalidArgument);
    CHECK(takt::is_ok(mapping.unmap()));

    // A copy-on-write mapping needs only read access.
    CHECK(takt::is_ok(mapping.map(read_only, options(takt::MapMode::kCopyOnWrite, 0U, 0U))));
}

TEST_CASE(mapped_file_empty_file) {
    const test::TempDirectory directory{};
    REQUIRE(directory.valid());
    const std::string path{directory.entry("empty")};
    REQUIRE(takt::is_ok(takt::write_file(path.c_str(), takt::Span<const std::uint8_t>{}, 0x1A4U)));

    takt::MappedFile mapping{};
    CHECK(takt::is_ok(mapping.map(path.c_str(), takt::MapOptions{})));
    CHECK(mapping.is_mapped());
    CHECK(mapping.bytes().empty());
    CHECK(takt::is_ok(mapping.sync()));
    CHECK(takt::is_ok(mapping.lock()));
    CHECK(takt::is_ok(mapping.unlock()));
    CHECK(takt::is_ok(mapping.advise(takt::MappedFile::Advice::kWillNeed)));
    CHECK(takt::is_ok(mapping.unmap()));
    CHECK(!mapping.is_mapped());
}

TEST_CASE(mapped_file_write_modes) {
    const test::TempDirectory directory{};
    REQUIRE(directory.valid());
    const std::string path{directory.entry("state")};
    REQUIRE(takt::is_ok(takt::write_file(path.c_str(), bytes_of("0123456789"), 0x1A4U)));

    // Copy-on-write: the mapping changes, the file does not.
    takt::MappedFile private_copy{};
    REQUIRE(takt::is_ok(private_copy.map(path.c_str(), options(takt::MapMode::kCopyOnWrite, 0U, 0U))));
    REQUIRE(private_copy.writable_bytes().size() == 10U);
    private_copy.writable_bytes()[0U] = static_cast<std::uint8_t>('X');
    CHECK(text_of(private_copy.bytes()) == "X123456789");
    CHECK(takt::is_ok(private_copy.sync()));  // Nothing to write back.
    CHECK(contents_of(path) == "0123456789");

    // Read-write: changes reach the file.
    takt::MappedFile shared{};
    REQUIRE(takt::is_ok(shared.map(path.c_str(), options(takt::MapMode::kReadWrite, 2U, 3U))));
    CHECK(shared.mode() == takt::MapMode::kReadWrite);
    REQUIRE(shared.writable_bytes().size() == 3U);
    static_cast<void>(std::memcpy(shared.writable_bytes().data(), "abc", 3U));
    CHECK(takt::is_ok(shared.sync()));
    CHECK(contents_of(path) == "01abc56789");
    CHECK(takt::is_ok(shared.unmap()));
}

TEST_CASE(mapped_file_create_state_block) {
    const test::TempDirectory directory{};
    REQUIRE(directory.valid());
    const std::string path{directory.entry("block")};

    takt::MappedFile block{};
    CHECK(block.create(nullptr, 64U, 0x1A4U) == takt::Status::kInvalidArgument);
    CHECK(block.create(path.c_str(), 64U, 0x1000U) == takt::Status::kInvalidArgument);
    REQUIRE(takt::is_ok(block.create(path.c_str(), 64U, 0x180U)));
    CHECK(block.mode() == takt::MapMode::kReadWrite);
    REQUIRE(block.size() == 64U);
    bool zeros{true};
    for (const std::uint8_t byte : block.bytes()) {
        zeros = zeros && (byte == 0U);
    }
    CHECK(zeros);
    CHECK(block.create(path.c_str(), 64U, 0x1A4U) == takt::Status::kInvalidArgument);  // Already mapped.
    static_cast<void>(std::memcpy(block.writable_bytes().data(), "persisted", 9U));
    CHECK(takt::is_ok(block.sync()));
    CHECK(takt::is_ok(block.unmap()));
    CHECK(contents_of(path).substr(0U, 9U) == "persisted");
    CHECK(contents_of(path).size() == 64U);

    // An existing file is resized to exactly the requested size and keeps its leading contents.
    REQUIRE(takt::is_ok(block.create(path.c_str(), 16U, 0x1A4U)));
    CHECK(block.size() == 16U);
    CHECK(text_of(block.bytes().first(9U)) == "persisted");
    CHECK(takt::is_ok(block.unmap()));
    CHECK(takt::file_size(path.c_str()).value_or(0U) == 16U);

    REQUIRE(takt::is_ok(block.create(path.c_str(), 0U, 0x1A4U)));  // An empty block.
    CHECK(block.is_mapped());
    CHECK(block.size() == 0U);
}

TEST_CASE(mapped_file_lock_and_advise) {
    const test::TempDirectory directory{};
    REQUIRE(directory.valid());
    const std::string path{directory.entry("table")};
    REQUIRE(takt::is_ok(takt::write_file(path.c_str(), bytes_of(pattern_contents()), 0x1A4U)));

    takt::MappedFile mapping{};
    REQUIRE(takt::is_ok(mapping.map(path.c_str(), takt::MapOptions{})));
    // Locking 3 pages fits the default RLIMIT_MEMLOCK; a tighter limit is reported, never ignored.
    const takt::Status locked{mapping.lock()};
    CHECK(takt::is_ok(locked) || (locked == takt::Status::kResourceLimit) ||
          (locked == takt::Status::kPermissionDenied));
    CHECK(takt::is_ok(mapping.unlock()));
    CHECK(takt::is_ok(mapping.advise(takt::MappedFile::Advice::kNormal)));
    CHECK(takt::is_ok(mapping.advise(takt::MappedFile::Advice::kSequential)));
    CHECK(takt::is_ok(mapping.advise(takt::MappedFile::Advice::kRandom)));
    CHECK(takt::is_ok(mapping.advise(takt::MappedFile::Advice::kWillNeed)));
    CHECK(mapping.advise(static_cast<takt::MappedFile::Advice>(9U)) == takt::Status::kInvalidArgument);

    // MapOptions::lock: the same outcome as lock(), and on failure nothing stays mapped.
    takt::MapOptions lock_options{};
    lock_options.lock = true;
    takt::MappedFile locked_mapping{};
    const takt::Status mapped{locked_mapping.map(path.c_str(), lock_options)};
    CHECK(mapped == locked);
    CHECK(locked_mapping.is_mapped() == takt::is_ok(mapped));
}

TEST_CASE(mapped_file_move_and_lifetime) {
    const test::TempDirectory directory{};
    REQUIRE(directory.valid());
    const std::string path{directory.entry("data")};
    REQUIRE(takt::is_ok(takt::write_file(path.c_str(), bytes_of("lifetime"), 0x1A4U)));

    takt::File file{};
    REQUIRE(takt::is_ok(file.open(path.c_str(), takt::FileOptions{})));
    takt::MappedFile first{};
    REQUIRE(takt::is_ok(first.map(file, takt::MapOptions{})));
    // The mapping needs neither the descriptor nor the name.
    CHECK(takt::is_ok(file.close()));
    CHECK(takt::is_ok(takt::remove_file(path.c_str())));
    const takt::Span<const std::uint8_t> view{first.bytes()};
    CHECK(text_of(view) == "lifetime");

    // A move keeps the address, so spans obtained earlier stay valid.
    takt::MappedFile second{std::move(first)};
    CHECK(!first.is_mapped());  // NOLINT(bugprone-use-after-move,clang-analyzer-cplusplus.Move): moved-from state.
    CHECK(second.is_mapped());
    CHECK(second.bytes().data() == view.data());
    CHECK(text_of(view) == "lifetime");

    takt::MappedFile third{};
    const std::string other_path{directory.entry("other")};
    REQUIRE(takt::is_ok(takt::write_file(other_path.c_str(), bytes_of("other"), 0x1A4U)));
    REQUIRE(takt::is_ok(third.map(other_path.c_str(), takt::MapOptions{})));
    third = std::move(second);   // Unmaps "other" and takes over "lifetime".
    CHECK(!second.is_mapped());  // NOLINT(bugprone-use-after-move,clang-analyzer-cplusplus.Move): moved-from state.
    CHECK(text_of(third.bytes()) == "lifetime");
    CHECK(third.bytes().data() == view.data());
}
