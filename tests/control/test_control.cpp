#include <cstdint>
#include <limits>

#include "takt/control/debouncer.hpp"
#include "takt/control/hysteresis.hpp"
#include "takt/control/low_pass_filter.hpp"
#include "takt/control/moving_average.hpp"
#include "takt/control/pid_controller.hpp"
#include "takt/control/slew_rate_limiter.hpp"
#include "takt/numeric/float.hpp"
#include "test_framework.hpp"

namespace {

constexpr double kPi{3.14159265358979323846};
constexpr double kNan{std::numeric_limits<double>::quiet_NaN()};
constexpr double kInfinity{std::numeric_limits<double>::infinity()};

bool near(const double actual, const double expected) noexcept {
    return takt::approx_equal(actual, expected, 1e-9, 1e-12);
}

takt::PidConfig<double> pid_config(const double kp, const double ki, const double kd) noexcept {
    takt::PidConfig<double> config{};
    config.kp = kp;
    config.ki = ki;
    config.kd = kd;
    config.sample_period = 0.1;
    config.output_min = -1.0;
    config.output_max = 1.0;
    return config;
}

}  // namespace

TEST_CASE(low_pass_filter_smooths) {
    takt::LowPassFilter<double> filter{0.5};
    CHECK(near(filter.update(10.0), 10.0));  // The first sample initialises the state.
    CHECK(near(filter.update(20.0), 15.0));
    CHECK(near(filter.update(20.0), 17.5));
    CHECK(near(filter.update(kNan), 17.5));  // Ignored.
    for (std::uint32_t i{0U}; i < 100U; ++i) {
        static_cast<void>(filter.update(20.0));
    }
    CHECK(near(filter.output(), 20.0));

    filter.reset();
    CHECK(near(filter.update(-3.0), -3.0));
    filter.reset(1.0);
    CHECK(near(filter.update(3.0), 2.0));

    // fc = 1 / (2 pi) Hz and dt = 1 s give a time constant of 1 s, so alpha = 1 / (1 + 1).
    const takt::LowPassFilter<double> tuned{takt::LowPassFilter<double>::from_cutoff(1.0 / (2.0 * kPi), 1.0)};
    CHECK(near(tuned.alpha(), 0.5));

    takt::LowPassFilter<float> single{0.25F};
    CHECK(takt::approx_equal(single.update(4.0F), 4.0F, 1e-6F, 1e-6F));
}

TEST_CASE(moving_average_empty_and_partial) {
    takt::MovingAverage<double, 4U> average;
    CHECK(average.size() == 0U);
    CHECK(!average.full());
    CHECK(near(average.value(), 0.0));

    CHECK(near(average.update(4.0), 4.0));
    CHECK(average.size() == 1U);
    CHECK(near(average.update(8.0), 6.0));
    CHECK(near(average.value(), 6.0));
    CHECK(average.size() == 2U);
    CHECK(!average.full());
}

TEST_CASE(moving_average_full_window_slides) {
    takt::MovingAverage<double, 3U> average;
    CHECK(near(average.update(1.0), 1.0));
    CHECK(near(average.update(2.0), 1.5));
    CHECK(near(average.update(3.0), 2.0));
    CHECK(average.full());
    CHECK(average.size() == 3U);

    CHECK(near(average.update(4.0), 3.0));          // Drops 1: (2 + 3 + 4) / 3.
    CHECK(near(average.update(10.0), 17.0 / 3.0));  // Drops 2: (3 + 4 + 10) / 3.
    CHECK(near(average.value(), 17.0 / 3.0));
}

TEST_CASE(moving_average_reset) {
    takt::MovingAverage<float, 2U> average;
    static_cast<void>(average.update(1.0F));
    static_cast<void>(average.update(3.0F));
    CHECK(average.full());

    average.reset();
    CHECK(average.size() == 0U);
    CHECK(!average.full());
    CHECK(takt::approx_equal(average.value(), 0.0F, 1e-6F, 1e-6F));
    CHECK(takt::approx_equal(average.update(5.0F), 5.0F, 1e-6F, 1e-6F));
}

