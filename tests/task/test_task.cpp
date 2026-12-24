#include <atomic>
#include <chrono>
#include <cstdint>
#include <limits>
#include <string_view>
#include <thread>

#include "takt/core/status.hpp"
#include "takt/task/task.hpp"
#include "takt/time/clock.hpp"
#include "takt/time/deadline.hpp"
#include "test_framework.hpp"

using namespace std::chrono_literals;

namespace {

// A fake clock: tests set the time, and tasks advance it while they "run".
std::int64_t g_fake_ns{0};

takt::TimePoint fake_now() noexcept {
    return takt::TimePoint{takt::Duration{g_fake_ns}};
}

constexpr takt::TimePoint at(const std::int64_t ns) noexcept {
    return takt::TimePoint{takt::Duration{ns}};
}

/// Takes `work_ns` of fake time per run and returns `result`.
class StepTask final : public takt::Task {
public:
    StepTask() noexcept : Task{"step"} {}

    std::int64_t work_ns{0};
    takt::Status result{takt::Status::kOk};
    std::uint64_t last_sequence{0U};
    std::uint64_t last_missed{0U};

private:
    takt::Status run(const takt::TaskActivation& activation) noexcept override {
        last_sequence = activation.sequence;
        last_missed = activation.missed;
        g_fake_ns += work_ns;
        return result;
    }
};

takt::TaskActivation activation_at(const std::int64_t now_ns, const std::int64_t release_ns,
                                   const takt::Deadline deadline = takt::Deadline::never(),
                                   const std::uint64_t missed = 0U) noexcept {
    return takt::TaskActivation{at(now_ns), at(release_ns), deadline, 0U, missed};
}

takt::TaskStatistics statistics_of(const takt::Task& task) noexcept {
    takt::TaskStatistics statistics{};
    static_cast<void>(task.try_statistics(statistics));
    return statistics;
}

}  // namespace

TEST_CASE(task_initial_state_names_and_strings) {
    const StepTask task{};
    CHECK(task.state() == takt::TaskState::kIdle);
    CHECK(std::string_view{task.name()} == "step");
    CHECK(!task.cancel_requested());
    const takt::TaskStatistics statistics{statistics_of(task)};
    CHECK(statistics.runs == 0U);
    CHECK(statistics.last_status == takt::Status::kOk);

    CHECK(std::string_view{takt::to_string(takt::TaskState::kQueued)} == "queued");
    CHECK(std::string_view{takt::to_string(takt::TaskState::kCancelled)} == "cancelled");
    CHECK(takt::is_finished(takt::TaskState::kDone));
    CHECK(takt::is_finished(takt::TaskState::kFailed));
    CHECK(takt::is_finished(takt::TaskState::kCancelled));
    CHECK(!takt::is_finished(takt::TaskState::kRunning));
    CHECK(!takt::is_finished(takt::TaskState::kIdle));
}

