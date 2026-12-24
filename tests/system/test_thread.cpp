#include <array>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <thread>

#if !defined(_WIN32)
#include <pthread.h>
#endif

#include "takt/core/status.hpp"
#include "takt/system/memory.hpp"
#include "takt/system/thread.hpp"
#include "test_framework.hpp"
#if defined(_WIN32)
#include "test_platform.hpp"
#endif

namespace {

/// The calling thread's name (on Windows, its description), as set by RtThread or
/// set_current_thread_name().
void read_thread_name(std::array<char, 16U>& name) {
#if defined(_WIN32)
    PWSTR description{nullptr};
    if (SUCCEEDED(::GetThreadDescription(::GetCurrentThread(), &description))) {
        static_cast<void>(::WideCharToMultiByte(CP_UTF8, 0U, description, -1, name.data(),
                                                static_cast<int>(name.size()), nullptr, nullptr));
        static_cast<void>(::LocalFree(description));
    }
#else
    static_cast<void>(::pthread_getname_np(::pthread_self(), name.data(), name.size()));
#endif
}

struct ThreadProbe final {
    std::atomic<bool> ran{false};
    std::atomic<std::int32_t> cpu{-1};
    takt::SchedPolicy policy{takt::SchedPolicy::kOther};
    std::int32_t priority{-1};
    std::array<char, 16U> name{};
};

void probe_entry(void* const context) noexcept {
    ThreadProbe* const probe{static_cast<ThreadProbe*>(context)};
    takt::prefault_stack<16U * 1024U>();
    probe->cpu.store(takt::current_cpu());
    static_cast<void>(takt::get_current_thread_scheduling(probe->policy, probe->priority));
    read_thread_name(probe->name);
    probe->ran.store(true);
}

}  // namespace

TEST_CASE(cpu_set_operations) {
    takt::CpuSet set{};
    CHECK(set.empty());
    CHECK(takt::is_ok(set.add(3U)));
    CHECK(set.add(takt::CpuSet::kMaxCpus) == takt::Status::kInvalidArgument);
    CHECK(set.contains(3U));
    CHECK(!set.contains(2U));
    CHECK(set.count() == 1U);
    set.remove(3U);
    CHECK(set.empty());
    CHECK(takt::CpuSet::single(0U).contains(0U));
}

TEST_CASE(rt_thread_normal_policy_with_affinity) {
    ThreadProbe probe{};
    takt::ThreadConfig config{};
    config.name = "probe";
    config.policy = takt::SchedPolicy::kOther;
    config.priority = 0;
    config.affinity = takt::CpuSet::single(0U);
    config.stack_size = std::size_t{256U} * 1024U;

    takt::RtThread thread{};
#if defined(__ANDROID__) || defined(__APPLE__)
    // Bionic cannot create a thread with an affinity (the thread sets its own instead), and macOS and
    // iOS have none.
    CHECK(thread.start(config, &probe_entry, &probe) == takt::Status::kNotSupported);
    CHECK(!thread.joinable());
    config.affinity = takt::CpuSet{};
#endif
    REQUIRE(takt::is_ok(thread.start(config, &probe_entry, &probe)));
    CHECK(thread.joinable());
    CHECK(thread.start(config, &probe_entry, &probe) == takt::Status::kAlreadyRunning);
    CHECK(takt::is_ok(thread.join()));
    CHECK(!thread.joinable());
    CHECK(thread.join() == takt::Status::kNotRunning);

    CHECK(probe.ran.load());
#if !defined(__ANDROID__) && !defined(__APPLE__)
    CHECK(probe.cpu.load() == 0);
#endif
    CHECK(probe.policy == takt::SchedPolicy::kOther);
    CHECK(std::strcmp(probe.name.data(), "probe") == 0);
}