TEST_CASE(moving_average_single_sample_window) {
    takt::MovingAverage<double, 1U> average;
    CHECK(near(average.update(2.0), 2.0));
    CHECK(average.size() == 1U);
    CHECK(average.full());
    CHECK(near(average.update(-4.0), -4.0));
    CHECK(near(average.value(), -4.0));
}

TEST_CASE(moving_average_drift_stays_bounded) {
    takt::MovingAverage<double, 8U> average;
    for (std::uint32_t i{0U}; i < 1000000U; ++i) {
        const double sample{((i % 2U) == 0U) ? 1e9 : 1.0};
        static_cast<void>(average.update(sample));
    }
    // The last 8 samples hold four of each value.
    CHECK(takt::approx_equal(average.value(), 500000000.5, 1e-3, 1e-12));
    CHECK(average.full());
}

TEST_CASE(moving_average_skips_non_finite_samples) {
    takt::MovingAverage<double, 4U> average;
    CHECK(near(average.update(kNan), 0.0));  // Nothing to hold yet.
    CHECK(average.size() == 0U);
    // One bad sample at every position of the window: the average is held and the window stays as it was.
    bool held{true};
    for (std::uint32_t i{0U}; i < 40U; ++i) {
        const double before{average.value()};
        if ((i % 5U) == 4U) {
            held = held && near(average.update(kNan), before) && near(average.update(kInfinity), before) &&
                   near(average.update(-kInfinity), before);
        } else {
            static_cast<void>(average.update(static_cast<double>(i)));
        }
    }
    CHECK(held);
    CHECK(near(average.value(), (35.0 + 36.0 + 37.0 + 38.0) / 4.0));
    CHECK(average.full());
}

TEST_CASE(moving_average_forgets_a_spike_with_the_window) {
    constexpr std::uint32_t kWindow{4U};
    // The largest double makes the sum of the window overflow; even that is gone with the samples.
    for (const double spike : {1e30, -1e30, std::numeric_limits<double>::max()}) {
        // At every position within the window.
        for (std::uint32_t position{0U}; position < (2U * kWindow); ++position) {
            takt::MovingAverage<double, kWindow> average;
            for (std::uint32_t i{0U}; i < position; ++i) {
                static_cast<void>(average.update(1.0));
            }
            static_cast<void>(average.update(spike));
            static_cast<void>(average.update(spike));
            for (std::uint32_t i{0U}; i < (kWindow - 1U); ++i) {
                static_cast<void>(average.update(1.0));
            }
            bool forgotten{true};
            for (std::uint32_t i{0U}; i < (3U * kWindow); ++i) {
                forgotten = forgotten && near(average.update(1.0), 1.0);
            }
            CHECK(forgotten);
        }
    }
}

TEST_CASE(slew_rate_limiter_limits_steps) {
    takt::SlewRateLimiter<double> slew{1.0, 2.0};
    CHECK(near(slew.update(10.0), 1.0));
    CHECK(near(slew.update(10.0), 2.0));
    CHECK(near(slew.update(1.5), 1.5));  // Within one falling step: lands exactly.
    CHECK(near(slew.update(-10.0), -0.5));
    CHECK(near(slew.update(kNan), -0.5));
    slew.reset(5.0);
    CHECK(near(slew.output(), 5.0));
}

TEST_CASE(pid_proportional_and_limits) {
    takt::PidController<double> pid{pid_config(0.5, 0.0, 0.0)};
    CHECK(near(pid.update(1.0, 0.0), 0.5));
    CHECK(near(pid.update(100.0, 0.0), 1.0));
    CHECK(near(pid.update(-100.0, 0.0), -1.0));
}