TEST_CASE(task_statistics_arithmetic) {
    StepTask task{};
    using takt::detail::TaskAccess;

    // Run 1: starts 2 ms late, works 3 ms, budget 2 ms (overrun), deadline at 4 ms (missed).
    g_fake_ns = 2'000'000;
    task.work_ns = 3'000'000;
    CHECK(TaskAccess::execute(task, activation_at(2'000'000, 0, takt::Deadline::at(at(4'000'000)), 1U), 2ms,
                              &fake_now) == takt::Status::kOk);
    takt::TaskStatistics statistics{statistics_of(task)};
    CHECK(statistics.runs == 1U);
    CHECK(statistics.overruns == 1U);
    CHECK(statistics.deadline_misses == 1U);
    CHECK(statistics.missed_activations == 1U);
    CHECK(statistics.last_execution_ns == 3'000'000);
    CHECK(statistics.min_execution_ns == 3'000'000);
    CHECK(statistics.max_execution_ns == 3'000'000);
    CHECK(statistics.max_lateness_ns == 2'000'000);

    // Run 2: on time, 1 ms, fails, within budget and deadline.
    g_fake_ns = 10'000'000;
    task.work_ns = 1'000'000;
    task.result = takt::Status::kTimeout;
    CHECK(TaskAccess::execute(task, activation_at(10'000'000, 10'000'000, takt::Deadline::at(at(20'000'000))), 2ms,
                              &fake_now) == takt::Status::kTimeout);
    statistics = statistics_of(task);
    CHECK(statistics.runs == 2U);
    CHECK(statistics.failures == 1U);
    CHECK(statistics.overruns == 1U);
    CHECK(statistics.deadline_misses == 1U);
    CHECK(statistics.min_execution_ns == 1'000'000);
    CHECK(statistics.max_execution_ns == 3'000'000);
    CHECK(statistics.total_execution_ns == 4'000'000);
    CHECK(statistics.last_status == takt::Status::kTimeout);

    // Run 3: a release after the start (another clock's jitter) counts as no lateness; no budget.
    g_fake_ns = 20'000'000;
    task.work_ns = 5'000'000;
    task.result = takt::Status::kOk;
    CHECK(TaskAccess::execute(task, activation_at(20'000'000, 21'000'000), takt::Duration::zero(), &fake_now) ==
          takt::Status::kOk);
    statistics = statistics_of(task);
    CHECK(statistics.overruns == 1U);  // Zero budget: no overrun.
    CHECK(statistics.max_lateness_ns == 2'000'000);
    CHECK(statistics.last_status == takt::Status::kOk);
    CHECK(statistics.total_execution_ns == 9'000'000);
    CHECK(TaskAccess::runs(task) == 3U);
}

TEST_CASE(task_statistics_saturate) {
    StepTask task{};
    using takt::detail::TaskAccess;
    constexpr std::int64_t kHuge{std::numeric_limits<std::int64_t>::max() / 2};
    for (std::int32_t i{0}; i < 3; ++i) {
        g_fake_ns = 0;
        task.work_ns = kHuge + 1;
        static_cast<void>(TaskAccess::execute(task, activation_at(0, 0), takt::Duration::zero(), &fake_now));
    }
    const takt::TaskStatistics statistics{statistics_of(task)};
    CHECK(statistics.total_execution_ns == std::numeric_limits<std::int64_t>::max());
    CHECK(statistics.runs == 3U);
}

TEST_CASE(task_claim_and_cancel_requests) {
    StepTask task{};
    using takt::detail::TaskAccess;
    takt::TaskState previous{takt::TaskState::kRunning};

    CHECK(TaskAccess::claim(task, takt::TaskState::kQueued, previous) == takt::Status::kOk);
    CHECK(previous == takt::TaskState::kIdle);
    CHECK(task.state() == takt::TaskState::kQueued);
    CHECK(TaskAccess::claim(task, takt::TaskState::kScheduled, previous) == takt::Status::kAlreadyExists);

    // A cancel after the claim survives the state changes of the runner.
    task.cancel();
    CHECK(task.cancel_requested());
    TaskAccess::set_state(task, takt::TaskState::kRunning);
    CHECK(task.state() == takt::TaskState::kRunning);
    CHECK(task.cancel_requested());
    TaskAccess::set_state(task, takt::TaskState::kCancelled);
    CHECK(task.state() == takt::TaskState::kCancelled);

    // A finished task can be claimed again; the claim clears the old cancel request.
    CHECK(TaskAccess::claim(task, takt::TaskState::kQueued, previous) == takt::Status::kOk);
    CHECK(previous == takt::TaskState::kCancelled);
    CHECK(!task.cancel_requested());
    TaskAccess::set_state(task, takt::TaskState::kIdle);
}

