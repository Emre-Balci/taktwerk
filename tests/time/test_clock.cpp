#include <chrono>
#include <cstdint>

#include "takt/time/clock.hpp"
#include "test_framework.hpp"

using namespace std::chrono_literals;

TEST_CASE(clock_is_monotonic) {
    takt::TimePoint previous{takt::MonotonicClock::now()};
    bool monotonic{true};
    for (std::uint32_t i{0U}; i < 100'000U; ++i) {
        const takt::TimePoint now{takt::MonotonicClock::now()};
        monotonic = monotonic && (now >= previous);
        previous = now;
    }
    CHECK(monotonic);
}

TEST_CASE(sleep_until_never_wakes_early) {
    const takt::TimePoint deadline{takt::MonotonicClock::now() + 2ms};
    CHECK(takt::is_ok(takt::sleep_until(deadline)));
    CHECK(takt::MonotonicClock::now() >= deadline);
    // A deadline in the past returns immediately.
    CHECK(takt::is_ok(takt::sleep_until(deadline - 1s)));
}

TEST_CASE(periodic_timer_keeps_grid) {
    takt::PeriodicTimer timer{1ms};
    const takt::TimePoint start{takt::MonotonicClock::now()};
    timer.start(start);
    for (std::int64_t cycle{1}; cycle <= 5; ++cycle) {
        const takt::Status status{timer.wait()};
        CHECK((status == takt::Status::kOk) || (status == takt::Status::kDeadlineMissed));
        // Activations stay on the start + k * period grid whatever the wake-up jitter.
        CHECK(((timer.activation_time() - start) % 1ms) == 0ns);
        CHECK(takt::MonotonicClock::now() >= timer.activation_time());
    }
}

TEST_CASE(periodic_timer_reports_overrun) {
    takt::PeriodicTimer timer{1ms};
    timer.start();
    CHECK(takt::is_ok(takt::sleep_for(5ms)));  // Simulated overrun of the loop body.
    const takt::TimePoint overrun_end{takt::MonotonicClock::now()};
    CHECK(timer.wait() == takt::Status::kDeadlineMissed);
    CHECK(timer.missed_count() >= 4U);
    // Realigned to the next activation, not one of the missed ones. (Not "within 1 ms of now": a
    // loaded machine, such as a macOS CI runner, can wake up later than that.)
    CHECK(timer.activation_time() >= overrun_end);
}
