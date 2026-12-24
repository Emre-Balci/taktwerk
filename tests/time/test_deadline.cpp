#include <chrono>

#include "takt/time/clock.hpp"
#include "takt/time/deadline.hpp"
#include "test_framework.hpp"

using namespace std::chrono_literals;

namespace {

// Explicit time points make the tests deterministic.
constexpr takt::TimePoint kT0{takt::Duration{1'000'000'000}};

}  // namespace

TEST_CASE(deadline_after_and_remaining) {
    const takt::Deadline deadline{takt::Deadline::after(100ms, kT0)};
    CHECK(deadline.time_point() == (kT0 + 100ms));
    CHECK(!deadline.is_never());
    CHECK(!deadline.expired(kT0));
    CHECK(!deadline.expired(kT0 + 99ms));
    CHECK(deadline.expired(kT0 + 100ms));
    CHECK(deadline.remaining(kT0) == 100ms);
    CHECK(deadline.remaining(kT0 + 30ms) == 70ms);
    CHECK(deadline.remaining(kT0 + 100ms) == takt::Duration::zero());
    CHECK(deadline.remaining(kT0 + 1s) == takt::Duration::zero());  // Never negative.

    CHECK(takt::Deadline::at(kT0).expired(kT0));
    CHECK(takt::Deadline::at(kT0).time_point() == kT0);
}

TEST_CASE(deadline_edge_cases) {
    // A zero or negative timeout has already expired.
    CHECK(takt::Deadline::after(0ms, kT0).expired(kT0));
    CHECK(takt::Deadline::after(-5ms, kT0).expired(kT0));
    CHECK(takt::Deadline::after(-5ms, kT0).remaining(kT0) == takt::Duration::zero());
    CHECK(takt::Deadline{}.expired(kT0));

    // A timeout too large for the clock saturates to never().
    const takt::Deadline huge{takt::Deadline::after(takt::Duration::max(), kT0)};
    CHECK(huge.is_never());
    CHECK(!huge.expired(takt::TimePoint::max()));

    const takt::Deadline never{takt::Deadline::never()};
    CHECK(never.is_never());
    CHECK(!never.expired(kT0 + 1000h));
    CHECK(never.remaining(kT0) == takt::Duration::max());

    // With the real clock: a fresh short deadline has not expired yet.
    const takt::Deadline real{takt::Deadline::after(10s)};
    CHECK(!real.expired());
    CHECK(real.remaining() > 9s);
}