TEST_CASE(rt_thread_fifo_applied_or_denied) {
    ThreadProbe probe{};
    takt::ThreadConfig config{};
    config.name = "fifo-probe";
    config.policy = takt::SchedPolicy::kFifo;
    config.priority = 10;

    takt::RtThread thread{};
    const takt::Status status{thread.start(config, &probe_entry, &probe)};
#if defined(_WIN32) || defined(__APPLE__)
    CHECK(status == takt::Status::kNotSupported);  // Windows, macOS and iOS have no real-time policies.
#else
    // Unprivileged environments (CI, WSL without rtprio limits) must report, not silently ignore.
    CHECK((status == takt::Status::kOk) || (status == takt::Status::kPermissionDenied));
#endif
    if (takt::is_ok(status)) {
        CHECK(takt::is_ok(thread.join()));
        CHECK(probe.policy == takt::SchedPolicy::kFifo);
        CHECK(probe.priority == 10);
    }
}

TEST_CASE(rt_thread_rejects_invalid_config) {
    ThreadProbe probe{};
    takt::RtThread thread{};
    takt::ThreadConfig config{};
    config.policy = takt::SchedPolicy::kFifo;
    config.priority = 0;  // FIFO requires 1..99.
    CHECK(thread.start(config, &probe_entry, &probe) == takt::Status::kInvalidArgument);
    config.policy = takt::SchedPolicy::kOther;
    config.name = "name-longer-than-15";
    CHECK(thread.start(config, &probe_entry, &probe) == takt::Status::kInvalidArgument);
    config.name = nullptr;
    CHECK(thread.start(config, nullptr, &probe) == takt::Status::kInvalidArgument);
    CHECK(!thread.joinable());
}

TEST_CASE(current_thread_configuration) {
    std::thread worker{[]() {
        CHECK(takt::is_ok(takt::set_current_thread_name("worker")));
        CHECK(takt::set_current_thread_name("this-name-is-too-long") == takt::Status::kInvalidArgument);
        CHECK(takt::set_current_thread_affinity(takt::CpuSet{}) == takt::Status::kInvalidArgument);
#if defined(__APPLE__)
        // macOS and iOS do not bind threads to CPUs, nor tell where one runs.
        CHECK(takt::set_current_thread_affinity(takt::CpuSet::single(0U)) == takt::Status::kNotSupported);
        CHECK(takt::current_cpu() == -1);
#else
        CHECK(takt::is_ok(takt::set_current_thread_affinity(takt::CpuSet::single(0U))));
        CHECK(takt::current_cpu() == 0);
        // No CPU of the set exists.
        CHECK(takt::set_current_thread_affinity(takt::CpuSet::single(takt::CpuSet::kMaxCpus - 1U)) ==
              takt::Status::kInvalidArgument);
#endif
        CHECK(takt::is_ok(takt::set_current_thread_scheduling(takt::SchedPolicy::kOther, 0)));
        takt::SchedPolicy policy{takt::SchedPolicy::kFifo};
        std::int32_t priority{-1};
        CHECK(takt::is_ok(takt::get_current_thread_scheduling(policy, priority)));
        CHECK(policy == takt::SchedPolicy::kOther);
        CHECK(priority == 0);
#if defined(_WIN32) || defined(__APPLE__)
        CHECK(takt::set_current_thread_scheduling(takt::SchedPolicy::kRoundRobin, 10) == takt::Status::kNotSupported);
#endif
    }};
    worker.join();
}

TEST_CASE(apply_to_current_thread_stops_at_first_error) {
    std::thread worker{[]() {
        takt::ThreadConfig config{};
        config.name = "applied";
        config.policy = takt::SchedPolicy::kOther;
        config.priority = 0;
        CHECK(takt::is_ok(takt::apply_to_current_thread(config)));
        // A bad name fails first, before the invalid priority is looked at.
        config.name = "this-name-is-too-long";
        config.priority = 7;
        CHECK(takt::apply_to_current_thread(config) == takt::Status::kInvalidArgument);
        // No name: the scheduling is applied and rejects the priority.
        config.name = nullptr;
        CHECK(takt::apply_to_current_thread(config) == takt::Status::kInvalidArgument);
    }};
    worker.join();
}
