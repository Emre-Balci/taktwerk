#include <array>
#include <cstdint>
#include <cstring>

#include "takt/core/status.hpp"
#include "test_framework.hpp"

namespace {

takt::Result<std::int32_t> parse_digit(const char c) noexcept {
    return ((c >= '0') && (c <= '9')) ? takt::Result<std::int32_t>::success(c - '0')
                                      : takt::Result<std::int32_t>::failure(takt::Status::kInvalidArgument);
}

}  // namespace

TEST_CASE(result_success_and_failure) {
    const takt::Result<std::int32_t> ok{parse_digit('7')};
    CHECK(ok.has_value());
    CHECK(ok.value() == 7);
    CHECK(takt::is_ok(ok.status()));

    const takt::Result<std::int32_t> bad{parse_digit('x')};
    CHECK(!bad.has_value());
    CHECK(bad.status() == takt::Status::kInvalidArgument);
    CHECK(bad.value_or(-1) == -1);

    static_assert(takt::Result<std::int32_t>::success(3).value() == 3, "Result is constexpr");
    CHECK(std::strcmp(takt::to_string(takt::Status::kDeadlineMissed), "deadline missed") == 0);
    CHECK(std::strcmp(takt::to_string(takt::Status::kOverflow), "arithmetic overflow") == 0);
    CHECK(std::strcmp(takt::to_string(takt::Status::kNotFound), "not found") == 0);
    CHECK(std::strcmp(takt::to_string(takt::Status::kAlreadyExists), "already exists") == 0);
    CHECK(std::strcmp(takt::to_string(takt::Status::kOutOfRange), "out of range") == 0);
    CHECK(std::strcmp(takt::to_string(takt::Status::kTimeout), "timed out") == 0);
    CHECK(std::strcmp(takt::to_string(takt::Status::kDisconnected), "disconnected") == 0);
}

TEST_CASE(status_to_string_all) {
    constexpr std::array<takt::Status, 16U> kAll{takt::Status::kOk,
                                                 takt::Status::kInvalidArgument,
                                                 takt::Status::kPermissionDenied,
                                                 takt::Status::kResourceLimit,
                                                 takt::Status::kNotSupported,
                                                 takt::Status::kSystemError,
                                                 takt::Status::kInterrupted,
                                                 takt::Status::kDeadlineMissed,
                                                 takt::Status::kAlreadyRunning,
                                                 takt::Status::kNotRunning,
                                                 takt::Status::kOverflow,
                                                 takt::Status::kNotFound,
                                                 takt::Status::kAlreadyExists,
                                                 takt::Status::kOutOfRange,
                                                 takt::Status::kTimeout,
                                                 takt::Status::kDisconnected};
    for (const takt::Status status : kAll) {
        CHECK(std::strcmp(takt::to_string(status), "unknown") != 0);
    }
    const takt::Result<double> timed_out{takt::Result<double>::failure(takt::Status::kTimeout)};
    CHECK(timed_out.status() == takt::Status::kTimeout);
    CHECK(timed_out.value_or(2.5) > 2.0);
}
