#include <cmath>
#include <cstdint>
#include <limits>
#include <thread>

#include "takt/core/status.hpp"
#include "takt/numeric/float.hpp"
#include "test_framework.hpp"

TEST_CASE(float_approx_equal) {
    CHECK(takt::approx_equal(0.1 + 0.2, 0.3, 1e-12, 1e-12));
    CHECK(!takt::approx_equal(1.0, 1.001, 1e-9, 1e-9));
    CHECK(takt::approx_equal(1e9, 1e9 + 1.0, 0.0, 1e-6));
    const double nan{std::numeric_limits<double>::quiet_NaN()};
    CHECK(!takt::approx_equal(nan, nan, 1.0, 1.0));
}

TEST_CASE(float_saturating_conversions) {
    const double inf{std::numeric_limits<double>::infinity()};
    const double nan{std::numeric_limits<double>::quiet_NaN()};
    CHECK(takt::saturating_cast<std::int32_t>(1e20) == std::numeric_limits<std::int32_t>::max());
    CHECK(takt::saturating_cast<std::int32_t>(-1e20) == std::numeric_limits<std::int32_t>::min());
    CHECK(takt::saturating_cast<std::int64_t>(inf) == std::numeric_limits<std::int64_t>::max());
    CHECK(takt::saturating_cast<std::int64_t>(nan) == 0);
    CHECK(takt::saturating_cast<std::uint32_t>(-5.0) == 0U);
    CHECK(takt::saturating_cast<std::int32_t>(-2.9) == -2);
    CHECK(takt::saturating_round<std::int64_t>(2.5) == 2);  // Ties to even.
    CHECK(takt::saturating_round<std::int64_t>(3.5) == 4);
    CHECK(takt::saturating_round<std::int64_t>(-1.6) == -2);
    CHECK(takt::rounding_is_nearest());
}

TEST_CASE(float_exception_flags) {
    const volatile double zero{0.0};
    const volatile double one{1.0};
    takt::clear_fp_exceptions();
    CHECK(!takt::test_fp_exceptions().any_error());
    const volatile double inf{one / zero};
    static_cast<void>(inf);
    CHECK(takt::test_fp_exceptions().divide_by_zero);
    // NOLINTNEXTLINE(misc-redundant-expression): 0/0 raises the invalid-operation flag that this test checks.
    const volatile double nan{zero / zero};
    static_cast<void>(nan);
    CHECK(takt::test_fp_exceptions().invalid);
    takt::clear_fp_exceptions();
    CHECK(!takt::test_fp_exceptions().any_error());
}

TEST_CASE(float_flush_denormals_is_per_thread) {
    // Run on a separate thread: the setting must not leak into other tests.
    bool flushed{false};
    bool result_is_zero{false};
    std::thread worker{[&flushed, &result_is_zero]() {
        if (takt::is_ok(takt::enable_flush_denormals())) {
            flushed = takt::denormals_flushed();
            const volatile float tiny{std::numeric_limits<float>::min()};
            const volatile float half{0.5F};
            const float product{tiny * half};  // Would be a denormal without FTZ.
            result_is_zero = (std::fpclassify(product) == FP_ZERO);
        }
    }};
    worker.join();
    CHECK(flushed);
    CHECK(result_is_zero);
    CHECK(!takt::denormals_flushed());
}

TEST_CASE(float_single_precision) {
    CHECK(takt::approx_equal(1.0F, 1.0F + 1e-7F, 1e-6F, 0.0F));
    CHECK(!takt::approx_equal(1.0F, 2.0F, 1e-6F, 1e-6F));
    CHECK(!takt::approx_equal(std::numeric_limits<float>::infinity(), std::numeric_limits<float>::infinity(), 1.0F,
                              1.0F));
    CHECK(takt::saturating_cast<std::int16_t>(1e6F) == std::numeric_limits<std::int16_t>::max());
    CHECK(takt::saturating_cast<std::int16_t>(-1e6F) == std::numeric_limits<std::int16_t>::min());
    CHECK(takt::saturating_cast<std::int16_t>(std::numeric_limits<float>::quiet_NaN()) == 0);
    CHECK(takt::saturating_cast<std::int16_t>(12.7F) == 12);
}
