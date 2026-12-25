#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <thread>

#include "takt/core/status.hpp"
#include "takt/system/thread.hpp"
#include "takt/task/task.hpp"
#include "takt/task/task_executor.hpp"
#include "takt/task/task_scheduler.hpp"
#include "takt/time/clock.hpp"
#include "takt/time/deadline.hpp"
#include "test_framework.hpp"

using namespace std::chrono_literals;

namespace {

using Wait = bool (*)() noexcept;

/// A job: counts its runs, returns `result`, and can wait for a condition (bounded) or for a cancel.
class Job final : public takt::Task {
public:
    Job() noexcept : Task{"job"} {}

    std::atomic<std::int32_t> runs{0};
    std::atomic<bool> started{false};
    takt::Status result{takt::Status::kOk};
    Wait wait_until{nullptr};     // Returns from run() once it is true (at most about 10 s).
    bool wait_for_cancel{false};  // Returns kInterrupted once cancel_requested() (at most about 10 s).

private:
    takt::Status run(const takt::TaskActivation& /*activation*/) noexcept override {
        started.store(true, std::memory_order_release);
        runs.fetch_add(1, std::memory_order_relaxed);
        takt::Status status{result};
        if (wait_for_cancel) {
            for (std::int32_t i{0}; (i < 100'000) && (!cancel_requested()); ++i) {
                std::this_thread::sleep_for(100us);
            }
            status = cancel_requested() ? takt::Status::kInterrupted : takt::Status::kOk;
        } else if (wait_until != nullptr) {
            for (std::int32_t i{0}; (i < 100'000) && (!wait_until()); ++i) {
                std::this_thread::sleep_for(100us);
            }
        } else {
            // Returns at once.
        }
        return status;
    }
};

takt::ThreadConfig worker_config() noexcept {
    takt::ThreadConfig config{};
    config.name = "test_workers";
    config.policy = takt::SchedPolicy::kOther;
    config.priority = 0;
    return config;
}

bool wait_started(const Job& job) noexcept {
    for (std::int32_t i{0}; (i < 100'000) && (!job.started.load(std::memory_order_acquire)); ++i) {
        std::this_thread::sleep_for(100us);
    }
    return job.started.load(std::memory_order_acquire);
}

takt::Status finish(const takt::Task& task) noexcept {
    return takt::wait_until_finished(task, takt::Deadline::after(10s));
}

// For the kCancel test: the blocking job returns once the executor is stopping.
takt::TaskExecutor<1U, 8U> g_cancel_executor{};

bool cancel_executor_stopping() noexcept {
    return g_cancel_executor.stopping();
}

// For the test of jobs that use their own executor.
takt::TaskExecutor<2U, 8U> g_chain_executor{};

/// A job that submits another job to g_chain_executor, after asking it to refuse new jobs if told to.
class ChainJob final : public takt::Task {
public:
    ChainJob() noexcept : Task{"chain"} {}

    takt::Task* next{nullptr};
    bool stop_first{false};
    takt::Status submitted{takt::Status::kOk};  // What submit(*next) returned; read once finished.

private:
    takt::Status run(const takt::TaskActivation& /*activation*/) noexcept override {
        if (stop_first) {
            g_chain_executor.request_stop();
        }
        if (next != nullptr) {
            submitted = g_chain_executor.submit(*next);
        }
        return takt::Status::kOk;
    }
};

std::int64_t g_now_ns{0};  // The fake clock of the activation test.

takt::TimePoint fake_now() noexcept {
    return takt::TimePoint{takt::Duration{g_now_ns}};
}

/// A job that keeps the activation of its last run.
class RecordingJob final : public takt::Task {
public:
    RecordingJob() noexcept : Task{"recording"} {}

    takt::TaskActivation last{};

private:
    takt::Status run(const takt::TaskActivation& activation) noexcept override {
        last = activation;
        return takt::Status::kOk;
    }
};

}  // namespace

TEST_CASE(task_executor_runs_jobs_on_workers) {
    static std::array<Job, 10U> jobs{};
    static takt::TaskExecutor<2U, 16U> executor{};
    CHECK(executor.heartbeat(0U).last_beat() == takt::TimePoint::max());
    REQUIRE(executor.start(worker_config()) == takt::Status::kOk);
    CHECK(executor.running());
    CHECK(executor.start(worker_config()) == takt::Status::kAlreadyRunning);
    jobs[3U].result = takt::Status::kTimeout;
    for (Job& job : jobs) {
        CHECK(executor.submit(job) == takt::Status::kOk);
    }
    for (Job& job : jobs) {
        CHECK(finish(job) == takt::Status::kOk);
        CHECK(job.runs.load(std::memory_order_relaxed) == 1);
    }
    CHECK(jobs[0U].state() == takt::TaskState::kDone);
    CHECK(jobs[3U].state() == takt::TaskState::kFailed);
    takt::TaskStatistics statistics{};
    REQUIRE(jobs[3U].try_statistics(statistics));
    CHECK(statistics.runs == 1U);
    CHECK(statistics.failures == 1U);
    CHECK(statistics.last_status == takt::Status::kTimeout);
    // The workers beat. The first one may have run all jobs before the second one starts.
    const takt::Deadline deadline{takt::Deadline::after(std::chrono::seconds{10})};
    while ((executor.heartbeat(1U).last_beat() == takt::TimePoint::max()) && (!deadline.expired())) {
        static_cast<void>(takt::sleep_for(std::chrono::milliseconds{1}));
    }
    CHECK(executor.heartbeat(1U).last_beat() != takt::TimePoint::max());
    CHECK(executor.stop() == takt::Status::kOk);
    CHECK(!executor.running());
    CHECK(executor.heartbeat(0U).last_beat() == takt::TimePoint::max());  // Parked again.
}

TEST_CASE(task_executor_run_pending_resubmit_and_errors) {
    Job job{};
    Job other{};
    takt::TaskExecutor<1U, 2U> executor{};
    CHECK(executor.submit(job) == takt::Status::kOk);
    CHECK(job.state() == takt::TaskState::kQueued);
    CHECK(executor.submit(job) == takt::Status::kAlreadyExists);  // Already queued.
    CHECK(executor.submit(other) == takt::Status::kOk);
    Job third{};
    CHECK(executor.submit(third) == takt::Status::kResourceLimit);  // The queue holds 2.
    CHECK(third.state() == takt::TaskState::kIdle);                 // Left as it was.

    CHECK(executor.run_pending(1U) == 1U);
    CHECK(job.state() == takt::TaskState::kDone);
    CHECK(executor.run_pending(8U) == 1U);
    CHECK(other.state() == takt::TaskState::kDone);
    CHECK(executor.run_pending(8U) == 0U);

    // A finished job can be submitted again.
    CHECK(executor.submit(job) == takt::Status::kOk);
    CHECK(executor.run_pending(1U) == 1U);
    CHECK(job.runs.load(std::memory_order_relaxed) == 2);
}

TEST_CASE(task_executor_cancel_before_and_while_running) {
    // Before it runs: it stays queued until it is dequeued, then becomes cancelled without running.
    Job queued{};
    takt::TaskExecutor<1U, 4U> idle{};
    REQUIRE(idle.submit(queued) == takt::Status::kOk);
    queued.cancel();
    CHECK(queued.state() == takt::TaskState::kQueued);
    CHECK(idle.run_pending(1U) == 1U);
    CHECK(queued.state() == takt::TaskState::kCancelled);
    CHECK(queued.runs.load(std::memory_order_relaxed) == 0);

    // A new submission clears the old cancel request.
    REQUIRE(idle.submit(queued) == takt::Status::kOk);
    CHECK(!queued.cancel_requested());
    CHECK(idle.run_pending(1U) == 1U);
    CHECK(queued.state() == takt::TaskState::kDone);

    // While it runs: the job sees the request, returns an error, and ends cancelled.
    static Job running{};
    running.wait_for_cancel = true;
    static takt::TaskExecutor<1U, 4U> executor{};
    REQUIRE(executor.start(worker_config()) == takt::Status::kOk);
    REQUIRE(executor.submit(running) == takt::Status::kOk);
    REQUIRE(wait_started(running));
    running.cancel();
    CHECK(finish(running) == takt::Status::kOk);
    CHECK(running.state() == takt::TaskState::kCancelled);
    CHECK(executor.stop() == takt::Status::kOk);
}

TEST_CASE(task_executor_stop_drains_accepted_jobs) {
    static std::array<Job, 6U> jobs{};
    static takt::TaskExecutor<2U, 8U> executor{};
    REQUIRE(executor.start(worker_config()) == takt::Status::kOk);
    for (Job& job : jobs) {
        REQUIRE(executor.submit(job) == takt::Status::kOk);
    }
    CHECK(executor.stop(takt::StopMode::kDrain) == takt::Status::kOk);
    for (const Job& job : jobs) {
        CHECK(job.state() == takt::TaskState::kDone);  // Every accepted job ran before stop() returned.
    }
    Job late{};
    CHECK(executor.submit(late) == takt::Status::kNotRunning);
    CHECK(executor.stopping());
    CHECK(executor.stop() == takt::Status::kNotRunning);

    // Started again after stop().
    REQUIRE(executor.start(worker_config()) == takt::Status::kOk);
    CHECK(!executor.stopping());
    REQUIRE(executor.submit(late) == takt::Status::kOk);
    CHECK(finish(late) == takt::Status::kOk);
    CHECK(executor.stop() == takt::Status::kOk);
}

TEST_CASE(task_executor_stop_cancel_cancels_queued_jobs) {
    static Job blocking{};
    static std::array<Job, 3U> waiting{};
    blocking.wait_until = &cancel_executor_stopping;
    REQUIRE(g_cancel_executor.start(worker_config()) == takt::Status::kOk);
    REQUIRE(g_cancel_executor.submit(blocking) == takt::Status::kOk);
    REQUIRE(wait_started(blocking));
    for (Job& job : waiting) {
        REQUIRE(g_cancel_executor.submit(job) == takt::Status::kOk);
    }
    // The single worker is busy with the blocking job, which returns once stop() has begun; the
    // worker then exits without taking another job.
    CHECK(g_cancel_executor.stop(takt::StopMode::kCancel) == takt::Status::kOk);
    CHECK(blocking.state() == takt::TaskState::kDone);
    for (const Job& job : waiting) {
        CHECK(job.state() == takt::TaskState::kCancelled);
        CHECK(job.runs.load(std::memory_order_relaxed) == 0);
    }
}

TEST_CASE(task_executor_jobs_submit_jobs_and_request_stop) {
    CHECK(g_chain_executor.start(worker_config(), 0ms) == takt::Status::kInvalidArgument);
    CHECK(!g_chain_executor.running());

    // first submits second; second refuses new jobs, then fails to submit third.
    static ChainJob first{};
    static ChainJob second{};
    static ChainJob third{};
    first.next = &second;
    second.stop_first = true;
    second.next = &third;
    REQUIRE(g_chain_executor.start(worker_config()) == takt::Status::kOk);
    REQUIRE(g_chain_executor.submit(first) == takt::Status::kOk);
    CHECK(finish(first) == takt::Status::kOk);
    CHECK(first.submitted == takt::Status::kOk);
    CHECK(finish(second) == takt::Status::kOk);
    CHECK(second.state() == takt::TaskState::kDone);
    CHECK(second.submitted == takt::Status::kNotRunning);
    CHECK(third.state() == takt::TaskState::kIdle);

    // request_stop() only refuses new jobs: the workers go on until stop().
    CHECK(g_chain_executor.stopping());
    CHECK(g_chain_executor.running());
    CHECK(g_chain_executor.submit(third) == takt::Status::kNotRunning);
    CHECK(g_chain_executor.stop() == takt::Status::kOk);
    CHECK(!g_chain_executor.running());
}

TEST_CASE(task_executor_activation_and_deadlines) {
    RecordingJob job{};
    takt::TaskExecutor<1U, 4U> executor{&fake_now};

    // Submitted at 100 ms, run at 120 ms: release is the submission, lateness 20 ms, deadline met.
    g_now_ns = takt::Duration{100ms}.count();
    REQUIRE(executor.submit(job, takt::Deadline::at(takt::TimePoint{150ms})) == takt::Status::kOk);
    g_now_ns = takt::Duration{120ms}.count();
    CHECK(executor.run_pending(1U) == 1U);
    CHECK(job.last.now == takt::TimePoint{120ms});
    CHECK(job.last.release == takt::TimePoint{100ms});
    CHECK(job.last.deadline.time_point() == takt::TimePoint{150ms});
    CHECK(job.last.sequence == 0U);
    CHECK(job.last.missed == 0U);

    // Submitted again with a deadline that passes before it runs: a deadline miss.
    REQUIRE(executor.submit(job, takt::Deadline::at(takt::TimePoint{125ms})) == takt::Status::kOk);
    g_now_ns = takt::Duration{130ms}.count();
    CHECK(executor.run_pending(1U) == 1U);
    CHECK(job.last.sequence == 1U);
    CHECK(job.state() == takt::TaskState::kDone);  // A miss is counted, not an error.

    // Without a deadline: never a miss.
    REQUIRE(executor.submit(job) == takt::Status::kOk);
    CHECK(executor.run_pending(1U) == 1U);
    CHECK(job.last.deadline.is_never());

    takt::TaskStatistics statistics{};
    REQUIRE(job.try_statistics(statistics));
    CHECK(statistics.runs == 3U);
    CHECK(statistics.deadline_misses == 1U);
    CHECK(statistics.max_lateness_ns == takt::Duration{20ms}.count());
    CHECK(statistics.overruns == 0U);  // Jobs have no budget.
}

TEST_CASE(task_executor_and_scheduler_never_share_a_task) {
    Job job{};
    takt::TaskScheduler<1U> scheduler{&fake_now};
    takt::TaskExecutor<1U, 4U> executor{};

    // In a scheduler: an executor refuses it, and it stays scheduled.
    REQUIRE(scheduler.add(job, takt::TaskSchedule::periodic(10ms)) == takt::Status::kOk);
    CHECK(executor.submit(job) == takt::Status::kAlreadyExists);
    CHECK(job.state() == takt::TaskState::kScheduled);
    REQUIRE(scheduler.remove(job) == takt::Status::kOk);

    // Queued in an executor: a scheduler refuses it.
    REQUIRE(executor.submit(job) == takt::Status::kOk);
    CHECK(scheduler.add(job, takt::TaskSchedule::periodic(10ms)) == takt::Status::kAlreadyExists);
    CHECK(scheduler.size() == 0U);
    CHECK(executor.run_pending(1U) == 1U);

    // Finished: a scheduler may take it.
    CHECK(scheduler.add(job, takt::TaskSchedule::periodic(10ms)) == takt::Status::kOk);
    CHECK(scheduler.remove(job) == takt::Status::kOk);
}

TEST_CASE(task_executor_stop_without_workers_cancels) {
    Job job{};
    takt::TaskExecutor<1U, 4U> executor{};
    REQUIRE(executor.submit(job) == takt::Status::kOk);
    CHECK(executor.stop(takt::StopMode::kDrain) == takt::Status::kNotRunning);
    CHECK(job.state() == takt::TaskState::kCancelled);  // Never run on the control thread.
}

// NOLINTNEXTLINE(readability-function-cognitive-complexity): a stress loop with several checks
TEST_CASE(task_executor_submits_racing_stop) {
    // Several producers keep submitting their jobs while stop() runs: afterwards every job is finished
    // or idle, none is left queued or running, and later submits are refused.
    constexpr std::size_t kProducers{4U};
    constexpr std::size_t kJobsPerProducer{8U};
    static std::array<std::array<Job, kJobsPerProducer>, kProducers> jobs{};
    static takt::TaskExecutor<2U, 16U> executor{};
    REQUIRE(executor.start(worker_config()) == takt::Status::kOk);
    std::atomic<std::int32_t> refused{0};
    std::array<std::thread, kProducers> producers{};
    for (std::size_t p{0U}; p < kProducers; ++p) {
        producers[p] = std::thread{[p, &refused]() {
            bool stopped{false};
            const takt::Deadline deadline{takt::Deadline::after(10s)};
            for (std::int32_t round{0}; (round < 100'000'000) && (!stopped) && (!deadline.expired()); ++round) {
                std::this_thread::yield();
                for (Job& job : jobs[p]) {
                    const takt::TaskState state{job.state()};
                    if ((state == takt::TaskState::kIdle) || takt::is_finished(state)) {
                        if (executor.submit(job) == takt::Status::kNotRunning) {
                            stopped = true;
                        }
                    }
                }
            }
            if (stopped) {
                refused.fetch_add(1, std::memory_order_relaxed);
            }
        }};
    }
    std::this_thread::sleep_for(20ms);
    CHECK(executor.stop(takt::StopMode::kDrain) == takt::Status::kOk);
    for (std::thread& producer : producers) {
        producer.join();
    }
    CHECK(refused.load(std::memory_order_relaxed) == static_cast<std::int32_t>(kProducers));
    std::int32_t total_runs{0};
    for (const std::array<Job, kJobsPerProducer>& group : jobs) {
        for (const Job& job : group) {
            const takt::TaskState state{job.state()};
            CHECK((state == takt::TaskState::kIdle) || takt::is_finished(state));
            total_runs += job.runs.load(std::memory_order_relaxed);
        }
    }
    CHECK(total_runs > 0);
}
