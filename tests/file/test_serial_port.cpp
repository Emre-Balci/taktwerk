#if !defined(_WIN32)
#include <fcntl.h>
#include <poll.h>
#include <stdlib.h>  // NOLINT(modernize-deprecated-headers): POSIX posix_openpt, grantpt, ptsname
#include <unistd.h>
#endif

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "takt/containers/span.hpp"
#include "takt/core/config.hpp"
#include "takt/core/status.hpp"
#include "takt/file/serial_port.hpp"
#include "takt/time/clock.hpp"
#include "takt/time/deadline.hpp"
#include "test_framework.hpp"
#include "test_platform.hpp"
#if defined(_WIN32)
#include "detail/overlapped_io.hpp"
#endif

using namespace std::chrono_literals;

namespace {

takt::Span<const std::uint8_t> bytes_of(const std::string& text) {
    return takt::Span<const std::uint8_t>{reinterpret_cast<const std::uint8_t*>(text.data()), text.size()};
}

#if !defined(_WIN32)
/// A pseudo-terminal pair: SerialPort opens the slave side, and the test plays the device on the
/// master side.
class PseudoTerminal final {
public:
    PseudoTerminal() : master_{::posix_openpt(O_RDWR | O_NOCTTY | O_CLOEXEC)} {
        if ((master_ >= 0) && (::grantpt(master_) == 0) && (::unlockpt(master_) == 0)) {
            std::array<char, 128U> name{};
            if (::ptsname_r(master_, name.data(), name.size()) == 0) {
                slave_path_ = name.data();
            }
        }
    }
    ~PseudoTerminal() {
        close_master();
    }
    PseudoTerminal(const PseudoTerminal&) = delete;
    PseudoTerminal& operator=(const PseudoTerminal&) = delete;
    PseudoTerminal(PseudoTerminal&&) = delete;
    PseudoTerminal& operator=(PseudoTerminal&&) = delete;

    [[nodiscard]] bool valid() const {
        return !slave_path_.empty();
    }
    [[nodiscard]] const char* slave_path() const {
        return slave_path_.c_str();
    }

    /// The device sends @p text.
    [[nodiscard]] bool send(const std::string& text) const {
        return ::write(master_, text.data(), text.size()) == static_cast<ssize_t>(text.size());
    }

    /// Collects what the port sent, until @p count bytes arrived or 1 s passed.
    [[nodiscard]] std::string receive(const std::size_t count) const {
        std::string text{};
        const takt::Deadline deadline{takt::Deadline::after(1s)};
        while ((text.size() < count) && (!deadline.expired())) {
            pollfd entry{master_, POLLIN, 0};
            if (::poll(&entry, 1U, 10) > 0) {
                std::array<char, 256U> buffer{};
                const ssize_t got{::read(master_, buffer.data(), buffer.size())};
                if (got <= 0) {
                    break;
                }
                text.append(buffer.data(), static_cast<std::size_t>(got));
            }
        }
        return text;
    }

    /// Reads what the port sends and drops it, until @p count bytes arrived or none came for 1 s.
    /// @return the number of bytes that arrived.
    [[nodiscard]] std::size_t consume(const std::size_t count) const {
        std::size_t total{0U};
        bool more{true};
        while (more && (total < count)) {
            pollfd entry{master_, POLLIN, 0};
            std::array<char, 4096U> buffer{};
            const ssize_t got{(::poll(&entry, 1U, 1000) > 0) ? ::read(master_, buffer.data(), buffer.size()) : 0};
            more = got > 0;
            total += more ? static_cast<std::size_t>(got) : 0U;
        }
        return total;
    }