TEST_CASE(pid_integral_anti_windup) {
    takt::PidController<double> pid{pid_config(0.0, 10.0, 0.0)};
    // Each step adds ki * error * dt = 1. Without anti-windup the integrator would reach 100.
    for (std::uint32_t i{0U}; i < 100U; ++i) {
        static_cast<void>(pid.update(1.0, 0.0));
    }
    CHECK(near(pid.output(), 1.0));
    CHECK(near(pid.integral(), 1.0));
    // So one step of opposite error leaves saturation at once.
    CHECK(near(pid.update(0.0, 1.0), 0.0));
}

TEST_CASE(pid_derivative_on_measurement) {
    takt::PidConfig<double> config{pid_config(0.0, 0.0, 0.1)};
    config.output_min = -100.0;
    config.output_max = 100.0;
    takt::PidController<double> pid{config};
    CHECK(near(pid.update(0.0, 0.0), 0.0));
    CHECK(near(pid.update(50.0, 0.0), 0.0));    // Set-point step: no derivative kick.
    CHECK(near(pid.update(50.0, 1.0), -1.0));   // kd * -(1 - 0) / 0.1
    CHECK(near(pid.update(50.0, kNan), -1.0));  // Skipped: output held.
    // The derivative restarts after the gap. A slope across it, (1 - 3) / 0.1, would give -2.
    CHECK(near(pid.update(50.0, 3.0), 0.0));
    CHECK(near(pid.update(50.0, 4.0), -1.0));
    CHECK(pid.fault_count() == 1U);
}

TEST_CASE(pid_faults_hold_output) {
    takt::PidController<double> pid{pid_config(0.5, 0.0, 0.0)};
    CHECK(near(pid.update(1.0, 0.0), 0.5));
    CHECK(near(pid.update(kNan, 0.0), 0.5));
    CHECK(pid.fault_count() == 1U);
    // The error overflows to infinity: the step is skipped instead of producing inf or NaN.
    const double huge{std::numeric_limits<double>::max()};
    CHECK(near(pid.update(huge, -huge), 0.5));
    CHECK(pid.fault_count() == 2U);
    takt::clear_fp_exceptions();  // The overflow raised a sticky flag; do not leak it.
}

TEST_CASE(pid_bumpless_reset) {
    takt::PidController<double> pid{pid_config(1.0, 1.0, 0.0)};
    pid.reset(0.4);
    CHECK(near(pid.output(), 0.4));
    CHECK(near(pid.update(2.0, 2.0), 0.4));  // Zero error keeps the preloaded output.
    pid.reset(5.0);
    CHECK(near(pid.output(), 1.0));  // Clamped to the limits.
}

TEST_CASE(hysteresis_switches_at_thresholds) {
    takt::Hysteresis<double> hysteresis{1.0, 2.0};
    CHECK(!hysteresis.update(1.5));
    CHECK(hysteresis.update(2.0));
    CHECK(hysteresis.update(1.5));
    CHECK(hysteresis.update(kNan));  // NaN keeps the state.
    CHECK(!hysteresis.update(1.0));
    CHECK(!hysteresis.update(kNan));

    takt::Hysteresis<std::int32_t> level{10, 20, true};
    CHECK(level.update(15));
    CHECK(!level.update(10));
    CHECK(!level.update(19));
    CHECK(level.update(20));
}

TEST_CASE(debouncer_requires_stable_input) {
    takt::Debouncer debouncer{3U, 2U};
    CHECK(!debouncer.update(true));
    CHECK(!debouncer.update(true));
    CHECK(debouncer.update(true));  // Third consecutive sample.

    CHECK(debouncer.update(false));
    CHECK(debouncer.update(true));  // A glitch restarts the count.
    CHECK(debouncer.update(false));
    CHECK(!debouncer.update(false));

    CHECK(!debouncer.update(true));
    CHECK(!debouncer.update(false));
    CHECK(!debouncer.update(true));
    CHECK(!debouncer.update(true));
    CHECK(debouncer.update(true));
    debouncer.reset(false);
    CHECK(!debouncer.state());
}
