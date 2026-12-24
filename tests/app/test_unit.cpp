#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

#include "takt/app/unit.hpp"
#include "takt/core/status.hpp"
#include "test_framework.hpp"

namespace {

/// Counts its hook calls; each hook can be made to fail.
class CountingUnit final : public takt::Unit {
public:
    explicit CountingUnit(const std::string_view name) noexcept : Unit{name} {}

    std::int32_t initialized{0};
    std::int32_t started{0};
    std::int32_t stopped{0};
    std::int32_t shut_down{0};
    takt::Status initialize_result{takt::Status::kOk};
    takt::Status start_result{takt::Status::kOk};

private:
    takt::Status on_initialize() noexcept override {
        ++initialized;
        return initialize_result;
    }
    takt::Status on_start() noexcept override {
        ++started;
        return start_result;
    }
    void on_stop() noexcept override {
        ++stopped;
    }
    void on_shutdown() noexcept override {
        ++shut_down;
    }
};

/// Uses every default hook.
class PlainUnit final : public takt::Unit {
public:
    PlainUnit() noexcept : Unit{"plain"} {}
};

}  // namespace

TEST_CASE(unit_lifecycle) {
    CountingUnit unit{"engine"};
    CHECK(std::string_view{unit.name()} == "engine");
    CHECK(unit.state() == takt::UnitState::kCreated);
    CHECK(std::string_view{takt::to_string(unit.state())} == "created");

    CHECK(unit.start() == takt::Status::kInvalidArgument);  // Not initialised.
    CHECK(unit.started == 0);
    CHECK(unit.initialize() == takt::Status::kOk);
    CHECK(unit.state() == takt::UnitState::kInitialized);
    CHECK(unit.initialize() == takt::Status::kInvalidArgument);  // Called in the wrong state.
    CHECK(unit.initialized == 1);

    CHECK(unit.start() == takt::Status::kOk);
    CHECK(unit.state() == takt::UnitState::kRunning);
    CHECK(unit.start() == takt::Status::kAlreadyRunning);

    unit.stop();
    CHECK(unit.state() == takt::UnitState::kInitialized);
    unit.stop();  // Not running: nothing happens.
    CHECK(unit.stopped == 1);
    CHECK(unit.start() == takt::Status::kOk);  // Restarted.

    unit.shutdown();  // Stops first.
    CHECK(unit.stopped == 2);
    CHECK(unit.shut_down == 1);
    CHECK(unit.state() == takt::UnitState::kCreated);
    unit.shutdown();  // Nothing left to do.
    CHECK(unit.shut_down == 1);

    CHECK(unit.initialize() == takt::Status::kOk);  // Initialised again after a shutdown.
    unit.shutdown();
}

TEST_CASE(unit_failing_hooks_keep_the_state) {
    CountingUnit unit{"gateway"};
    unit.initialize_result = takt::Status::kNotFound;
    CHECK(unit.initialize() == takt::Status::kNotFound);
    CHECK(unit.state() == takt::UnitState::kCreated);

    unit.initialize_result = takt::Status::kOk;
    CHECK(unit.initialize() == takt::Status::kOk);
    unit.start_result = takt::Status::kDisconnected;
    CHECK(unit.start() == takt::Status::kDisconnected);
    CHECK(unit.state() == takt::UnitState::kInitialized);
    unit.shutdown();
    CHECK(unit.stopped == 0);  // It never ran.
    CHECK(unit.shut_down == 1);
}

TEST_CASE(unit_default_hooks) {
    PlainUnit unit{};
    CHECK(unit.initialize() == takt::Status::kOk);
    CHECK(unit.start() == takt::Status::kOk);
    unit.shutdown();
    CHECK(unit.state() == takt::UnitState::kCreated);
    CHECK(std::string_view{takt::to_string(takt::UnitState::kRunning)} == "running");
}

TEST_CASE(unit_dependencies) {
    CountingUnit unit{"control"};
    std::array<CountingUnit*, takt::kMaxUnitDependencies + 1U> others{};
    static CountingUnit d0{"d0"};
    static CountingUnit d1{"d1"};
    static CountingUnit d2{"d2"};
    static CountingUnit d3{"d3"};
    static CountingUnit d4{"d4"};
    static CountingUnit d5{"d5"};
    static CountingUnit d6{"d6"};
    static CountingUnit d7{"d7"};
    static CountingUnit d8{"d8"};
    others = {{&d0, &d1, &d2, &d3, &d4, &d5, &d6, &d7, &d8}};

    CHECK(unit.depends_on(unit) == takt::Status::kInvalidArgument);
    CHECK(unit.depends_on(d0) == takt::Status::kOk);
    CHECK(unit.depends_on(d0) == takt::Status::kAlreadyExists);
    for (std::size_t i{1U}; i < takt::kMaxUnitDependencies; ++i) {
        CHECK(unit.depends_on(*others[i]) == takt::Status::kOk);
    }
    CHECK(unit.dependency_count() == takt::kMaxUnitDependencies);
    CHECK(unit.depends_on(*others[takt::kMaxUnitDependencies]) == takt::Status::kResourceLimit);
    CHECK(&unit.dependency(0U) == &d0);
    CHECK(&unit.dependency(7U) == &d7);
}

TEST_CASE(unit_names) {
    CHECK(takt::Unit::is_valid_name("can0"));
    CHECK(!takt::Unit::is_valid_name(""));
    CHECK(takt::Unit::is_valid_name("0123456789012345678901234567890"));    // 31 characters
    CHECK(!takt::Unit::is_valid_name("01234567890123456789012345678901"));  // 32
    const std::array<char, 3U> with_nul{{'a', '\0', 'b'}};
    CHECK(!takt::Unit::is_valid_name(std::string_view{with_nul.data(), with_nul.size()}));

    // A name read into a reused buffer is copied.
    std::array<char, 8U> buffer{{'c', 'a', 'n', '1', '\0', '\0', '\0', '\0'}};
    const CountingUnit unit{std::string_view{buffer.data(), 4U}};
    buffer.fill('x');
    CHECK(std::string_view{unit.name()} == "can1");
}