    /// The device goes away.
    void close_master() {
        if (master_ >= 0) {
            static_cast<void>(::close(master_));
            master_ = -1;
        }
    }

private:
    int master_{-1};
    std::string slave_path_;
};

/// Reads from @p port until @p count bytes arrived or the deadline passed.
std::string read_text(takt::SerialPort& port, const std::size_t count, const takt::Deadline& deadline) {
    std::string text{};
    std::array<std::uint8_t, 64U> buffer{};
    for (std::uint32_t round{0U}; (round < 1000U) && (text.size() < count); ++round) {
        const takt::Result<std::size_t> got{port.read(buffer, deadline)};
        if (!got.has_value()) {
            break;
        }
        text.append(reinterpret_cast<const char*>(buffer.data()), got.value());
    }
    return text;
}

/// Waits up to 1 s until @p port has received data, without reading it.
bool wait_for_input(const takt::SerialPort& port) {
    pollfd entry{port.descriptor(), POLLIN, 0};
    return ::poll(&entry, 1U, 1000) > 0;
}
#else
/// A connected pair of named-pipe handles, both opened for overlapped I/O. Windows has no
/// pseudo-terminal for COM ports, so the tests drive the overlapped reads and writes that SerialPort
/// makes through a pipe: one end stands for the port, and the test plays the device on the other.
class OverlappedPipe final {
public:
    static constexpr DWORD kBufferSize{4096U};

    OverlappedPipe() {
        static std::uint32_t next{0U};
        const std::wstring name{L"\\\\.\\pipe\\takt_test_" + std::to_wstring(test::process_id()) + L"_" +
                                std::to_wstring(next)};
        ++next;
        device_ =
            ::CreateNamedPipeW(name.c_str(), PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE,
                               PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS, 1U,
                               kBufferSize, kBufferSize, 0U, nullptr);
        port_ = ::CreateFileW(name.c_str(), GENERIC_READ | GENERIC_WRITE, 0U, nullptr, OPEN_EXISTING,
                              FILE_FLAG_OVERLAPPED, nullptr);
        port_event_ = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
        device_event_ = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if ((device_ != INVALID_HANDLE_VALUE) && (port_ != INVALID_HANDLE_VALUE) && (device_event_ != nullptr)) {
            // The port end is connected already: ConnectNamedPipe() then reports ERROR_PIPE_CONNECTED.
            OVERLAPPED overlapped{};
            overlapped.hEvent = device_event_;
            connected_ =
                (::ConnectNamedPipe(device_, &overlapped) != FALSE) || (::GetLastError() == ERROR_PIPE_CONNECTED);
        }
    }
    ~OverlappedPipe() {
        close_device();
        for (const HANDLE handle : {port_, port_event_, device_event_}) {
            if ((handle != nullptr) && (handle != INVALID_HANDLE_VALUE)) {
                static_cast<void>(::CloseHandle(handle));
            }
        }
    }
    OverlappedPipe(const OverlappedPipe&) = delete;
    OverlappedPipe& operator=(const OverlappedPipe&) = delete;
    OverlappedPipe(OverlappedPipe&&) = delete;
    OverlappedPipe& operator=(OverlappedPipe&&) = delete;

    [[nodiscard]] bool valid() const {
        return connected_ && (port_event_ != nullptr);
    }

    /// One overlapped read on the port end, as SerialPort::read() makes it.
    [[nodiscard]] takt::Result<std::size_t> read(const takt::Span<std::uint8_t> buffer,
                                                 const takt::Deadline& deadline) const {
        return takt::detail::read_overlapped(port_, port_event_, buffer, deadline);
    }

    /// One overlapped write on the port end, as SerialPort::write_all() makes it.
    [[nodiscard]] takt::Result<std::size_t> write(const takt::Span<const std::uint8_t> data,
                                                  const takt::Deadline& deadline) const {
        return takt::detail::write_overlapped(port_, port_event_, data, deadline);
    }

    /// The device sends @p text.
    bool send(const std::string& text) const {
        const takt::Result<std::size_t> sent{
            takt::detail::write_overlapped(device_, device_event_, bytes_of(text), takt::Deadline::after(1s))};
        return sent.value_or(0U) == text.size();
    }

