/// @file moving_average.hpp
/// @brief Boxcar (simple moving) average over the last N samples.

#ifndef TAKT_CONTROL_MOVING_AVERAGE_HPP
#define TAKT_CONTROL_MOVING_AVERAGE_HPP

#include <array>
#include <cmath>
#include <cstddef>
#include <type_traits>

#include "takt/core/config.hpp"

namespace takt {

/// Boxcar average of the last @p N samples: the mean of the last min(count, N) values.
///
/// Allocation-free, owned by the loop's thread. An update takes O(1), and every N-th one also adds up the N samples
/// held. No sample is ever subtracted, so rounding errors do not build up, and a sample that leaves the window leaves
/// nothing behind, however large it was. A non-finite input (NaN, infinity) is skipped and the previous mean is held,
/// so one corrupt reading cannot poison the state.
///
/// A loop that runs once every 1 ms and smooths a sensor over the last 8 samples (8 ms):
/// @code
///   static takt::MovingAverage<double, 8U> g_sensor_smoothed{};
///
///   void on_cycle() noexcept {
///       const double smoothed{g_sensor_smoothed.update(read_sensor())};
///       // ... use smoothed, e.g. as the measurement of a PidController
///   }
/// @endcode
///
/// This or LowPassFilter (low_pass_filter.hpp): MovingAverage is set by a window length in samples,
/// keeps N samples of memory, delays the signal by (N - 1) / 2 samples and settles exactly after
/// N samples, with no infinite tail, because the influence of a sample is gone N samples later.
/// LowPassFilter needs O(1) memory and is set by a cut-off frequency, but a step only decays into
/// the new value asymptotically.
template <typename T, std::size_t N>
class MovingAverage final {
    static_assert(std::is_floating_point_v<T>, "T must be a floating-point type");
    static_assert(N > 0U, "N must be greater than zero");

public:
    MovingAverage() noexcept = default;

    /// Adds one sample, or skips it if it is not finite. @return the mean of the last min(count, N) samples.
    [[nodiscard]] T update(const T sample) noexcept TAKT_NONBLOCKING {
        if (std::isfinite(sample)) {
            slots_[index_] = sample;  // In place of the sum that begins with the sample leaving the window.
            newer_sum_ += sample;
            ++index_;
            if (count_ < N) {
                ++count_;
            }
            if (index_ == N) {
                start_block();  // Once every N samples.
            }
        }
        return value();
    }

    /// @return the current mean, 0 before the first sample.
    [[nodiscard]] T value() const noexcept TAKT_NONBLOCKING {
        if (count_ == 0U) {
            return T{0};
        }
        return (newer_sum_ + slots_[index_]) / static_cast<T>(count_);
    }

    /// Forgets every sample.
    void reset() noexcept TAKT_NONBLOCKING {
        slots_ = {};
        newer_sum_ = T{0};
        count_ = 0U;
        index_ = 0U;
    }

    /// @return the number of samples held, at most N.
    [[nodiscard]] std::size_t size() const noexcept {
        return count_;
    }

    /// @return true once N samples are held.
    [[nodiscard]] bool full() const noexcept {
        return count_ == N;
    }

private:
    /// Turns the N samples of the block that is complete into the sums from each of them to the last one.
    void start_block() noexcept {
        for (std::size_t i{N - 1U}; i > 0U; --i) {
            slots_[i - 1U] += slots_[i];
        }
        newer_sum_ = T{0};
        index_ = 0U;
    }

    // The samples come in blocks of N, and the window is the current block so far and the end of the block before it.
    // The slots before index_ hold the samples of the current block, whose sum is newer_sum_. Each slot from index_ on
    // holds the sum of the previous block from that position to its end (0 while there is no such block).
    std::array<T, N> slots_{};
    T newer_sum_{0};
    std::size_t count_{0U};
    std::size_t index_{0U};  // Always below N between two updates.
};

}  // namespace takt

#endif  // TAKT_CONTROL_MOVING_AVERAGE_HPP
