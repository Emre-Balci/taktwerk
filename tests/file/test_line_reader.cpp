#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <thread>
#include <vector>

#include "takt/containers/span.hpp"
#include "takt/core/status.hpp"
#include "takt/file/file.hpp"
#include "takt/file/line_reader.hpp"
#include "takt/file/whole_file.hpp"
#include "temp_directory.hpp"
#include "test_framework.hpp"
#include "test_platform.hpp"

namespace {

/// Reads every line of @p text, which is written to a file first.
template <std::size_t BufferSize>
std::vector<std::string> read_lines(const test::TempDirectory& directory, const std::string& text,
                                    takt::Status& status) {
    const std::string path{directory.entry("lines")};
    const takt::Span<const std::uint8_t> bytes{reinterpret_cast<const std::uint8_t*>(text.data()), text.size()};
    std::vector<std::string> lines{};
    status = takt::write_file(path.c_str(), bytes, 0x1A4U);
    takt::File file{};
    if (takt::is_ok(status)) {
        status = file.open(path.c_str(), takt::FileOptions{});
    }
    if (takt::is_ok(status)) {
        takt::LineReader<BufferSize> reader{file};
        takt::Span<const char> line{};
        for (std::uint32_t count{0U}; (count < 100'000U) && reader.next(line); ++count) {
            lines.emplace_back(line.data(), line.size());
            if (reader.line_number() != lines.size()) {
                lines.emplace_back("<wrong line number>");
            }
        }
        status = reader.status();
    }
    return lines;
}

}  // namespace

TEST_CASE(line_reader_line_endings) {
    const test::TempDirectory directory{};
    REQUIRE(directory.valid());
    takt::Status status{takt::Status::kOk};

    CHECK((read_lines<64U>(directory, "a\nbb\r\nccc", status) == std::vector<std::string>{"a", "bb", "ccc"}));
    CHECK(takt::is_ok(status));
    CHECK((read_lines<64U>(directory, "a\n\n\nb\n", status) == std::vector<std::string>{"a", "", "", "b"}));
    CHECK(read_lines<64U>(directory, "", status).empty());
    CHECK(takt::is_ok(status));
    CHECK((read_lines<64U>(directory, "\n", status) == std::vector<std::string>{""}));
    // A "\r" that does not precede "\n" belongs to the line, and so does a NUL.
    CHECK((read_lines<64U>(directory, "a\rb\r\r\n", status) == std::vector<std::string>{"a\rb\r"}));
    CHECK((read_lines<64U>(directory, std::string{"x\0y\n", 4U}, status) ==
           std::vector<std::string>{std::string{"x\0y", 3U}}));
}

TEST_CASE(line_reader_line_length_limit) {
    const test::TempDirectory directory{};
    REQUIRE(directory.valid());
    takt::Status status{takt::Status::kOk};
    static_assert(takt::LineReader<8U>::kMaxLineLength == 7U, "BufferSize - 1");

    // Exactly kMaxLineLength bytes before the "\n" fit, a "\r" included; one more does not.
    CHECK((read_lines<8U>(directory, "1234567\n12345\r\nend", status) ==
           std::vector<std::string>{"1234567", "12345", "end"}));
    CHECK(takt::is_ok(status));
    CHECK((read_lines<8U>(directory, "1234567", status) == std::vector<std::string>{"1234567"}));
    CHECK(takt::is_ok(status));

    const std::vector<std::string> lines{read_lines<8U>(directory, "ok\n12345678\nnever", status)};
    CHECK((lines == std::vector<std::string>{"ok"}));
    CHECK(status == takt::Status::kOutOfRange);  // Line 2 is too long.
    CHECK((read_lines<8U>(directory, "123456\r\n", status) == std::vector<std::string>{"123456"}));
    CHECK(read_lines<8U>(directory, "1234567\r\n", status).empty());
    CHECK(status == takt::Status::kOutOfRange);
    CHECK(read_lines<8U>(directory, "12345678", status).empty());  // Also without a final "\n".
    CHECK(status == takt::Status::kOutOfRange);
}

TEST_CASE(line_reader_many_lines_across_refills) {
    const test::TempDirectory directory{};
    REQUIRE(directory.valid());
    std::vector<std::string> expected{};
    std::string text{};
    for (std::size_t i{0U}; i < 2000U; ++i) {
        std::string line((i * 37U) % 200U, static_cast<char>('a' + static_cast<char>(i % 26U)));
        line += std::to_string(i);
        text += line;
        text += ((i % 3U) == 0U) ? "\r\n" : "\n";
        expected.push_back(line);
    }
    takt::Status status{takt::Status::kOk};
    CHECK(read_lines<256U>(directory, text, status) == expected);
    CHECK(takt::is_ok(status));
    CHECK(read_lines<4096U>(directory, text, status) == expected);
    CHECK(takt::is_ok(status));
}

TEST_CASE(line_reader_from_a_pipe_in_pieces) {
    takt::NativeHandle read_end{takt::kInvalidNativeHandle};
    takt::NativeHandle write_end{takt::kInvalidNativeHandle};
    REQUIRE(test::create_pipe(read_end, write_end));
    takt::File input{};
    REQUIRE(takt::is_ok(input.adopt(read_end)));

    // The writer sends the text a few bytes at a time, splitting lines and "\r\n" pairs.
    const std::string text{"first line\r\nsecond\nthird line is longer\r\n\nlast"};
    std::thread writer{[&text, write_end]() {
        for (std::size_t offset{0U}; offset < text.size(); offset += 3U) {
            const std::size_t count{((text.size() - offset) < 3U) ? (text.size() - offset) : 3U};
            if (!test::write_native(write_end, text.data() + offset, count)) {
                break;  // The test then sees the text cut short.
            }
            std::this_thread::yield();
        }
        static_cast<void>(test::close_native(write_end));
    }};

    takt::LineReader<32U> reader{input};
    std::vector<std::string> lines{};
    takt::Span<const char> line{};
    for (std::uint32_t count{0U}; (count < 100U) && reader.next(line); ++count) {
        lines.emplace_back(line.data(), line.size());
    }
    writer.join();
    CHECK((lines == std::vector<std::string>{"first line", "second", "third line is longer", "", "last"}));
    CHECK(takt::is_ok(reader.status()));
    CHECK(reader.line_number() == 5U);
    CHECK(!reader.next(line));  // Stays at the end.
    CHECK(line.empty());
}

TEST_CASE(line_reader_reports_read_errors) {
    takt::File closed{};
    takt::LineReader<16U> reader{closed};
    takt::Span<const char> line{};
    CHECK(!reader.next(line));
    CHECK(reader.status() == takt::Status::kInvalidArgument);
    CHECK(reader.line_number() == 0U);
    CHECK(!reader.next(line));  // Once false, always false.
}