    /// Collects what the port sent, until @p count bytes arrived or 1 s passed.
    [[nodiscard]] std::string receive(const std::size_t count) const {
        std::string text{};
        std::array<std::uint8_t, 256U> buffer{};
        const takt::Deadline deadline{takt::Deadline::after(1s)};
        for (std::uint32_t round{0U}; (round < 100U) && (text.size() < count); ++round) {
            const takt::Result<std::size_t> got{
                takt::detail::read_overlapped(device_, device_event_, buffer, deadline)};
            if (!got.has_value()) {
                break;
            }
            text.append(reinterpret_cast<const char*>(buffer.data()), got.value());
        }
        return text;
    }

    /// The device goes away.
    void close_device() {
        if (device_ != INVALID_HANDLE_VALUE) {
            static_cast<void>(::CloseHandle(device_));
            device_ = INVALID_HANDLE_VALUE;
        }
    }

private:
    HANDLE device_{INVALID_HANDLE_VALUE};
    HANDLE port_{INVALID_HANDLE_VALUE};
    HANDLE port_event_{nullptr};
    HANDLE device_event_{nullptr};
    bool connected_{false};
};
#endif

}  // namespace

TEST_CASE(serial_port_open_errors) {
    takt::SerialPort port{};
    CHECK(!port.is_open());
    CHECK(port.descriptor() == takt::kInvalidNativeHandle);
    CHECK(port.open(nullptr, takt::SerialOptions{}) == takt::Status::kInvalidArgument);
#if defined(_WIN32)
    CHECK(port.open("COM255", takt::SerialOptions{}) == takt::Status::kNotFound);
    CHECK(port.open("NUL", takt::SerialOptions{}) == takt::Status::kInvalidArgument);  // Not a serial port.
    CHECK(port.open("\\\\.\\NUL", takt::SerialOptions{}) == takt::Status::kInvalidArgument);
#else
    CHECK(port.open("/nonexistent/ttyUSB9", takt::SerialOptions{}) == takt::Status::kNotFound);
    CHECK(port.open("/dev/null", takt::SerialOptions{}) == takt::Status::kInvalidArgument);  // Not a terminal.
#endif
    CHECK(!port.is_open());

    // Operations on a closed port.
    std::array<std::uint8_t, 4U> buffer{};
    CHECK(port.read(buffer, takt::Deadline{}).status() == takt::Status::kInvalidArgument);
    CHECK(port.write_all(buffer, takt::Deadline{}) == takt::Status::kInvalidArgument);
    CHECK(port.set_baud_rate(takt::BaudRate::k9600) == takt::Status::kInvalidArgument);
    CHECK(port.baud_rate().status() == takt::Status::kInvalidArgument);
    CHECK(port.drain() == takt::Status::kInvalidArgument);
    CHECK(port.discard_input() == takt::Status::kInvalidArgument);
    CHECK(port.discard_output() == takt::Status::kInvalidArgument);
    CHECK(takt::is_ok(port.close()));

#if !defined(_WIN32)
    const PseudoTerminal terminal{};
    REQUIRE(terminal.valid());
    CHECK(takt::is_ok(port.open(terminal.slave_path(), takt::SerialOptions{})));
    CHECK(port.open(terminal.slave_path(), takt::SerialOptions{}) == takt::Status::kInvalidArgument);
#endif
}