TEST_CASE(task_trigger_and_suspension_requests) {
    StepTask task{};
    using takt::detail::TaskAccess;
    CHECK(!TaskAccess::take_trigger(task));
    task.trigger();
    task.trigger();  // Coalesced.
    CHECK(TaskAccess::take_trigger(task));
    CHECK(!TaskAccess::take_trigger(task));
    task.trigger();
    TaskAccess::clear_trigger(task);
    CHECK(!TaskAccess::take_trigger(task));

    CHECK(!TaskAccess::suspension_requested(task));
    task.suspend();
    CHECK(TaskAccess::suspension_requested(task));
    task.resume();
    CHECK(!TaskAccess::suspension_requested(task));
    TaskAccess::request_suspension(task, true);
    CHECK(TaskAccess::suspension_requested(task));
    CHECK(task.state() == takt::TaskState::kIdle);  // Requests never change the state.

    TaskAccess::set_submission(task, at(1234), takt::Deadline::at(at(5678)));
    CHECK(TaskAccess::submission_release(task) == at(1234));
    CHECK(TaskAccess::submission_deadline(task).time_point() == at(5678));
}

TEST_CASE(task_wait_until) {
    StepTask task{};
    using takt::detail::TaskAccess;
    CHECK(takt::wait_until_finished(task, takt::Deadline::after(1s), takt::Duration::zero()) ==
          takt::Status::kInvalidArgument);
    CHECK(takt::wait_until_finished(task, takt::Deadline::after(5ms)) == takt::Status::kTimeout);
    CHECK(takt::wait_until_state(task, takt::TaskState::kIdle, takt::Deadline{}) == takt::Status::kOk);
    CHECK(takt::wait_until_finished(task, takt::Deadline{}) == takt::Status::kTimeout);  // Expired at once.

    // Another thread finishes the task while this one waits.
    takt::TaskState previous{};
    REQUIRE(TaskAccess::claim(task, takt::TaskState::kQueued, previous) == takt::Status::kOk);
    std::thread finisher{[&task]() {
        std::this_thread::sleep_for(20ms);
        TaskAccess::set_state(task, takt::TaskState::kDone);
    }};
    CHECK(takt::wait_until_finished(task, takt::Deadline::after(10s)) == takt::Status::kOk);
    CHECK(takt::wait_until_state(task, takt::TaskState::kDone, takt::Deadline::never()) == takt::Status::kOk);
    finisher.join();
}

TEST_CASE(task_runner_scopes_nest) {
    const std::int32_t first{1};
    const std::int32_t second{2};
    CHECK(takt::detail::current_runner() == nullptr);
    {
        const takt::detail::RunnerScope outer{&first};
        CHECK(takt::detail::current_runner() == &first);
        {
            const takt::detail::RunnerScope inner{&second};
            CHECK(takt::detail::current_runner() == &second);
        }
        CHECK(takt::detail::current_runner() == &first);
        std::thread other{[]() { CHECK(takt::detail::current_runner() == nullptr); }};  // Per thread.
        other.join();
    }
    CHECK(takt::detail::current_runner() == nullptr);
}

TEST_CASE(task_statistics_read_from_another_thread) {
    static StepTask task{};
    using takt::detail::TaskAccess;
    std::atomic<bool> writing{true};
    std::atomic<bool> consistent{true};
    std::thread reader{[&]() {
        std::uint64_t last_runs{0U};
        for (std::uint32_t i{0U}; (i < 1'000'000U) && writing.load(std::memory_order_acquire); ++i) {
            takt::TaskStatistics statistics{};
            if (task.try_statistics(statistics)) {
                // Every run takes 1 us: the total always matches the run count of the same snapshot.
                if ((statistics.runs < last_runs) ||
                    (statistics.total_execution_ns != static_cast<std::int64_t>(statistics.runs) * 1000)) {
                    consistent.store(false, std::memory_order_relaxed);
                }
                last_runs = statistics.runs;
            }
        }
    }};
    for (std::int32_t i{0}; i < 20'000; ++i) {
        const takt::TaskActivation activation{at(0), at(0), takt::Deadline::never(), 0U, 0U};
        static_cast<void>(TaskAccess::execute(task, activation, takt::Duration::zero(), []() noexcept {
            return takt::TimePoint{takt::Duration{1000}};
        }));  // Every run ends at 1 us.
    }
    writing.store(false, std::memory_order_release);
    reader.join();
    CHECK(consistent.load(std::memory_order_relaxed));
    CHECK(statistics_of(task).runs == 20'000U);
}
