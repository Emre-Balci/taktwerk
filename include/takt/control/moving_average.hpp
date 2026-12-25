/// @file moving_average.hpp
/// @brief Boxcar (simple moving) average over the last N samples.

#ifndef TAKT_CONTROL_MOVING_AVERAGE_HPP
#define TAKT_CONTROL_MOVING_AVERAGE_HPP

#include <array>
#include <cstddef>
#include <type_traits>

#include "takt/core/config.hpp"

namespace takt {

/// Boxcar average of the last @p N samples: the mean of the last min(count, N) values.
///
/// O(1) per sample, allocation-free, owned by the loop's thread. The running sum is recomputed
/// from the stored samples once every N updates, which keeps floating-point drift bounded.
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

    /// Adds one sample. @return the mean of the last min(count, N) samples.
    [[nodiscard]] T update(const T sample) noexcept TAKT_NONBLOCKING {
        if (count_ < N) {
            samples_[count_] = sample;
            sum_ += sample;
            ++count_;
        } else {
            sum_ += sample - samples_[index_];
            samples_[index_] = sample;
        }
        index_ = (index_ + 1U) % N;
        if (index_ == 0U) {
            recompute();  // Once every N updates.
        }
        return value();
    }

    /// @return the current mean, 0 before the first sample.
    [[nodiscard]] T value() const noexcept TAKT_NONBLOCKING {
        if (count_ == 0U) {
            return T{0};
        }
        return sum_ / static_cast<T>(count_);
    }

    /// Forgets every sample.
    void reset() noexcept TAKT_NONBLOCKING {
        samples_ = {};
        sum_ = T{0};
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
    void recompute() noexcept {
        T sum{T{0}};
        for (std::size_t i{0U}; i < count_; ++i) {
            sum += samples_[i];
        }
        sum_ = sum;
    }

    std::array<T, N> samples_{};
    T sum_{0};
    std::size_t count_{0U};
    std::size_t index_{0U};
};

}  // namespace takt

#endif  // TAKT_CONTROL_MOVING_AVERAGE_HPP
