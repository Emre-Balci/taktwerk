/// @file latency_bench.cpp
/// @brief Measures the one-way latency of SpscQueue and MpmcQueue, and the cost of a Logger
///        info() call, with MonotonicClock and LatencyHistogram.
///
/// Every case sends a fixed number of messages. A producer sends the next message only when fewer
/// than one message per producer is in flight (sent and not yet popped), so a time stamp never waits
/// behind a full queue: the numbers are one-way latencies of a queue hop in nanoseconds, from the
/// producer's time stamp to the consumer reading it, not the time spent queueing. All waits spin with
/// a bounded retry count, so no operation blocks; a message that cannot be sent counts as dropped.
///
/// The first line is the time between two MonotonicClock::now() calls: every other number includes it.
///
/// Usage: latency_bench

#include <array>
#include <atomic>
#include <cinttypes>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>

#include "takt/base.hpp"

namespace {

constexpr std::size_t kMessages{100'000U};
constexpr std::size_t kQueueCapacity{1024U};
constexpr std::uint32_t kMaxSpin{1'000'000U};
constexpr std::size_t kMpmcProducers{2U};
constexpr std::size_t kMpmcConsumers{2U};
constexpr std::size_t kMessagesPerProducer{kMessages / kMpmcProducers};
constexpr std::size_t kMessagesPerConsumer{kMessages / kMpmcConsumers};
constexpr std::size_t kLogCapacity{4096U};
constexpr std::uint64_t kMaxDrainRounds{static_cast<std::uint64_t>(kMessages) * 64U};
constexpr std::int64_t kBucketWidthNs{10};  // 10 ns buckets up to 1 ms; slower samples go to the overflow
constexpr std::size_t kBucketCount{100'000U};

static_assert((kMessages % kMpmcProducers) == 0U, "the messages must divide between the producers");
static_assert((kMessages % kMpmcConsumers) == 0U, "the messages must divide between the consumers");
static_assert(kMessagesPerProducer <= kMessages, "each producer sends at most all messages");
static_assert(kMessagesPerConsumer <= kMessages, "each consumer receives at most all messages");

using Histogram = takt::LatencyHistogram<kBucketCount, kBucketWidthNs>;

// Static storage: the queues, the logger and the histograms must not live on a thread's stack.
takt::SpscQueue<std::int64_t, kQueueCapacity> g_spsc_queue{};
std::atomic<std::uint32_t> g_spsc_in_flight{0U};
Histogram g_spsc_latency{};
std::uint64_t g_spsc_dropped{0U};

takt::MpmcQueue<std::int64_t, kQueueCapacity> g_mpmc_queue{};
std::atomic<std::uint32_t> g_mpmc_in_flight{0U};
Histogram g_mpmc_latency{};
std::atomic<std::uint64_t> g_mpmc_dropped{0U};

struct SampleSink final {
    std::array<std::int64_t, kMessages> samples{};
    std::size_t count{0U};  // Written by the consumer only, read after join.
};

SampleSink g_mpmc_sink0{};
SampleSink g_mpmc_sink1{};

Histogram g_clock_latency{};

takt::Logger<kLogCapacity> g_logger{};
Histogram g_log_latency{};
std::atomic<bool> g_log_finished{false};

/// Takes one of @p limit in-flight slots; false if none came free within kMaxSpin attempts.
[[nodiscard]] bool reserve(std::atomic<std::uint32_t>& in_flight, const std::uint32_t limit) noexcept {
    bool reserved{false};
    for (std::uint32_t attempt{0U}; (attempt < kMaxSpin) && !reserved; ++attempt) {
        std::uint32_t current{in_flight.load(std::memory_order_relaxed)};
        reserved =
            (current < limit) && in_flight.compare_exchange_weak(current, current + 1U, std::memory_order_acquire,
                                                                 std::memory_order_relaxed);
        if (!reserved) {
            takt::cpu_relax();
        }
    }
    return reserved;
}

void spsc_producer(void* /*context*/) noexcept {
    for (std::size_t message{0U}; message < kMessages; ++message) {
        bool pushed{false};
        if (reserve(g_spsc_in_flight, 1U)) {
            const std::int64_t stamp{takt::MonotonicClock::now().time_since_epoch().count()};
            pushed = g_spsc_queue.try_push(stamp);
            if (!pushed) {
                g_spsc_in_flight.fetch_sub(1U, std::memory_order_relaxed);
            }
        }
        if (!pushed) {
            ++g_spsc_dropped;
        }
    }
}

void spsc_consumer(void* /*context*/) noexcept {
    for (std::size_t message{0U}; message < kMessages; ++message) {
        std::int64_t stamp{0};
        bool popped{false};
        for (std::uint32_t attempt{0U}; (attempt < kMaxSpin) && !popped; ++attempt) {
            popped = g_spsc_queue.try_pop(stamp);
            if (!popped) {
                takt::cpu_relax();
            }
        }
        if (!popped) {
            break;
        }
        g_spsc_latency.record(takt::MonotonicClock::now().time_since_epoch().count() - stamp);
        g_spsc_in_flight.fetch_sub(1U, std::memory_order_release);
    }
}

void mpmc_producer(void* /*context*/) noexcept {
    for (std::size_t message{0U}; message < kMessagesPerProducer; ++message) {
        bool pushed{false};
        if (reserve(g_mpmc_in_flight, static_cast<std::uint32_t>(kMpmcProducers))) {
            const std::int64_t stamp{takt::MonotonicClock::now().time_since_epoch().count()};
            // try_push may still fail on contention; retry, bounded.
            for (std::uint32_t attempt{0U}; (attempt < kMaxSpin) && !pushed; ++attempt) {
                pushed = g_mpmc_queue.try_push(stamp);
                if (!pushed) {
                    takt::cpu_relax();
                }
            }
            if (!pushed) {
                g_mpmc_in_flight.fetch_sub(1U, std::memory_order_relaxed);
            }
        }
        if (!pushed) {
            g_mpmc_dropped.fetch_add(1U, std::memory_order_relaxed);
        }
    }
}

void mpmc_consumer(void* const arg) noexcept {
    SampleSink* const sink{static_cast<SampleSink*>(arg)};
    for (std::size_t message{0U}; message < kMessagesPerConsumer; ++message) {
        std::int64_t stamp{0};
        bool popped{false};
        for (std::uint32_t attempt{0U}; (attempt < kMaxSpin) && !popped; ++attempt) {
            popped = g_mpmc_queue.try_pop(stamp);
            if (!popped) {
                takt::cpu_relax();
            }
        }
        if (!popped) {
            break;
        }
        if (sink->count < sink->samples.size()) {
            sink->samples[sink->count] = takt::MonotonicClock::now().time_since_epoch().count() - stamp;
            ++sink->count;
        }
        g_mpmc_in_flight.fetch_sub(1U, std::memory_order_release);
    }
}

void discard_log_line(const char* /*text*/, std::size_t /*length*/, void* /*context*/) noexcept {}

void log_drain(void* /*context*/) noexcept {
    // Bounded: the producer sends kMessages records, and each call drains up to 64.
    for (std::uint64_t round{0U}; round < kMaxDrainRounds; ++round) {
        const std::size_t lines{g_logger.drain(&discard_log_line, nullptr, 64U)};
        if (g_log_finished.load(std::memory_order_acquire) && (lines == 0U)) {
            break;
        }
        if (lines == 0U) {
            takt::cpu_relax();
        }
    }
}

[[nodiscard]] bool start_thread(takt::RtThread& thread, const char* const name, const takt::RtThread::Entry entry,
                                void* const context) noexcept {
    takt::ThreadConfig config{};
    config.name = name;
    config.policy = takt::SchedPolicy::kOther;
    config.priority = 0;
    const takt::Status status{thread.start(config, entry, context)};
    if (!takt::is_ok(status)) {
        std::printf("failed to start %s: %s\n", name, takt::to_string(status));
        return false;
    }
    return true;
}

void print_result(const char* const name, const Histogram& histogram, const std::uint64_t dropped) noexcept {
    // The <cinttypes> macros print the fixed-width types as they are on every word size, without casts.
    std::printf("%-12s min %6" PRId64 " ns  p50 %6" PRId64 " ns  p99 %6" PRId64 " ns  p99.9 %6" PRId64
                " ns  max %6" PRId64 " ns  (%" PRIu64 " samples, %" PRIu64 " dropped)\n",
                name, histogram.min_ns(), histogram.percentile_ns(0.50), histogram.percentile_ns(0.99),
                histogram.percentile_ns(0.999), histogram.max_ns(), histogram.count(), dropped);
}

}  // namespace

int main() {
    std::printf("latency benchmark: %llu messages per case, %lld ns buckets\n",
                static_cast<unsigned long long>(kMessages), static_cast<long long>(kBucketWidthNs));

    // ---- Clock: two now() calls back to back, the floor under every number below -------------
    for (std::size_t message{0U}; message < kMessages; ++message) {
        const takt::TimePoint begin{takt::MonotonicClock::now()};
        g_clock_latency.record(takt::MonotonicClock::now() - begin);
    }
    print_result("clock now()", g_clock_latency, 0U);

    // ---- SpscQueue: one producer, one consumer --------------------------------------------
    takt::RtThread spsc_producer_thread{};
    takt::RtThread spsc_consumer_thread{};
    if (!start_thread(spsc_producer_thread, "spsc_prod", &spsc_producer, nullptr)) {
        return EXIT_FAILURE;
    }
    if (!start_thread(spsc_consumer_thread, "spsc_cons", &spsc_consumer, nullptr)) {
        static_cast<void>(spsc_producer_thread.join());
        return EXIT_FAILURE;
    }
    static_cast<void>(spsc_producer_thread.join());
    static_cast<void>(spsc_consumer_thread.join());
    print_result("spsc_queue", g_spsc_latency, g_spsc_dropped);

    // ---- MpmcQueue: two producers, two consumers ------------------------------------------
    std::array<takt::RtThread, kMpmcProducers> mpmc_producer_threads{};
    std::array<takt::RtThread, kMpmcConsumers> mpmc_consumer_threads{};
    std::array<SampleSink*, kMpmcConsumers> sinks{{&g_mpmc_sink0, &g_mpmc_sink1}};

    bool started{true};
    for (std::size_t index{0U}; (index < kMpmcProducers) && started; ++index) {
        started = start_thread(mpmc_producer_threads[index], "mpmc_prod", &mpmc_producer, nullptr);
    }
    for (std::size_t index{0U}; (index < kMpmcConsumers) && started; ++index) {
        started = start_thread(mpmc_consumer_threads[index], "mpmc_cons", &mpmc_consumer, sinks[index]);
    }
    for (std::size_t index{0U}; index < kMpmcProducers; ++index) {
        static_cast<void>(mpmc_producer_threads[index].join());
    }
    for (std::size_t index{0U}; index < kMpmcConsumers; ++index) {
        static_cast<void>(mpmc_consumer_threads[index].join());
    }
    if (!started) {
        return EXIT_FAILURE;
    }

    for (std::size_t index{0U}; index < g_mpmc_sink0.count; ++index) {
        g_mpmc_latency.record(g_mpmc_sink0.samples[index]);
    }
    for (std::size_t index{0U}; index < g_mpmc_sink1.count; ++index) {
        g_mpmc_latency.record(g_mpmc_sink1.samples[index]);
    }
    print_result("mpmc_queue", g_mpmc_latency, g_mpmc_dropped.load(std::memory_order_relaxed));

    // ---- Logger: the info() call on this thread, drain on another -------------------------
    takt::RtThread drain_thread{};
    g_log_finished.store(false, std::memory_order_relaxed);
    if (!start_thread(drain_thread, "log_drain", &log_drain, nullptr)) {
        return EXIT_FAILURE;
    }
    for (std::size_t message{0U}; message < kMessages; ++message) {
        const takt::TimePoint begin{takt::MonotonicClock::now()};
        g_logger.info("latency_bench {} {}", message, message + 1U);
        g_log_latency.record(takt::MonotonicClock::now() - begin);
    }
    g_log_finished.store(true, std::memory_order_release);
    static_cast<void>(drain_thread.join());
    print_result("logger info", g_log_latency, g_logger.dropped());

    return EXIT_SUCCESS;
}