TEST_CASE(serial_port_baud_rates_from_bits_per_second) {
    CHECK(takt::baud_rate_from_bits_per_second(38'400U).value() == takt::BaudRate::k38400);
    CHECK(takt::baud_rate_from_bits_per_second(4'000'000U).value() == takt::BaudRate::k4000000);
    CHECK(takt::baud_rate_from_bits_per_second(12'345U).status() == takt::Status::kNotSupported);
}

// Opt-in: TAKT_TEST_SERIAL_PORT names a real serial port (e.g. "COM4" or "/dev/ttyUSB0"). The test
// opens it, changes and reads back the speed and waits for input, but sends nothing.
TEST_CASE(serial_port_device_from_environment) {
    const std::string name{test::environment("TAKT_TEST_SERIAL_PORT")};
    if (name.empty()) {
        return;
    }
    takt::SerialPort port{};
    REQUIRE(takt::is_ok(port.open(name.c_str(), takt::SerialOptions{})));
    CHECK(port.baud_rate().value_or(takt::BaudRate::k1200) == takt::BaudRate::k38400);
    CHECK(takt::is_ok(port.set_baud_rate(takt::BaudRate::k115200)));
    CHECK(port.baud_rate().value_or(takt::BaudRate::k1200) == takt::BaudRate::k115200);
    takt::SerialPort second{};
    CHECK(second.open(name.c_str(), takt::SerialOptions{}) == takt::Status::kResourceLimit);  // In use.

    std::array<std::uint8_t, 64U> buffer{};
    const takt::TimePoint start{takt::MonotonicClock::now()};
    const takt::Result<std::size_t> got{port.read(buffer, takt::Deadline::after(50ms))};
    CHECK(got.has_value() || (got.status() == takt::Status::kTimeout));
    if (!got.has_value()) {
        CHECK((takt::MonotonicClock::now() - start) >= 50ms);
    }
    CHECK(takt::is_ok(port.discard_input()));
    CHECK(takt::is_ok(port.discard_output()));
    CHECK(takt::is_ok(port.drain()));
    CHECK(takt::is_ok(port.close()));
}

#if !defined(_WIN32)

TEST_CASE(serial_port_raw_round_trip) {
    const PseudoTerminal terminal{};
    REQUIRE(terminal.valid());
    takt::SerialPort port{};
    REQUIRE(takt::is_ok(port.open(terminal.slave_path(), takt::SerialOptions{})));

    // Raw mode: "\r" is neither translated to "\n" nor expanded to "\r\n", and no echo comes back.
    const std::string command{"AT Z\r"};
    CHECK(takt::is_ok(port.write_all(bytes_of(command), takt::Deadline::after(1s))));
    CHECK(terminal.receive(command.size()) == command);
    // After the receive: on macOS, a pseudo-terminal drains only once its other end has read.
    CHECK(takt::is_ok(port.drain()));

    const std::string response{"41 0C 1A F8\r\r>"};
    CHECK(terminal.send(response));
    CHECK(read_text(port, response.size(), takt::Deadline::after(1s)) == response);

    // Every byte value passes through unchanged, including control characters (^C, ^S, ^Q, DEL).
    std::string all_bytes{};
    for (std::uint32_t value{0U}; value < 256U; ++value) {
        all_bytes.push_back(static_cast<char>(value));
    }
    CHECK(terminal.send(all_bytes));
    CHECK(read_text(port, all_bytes.size(), takt::Deadline::after(1s)) == all_bytes);
    CHECK(takt::is_ok(port.write_all(bytes_of(all_bytes), takt::Deadline::after(1s))));
    CHECK(terminal.receive(all_bytes.size()) == all_bytes);

    // An empty buffer reads nothing, and empty data writes nothing.
    CHECK(port.read(takt::Span<std::uint8_t>{}, takt::Deadline{}).value() == 0U);
    CHECK(takt::is_ok(port.write_all(takt::Span<const std::uint8_t>{}, takt::Deadline{})));
}

TEST_CASE(serial_port_read_timeout) {
    const PseudoTerminal terminal{};
    REQUIRE(terminal.valid());
    takt::SerialPort port{};
    REQUIRE(takt::is_ok(port.open(terminal.slave_path(), takt::SerialOptions{})));

    std::array<std::uint8_t, 16U> buffer{};
    const takt::TimePoint start{takt::MonotonicClock::now()};
    const takt::Result<std::size_t> silent{port.read(buffer, takt::Deadline::after(30ms))};
    const takt::Duration waited{takt::MonotonicClock::now() - start};
    CHECK(silent.status() == takt::Status::kTimeout);
    CHECK(waited >= 30ms);
    CHECK(waited < 1s);

    // An expired deadline still takes the bytes that have arrived.
    CHECK(terminal.send("OK"));
    REQUIRE(wait_for_input(port));
    const takt::Result<std::size_t> ready{port.read(buffer, takt::Deadline{})};
    CHECK(ready.has_value());
    CHECK(ready.value_or(0U) >= 1U);

    // Bytes received before discard_input() are dropped.
    CHECK(read_text(port, 1U, takt::Deadline::after(100ms)).size() <= 1U);  // Drain any rest of "OK".
    CHECK(terminal.send("stale"));
    REQUIRE(wait_for_input(port));
    CHECK(takt::is_ok(port.discard_input()));
    CHECK(port.read(buffer, takt::Deadline::after(20ms)).status() == takt::Status::kTimeout);
    CHECK(takt::is_ok(port.discard_output()));
}

TEST_CASE(serial_port_write_timeout) {
    const PseudoTerminal terminal{};
    REQUIRE(terminal.valid());
    takt::SerialPort port{};
    REQUIRE(takt::is_ok(port.open(terminal.slave_path(), takt::SerialOptions{})));

    // The device never reads, so the kernel buffers fill up and the write runs into its deadline.
    const std::vector<std::uint8_t> data(std::size_t{4U} * 1024U * 1024U, std::uint8_t{0x55U});
    const takt::TimePoint start{takt::MonotonicClock::now()};
    CHECK(port.write_all(takt::Span<const std::uint8_t>{data.data(), data.size()}, takt::Deadline::after(50ms)) ==
          takt::Status::kTimeout);
    CHECK((takt::MonotonicClock::now() - start) >= 50ms);
}

TEST_CASE(serial_port_long_write_keeps_going) {
    const PseudoTerminal terminal{};
    REQUIRE(terminal.valid());
    takt::SerialPort port{};
    REQUIRE(takt::is_ok(port.open(terminal.slave_path(), takt::SerialOptions{})));

    // Far more than the kernel buffers: the write waits for room thousands of times, and goes on after each wait.
    const std::vector<std::uint8_t> data(std::size_t{24U} * 1024U * 1024U, std::uint8_t{0x55U});
    std::size_t received{0U};
    std::thread device{[&terminal, &data, &received]() { received = terminal.consume(data.size()); }};
    CHECK(takt::is_ok(
        port.write_all(takt::Span<const std::uint8_t>{data.data(), data.size()}, takt::Deadline::after(60s))));
    device.join();
    CHECK(received == data.size());
}

TEST_CASE(serial_port_settings) {
    const PseudoTerminal terminal{};
    REQUIRE(terminal.valid());
    takt::SerialPort port{};
    takt::SerialOptions options{};
    options.baud_rate = takt::BaudRate::k115200;
    options.parity = takt::Parity::kEven;
    options.stop_bits = takt::StopBits::kTwo;
    options.flow_control = takt::FlowControl::kRtsCts;
#if defined(__APPLE__)
    // A pseudo-terminal of macOS and iOS keeps the parity.
    REQUIRE(takt::is_ok(port.open(terminal.slave_path(), options)));
    CHECK(takt::is_ok(port.close()));
#else
    // A pseudo-terminal of Linux accepts tcsetattr() but drops parity; the read-back check catches that.
    CHECK(port.open(terminal.slave_path(), options) == takt::Status::kNotSupported);
    CHECK(!port.is_open());
#endif

    options.parity = takt::Parity::kNone;
    REQUIRE(takt::is_ok(port.open(terminal.slave_path(), options)));
    CHECK(port.baud_rate().value() == takt::BaudRate::k115200);

#if defined(__APPLE__)
    // termios of macOS and iOS goes up to 230400 bit/s.
    CHECK(port.set_baud_rate(takt::BaudRate::k500000) == takt::Status::kNotSupported);
    CHECK(port.baud_rate().value() == takt::BaudRate::k115200);
#else
    CHECK(takt::is_ok(port.set_baud_rate(takt::BaudRate::k500000)));
    CHECK(port.baud_rate().value() == takt::BaudRate::k500000);
#endif
    CHECK(takt::is_ok(port.set_baud_rate(takt::BaudRate::k9600)));
    CHECK(port.baud_rate().value() == takt::BaudRate::k9600);
}

TEST_CASE(serial_port_exclusive_and_move) {
    const PseudoTerminal terminal{};
    REQUIRE(terminal.valid());
    takt::SerialPort first{};
    REQUIRE(takt::is_ok(first.open(terminal.slave_path(), takt::SerialOptions{})));

    // TIOCEXCL keeps a second handle out, except for processes with CAP_SYS_ADMIN. The pseudo-terminals
    // of macOS and iOS do not enforce it.
    takt::SerialPort second{};
#if !defined(__APPLE__)
    if (::geteuid() != 0U) {
        CHECK(second.open(terminal.slave_path(), takt::SerialOptions{}) == takt::Status::kResourceLimit);
        CHECK(!second.is_open());
    }
#endif

    takt::SerialPort moved{std::move(first)};
    CHECK(!first.is_open());  // NOLINT(bugprone-use-after-move,clang-analyzer-cplusplus.Move): moved-from state.
    CHECK(moved.is_open());
    takt::SerialPort assigned{};
    assigned = std::move(moved);
    CHECK(assigned.is_open());
    CHECK(takt::is_ok(assigned.close()));
    CHECK(!assigned.is_open());

    // Closed: the device can be opened again, also without exclusive access.
    takt::SerialOptions shared{};
    shared.exclusive = false;
    CHECK(takt::is_ok(second.open(terminal.slave_path(), shared)));
    takt::SerialPort third{};
    CHECK(takt::is_ok(third.open(terminal.slave_path(), shared)));
}

TEST_CASE(serial_port_reports_disconnect) {
    PseudoTerminal terminal{};
    REQUIRE(terminal.valid());
    takt::SerialPort port{};
    REQUIRE(takt::is_ok(port.open(terminal.slave_path(), takt::SerialOptions{})));

    terminal.close_master();  // Like unplugging a USB adapter.
    std::array<std::uint8_t, 16U> buffer{};
    CHECK(port.read(buffer, takt::Deadline::after(1s)).status() == takt::Status::kDisconnected);
    CHECK(port.write_all(buffer, takt::Deadline::after(1s)) == takt::Status::kDisconnected);
    CHECK(takt::is_ok(port.close()));
}

TEST_CASE(serial_port_every_baud_rate_on_a_pty) {
    const PseudoTerminal terminal{};
    REQUIRE(terminal.valid());
    takt::SerialPort port{};
    REQUIRE(takt::is_ok(port.open(terminal.slave_path(), takt::SerialOptions{})));
    constexpr std::array<takt::BaudRate, 21U> kRates{
        takt::BaudRate::k1200,    takt::BaudRate::k2400,    takt::BaudRate::k4800,    takt::BaudRate::k9600,
        takt::BaudRate::k19200,   takt::BaudRate::k38400,   takt::BaudRate::k57600,   takt::BaudRate::k115200,
        takt::BaudRate::k230400,  takt::BaudRate::k460800,  takt::BaudRate::k500000,  takt::BaudRate::k576000,
        takt::BaudRate::k921600,  takt::BaudRate::k1000000, takt::BaudRate::k1152000, takt::BaudRate::k1500000,
        takt::BaudRate::k2000000, takt::BaudRate::k2500000, takt::BaudRate::k3000000, takt::BaudRate::k3500000,
        takt::BaudRate::k4000000};
    for (const takt::BaudRate rate : kRates) {
        const takt::Status status{port.set_baud_rate(rate)};
#if defined(__APPLE__)
        // termios of macOS and iOS goes up to 230400 bit/s.
        const bool supported{static_cast<std::uint32_t>(rate) <= 230'400U};
#else
        const bool supported{true};
#endif
        if (supported) {
            CHECK(takt::is_ok(status));
            CHECK(port.baud_rate().value_or(takt::BaudRate::k1200) == rate);
        } else {
            CHECK(status == takt::Status::kNotSupported);
        }
    }
    CHECK(takt::is_ok(port.close()));
}

#else

TEST_CASE(serial_port_overlapped_read) {
    OverlappedPipe pipe{};
    REQUIRE(pipe.valid());
    std::array<std::uint8_t, 64U> buffer{};

    // Bytes that are there already come back at once.
    REQUIRE(pipe.send("ATZ\r"));
    CHECK(pipe.read(buffer, takt::Deadline::after(1s)).value_or(0U) == 4U);
    CHECK(std::memcmp(buffer.data(), "ATZ\r", 4U) == 0);

    // Nothing arrives: the read is cancelled at its deadline, not before.
    const takt::TimePoint start{takt::MonotonicClock::now()};
    CHECK(pipe.read(buffer, takt::Deadline::after(30ms)).status() == takt::Status::kTimeout);
    CHECK((takt::MonotonicClock::now() - start) >= 30ms);

    // An expired deadline still takes what is already there.
    CHECK(pipe.read(buffer, takt::Deadline{}).status() == takt::Status::kTimeout);
    REQUIRE(pipe.send("OK"));
    CHECK(pipe.read(buffer, takt::Deadline{}).value_or(0U) == 2U);

    // A read that waits ends as soon as data arrives.
    std::thread device{[&pipe]() {
        std::this_thread::sleep_for(20ms);
        static_cast<void>(pipe.send(">"));
    }};
    const takt::TimePoint waiting{takt::MonotonicClock::now()};
    CHECK(pipe.read(buffer, takt::Deadline::after(5s)).value_or(0U) == 1U);
    CHECK((takt::MonotonicClock::now() - waiting) < 4s);
    device.join();
}

TEST_CASE(serial_port_overlapped_write) {
    OverlappedPipe pipe{};
    REQUIRE(pipe.valid());
    CHECK(pipe.write(bytes_of("AT\r"), takt::Deadline::after(1s)).value_or(0U) == 3U);
    CHECK(pipe.receive(3U) == "AT\r");

    // Nobody reads: the write waits for room, and is cancelled at its deadline with part of the data
    // written, or none.
    const std::string block(1024U * 1024U, 'x');
    const takt::TimePoint start{takt::MonotonicClock::now()};
    const takt::Result<std::size_t> sent{pipe.write(bytes_of(block), takt::Deadline::after(50ms))};
    CHECK((sent.status() == takt::Status::kTimeout) || (sent.value_or(block.size()) < block.size()));
    CHECK((takt::MonotonicClock::now() - start) >= 50ms);
}

TEST_CASE(serial_port_overlapped_disconnect) {
    std::array<std::uint8_t, 8U> buffer{};
    {
        OverlappedPipe pipe{};
        REQUIRE(pipe.valid());
        pipe.close_device();
        CHECK(pipe.read(buffer, takt::Deadline::after(1s)).status() == takt::Status::kDisconnected);
        CHECK(pipe.write(bytes_of("x"), takt::Deadline::after(1s)).status() == takt::Status::kDisconnected);
    }
    // The device goes away while a read waits.
    OverlappedPipe pipe{};
    REQUIRE(pipe.valid());
    std::thread unplug{[&pipe]() {
        std::this_thread::sleep_for(20ms);
        pipe.close_device();
    }};
    CHECK(pipe.read(buffer, takt::Deadline::after(5s)).status() == takt::Status::kDisconnected);
    unplug.join();
}

#endif
