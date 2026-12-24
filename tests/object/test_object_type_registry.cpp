#include <cstdint>
#include <string_view>

#include "takt/containers/object_pool.hpp"
#include "takt/core/status.hpp"
#include "takt/object/object_type.hpp"
#include "takt/object/object_type_registry.hpp"
#include "test_framework.hpp"

namespace {

// Configuration-created objects: gateways that take per-instance arguments.
struct GatewayArguments final {
    const char* name{""};
    std::uint32_t bitrate{0U};
};

class Gateway final : public takt::Object {
public:
    static constexpr takt::ObjectTypeOf<Gateway, takt::Object> kType{"Gateway", 7U};

    Gateway(const takt::ObjectType& type, const void* const arguments) noexcept : type_{&type} {
        if (arguments != nullptr) {
            const GatewayArguments* const typed{static_cast<const GatewayArguments*>(arguments)};
            name_ = typed->name;
            bitrate_ = typed->bitrate;
        }
    }

    [[nodiscard]] const takt::ObjectType& object_type() const noexcept override {
        return *type_;
    }
    [[nodiscard]] std::string_view name() const noexcept {
        return name_;
    }
    [[nodiscard]] std::uint32_t bitrate() const noexcept {
        return bitrate_;
    }

private:
    const takt::ObjectType* type_;
    const char* name_{""};
    std::uint32_t bitrate_{0U};
};

// A default-constructible class.
class Logger final : public takt::Object {
public:
    static constexpr takt::ObjectTypeOf<Logger, takt::Object> kType{"Logger"};
    [[nodiscard]] const takt::ObjectType& object_type() const noexcept override {
        return kType;
    }
};

// Data-defined types created by one factory.
struct InstrumentProperties final {
    std::int32_t lot_size{1};
};
using InstrumentType = takt::TypeObject<InstrumentProperties>;

class Instrument final : public takt::Object {
public:
    static constexpr takt::ObjectTypeOf<Instrument, takt::Object> kType{"Instrument"};
    Instrument(const takt::ObjectType& type, const void* /*arguments*/) noexcept : type_{&type} {}
    [[nodiscard]] const takt::ObjectType& object_type() const noexcept override {
        return *type_;
    }

private:
    const takt::ObjectType* type_;
};

}  // namespace

TEST_CASE(object_type_registry_add_and_find) {
    takt::ObjectTypeRegistry<3U> registry{};
    CHECK(registry.capacity() == 3U);
    CHECK(registry.add(Gateway::kType) == takt::Status::kOk);
    CHECK(registry.add(Logger::kType) == takt::Status::kOk);
    CHECK(registry.size() == 2U);
    CHECK(&registry[0U] == &Gateway::kType);

    CHECK(registry.find("Gateway") == &Gateway::kType);
    CHECK(registry.find("Logger") == &Logger::kType);
    CHECK(registry.find("Log") == nullptr);
    CHECK(registry.find("LoggerX") == nullptr);
    CHECK(registry.find("") == nullptr);
    // Text from a file may contain NUL characters: they never match, and nothing is read past a name.
    constexpr std::string_view kPadded{"Logger\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0", 36U};
    CHECK(registry.find(kPadded) == nullptr);
    CHECK(registry.find(kPadded.substr(0U, 7U)) == nullptr);
    CHECK(registry.find_by_id(7U) == &Gateway::kType);
    CHECK(registry.find_by_id(0U) == nullptr);  // Logger has id 0, which never matches.
    CHECK(registry.find_by_id(8U) == nullptr);
    CHECK(registry.contains(Logger::kType));
    CHECK(!registry.contains(Instrument::kType));
}

TEST_CASE(object_type_registry_rejects_duplicates) {
    takt::ObjectTypeRegistry<4U> registry{};
    REQUIRE(registry.add(Gateway::kType) == takt::Status::kOk);
    CHECK(registry.add(Gateway::kType) == takt::Status::kAlreadyExists);
    static constexpr takt::ObjectType kSameName{"Gateway", nullptr};
    CHECK(registry.add(kSameName) == takt::Status::kAlreadyExists);
    static constexpr takt::ObjectType kSameId{"Other", nullptr, 7U};
    CHECK(registry.add(kSameId) == takt::Status::kAlreadyExists);
    CHECK(registry.size() == 1U);

    takt::ObjectTypeRegistry<1U> full{};
    REQUIRE(full.add(Logger::kType) == takt::Status::kOk);
    CHECK(full.add(Gateway::kType) == takt::Status::kResourceLimit);

    takt::ObjectPool<Logger, 1U> pool{};
    takt::ObjectFactory half{takt::pool_factory(pool)};
    half.destroy = nullptr;
    CHECK(registry.add(Logger::kType, half) == takt::Status::kInvalidArgument);
}

TEST_CASE(object_type_registry_creates_with_arguments) {
    static takt::ObjectPool<Gateway, 2U> gateways{};
    takt::ObjectTypeRegistry<4U> registry{};
    REQUIRE(registry.add(Gateway::kType, takt::pool_factory(gateways)) == takt::Status::kOk);

    const GatewayArguments can0{"can0", 500'000U};
    const GatewayArguments can1{"can1", 250'000U};
    const takt::Result<Gateway*> first{registry.create_as<Gateway>("Gateway", &can0)};
    const takt::Result<Gateway*> second{registry.create_as<Gateway>("Gateway", &can1)};
    REQUIRE(first.has_value() && second.has_value());
    CHECK(first.value()->name() == "can0");
    CHECK(second.value()->bitrate() == 250'000U);
    CHECK(gateways.in_use() == 2U);

    // The pool is exhausted.
    CHECK(registry.create("Gateway", &can0).status() == takt::Status::kResourceLimit);
    CHECK(registry.create("Unknown").status() == takt::Status::kNotFound);

    CHECK(registry.destroy(*first.value()) == takt::Status::kOk);
    CHECK(registry.destroy(*second.value()) == takt::Status::kOk);
    CHECK(gateways.in_use() == 0U);
}

TEST_CASE(object_type_registry_factories_and_errors) {
    static takt::ObjectPool<Logger, 2U> loggers{};  // Room for the object create_as destroys again.
    takt::ObjectTypeRegistry<4U> registry{};
    REQUIRE(registry.add(Logger::kType, takt::pool_factory(loggers)) == takt::Status::kOk);
    static constexpr takt::ObjectType kNoFactory{"NoFactory", &takt::Object::kType};
    REQUIRE(registry.add(kNoFactory) == takt::Status::kOk);
    CHECK(registry.create("NoFactory").status() == takt::Status::kNotSupported);

    const takt::Result<takt::Object*> logger{registry.create("Logger")};  // Default-constructed.
    REQUIRE(logger.has_value());
    CHECK(logger.value()->is_a(Logger::kType));

    // create_as with the wrong class destroys the object again.
    CHECK(registry.create_as<Gateway>("Logger").status() == takt::Status::kInvalidArgument);
    CHECK(loggers.in_use() == 1U);  // Only the first logger.
    CHECK(registry.destroy(*logger.value()) == takt::Status::kOk);
    CHECK(loggers.in_use() == 0U);

    // An object of an unregistered type.
    static takt::ObjectPool<Gateway, 1U> gateways{};
    Gateway* const unregistered{gateways.create(Gateway::kType, nullptr)};
    REQUIRE(unregistered != nullptr);
    CHECK(registry.destroy(*unregistered) == takt::Status::kNotFound);
    gateways.destroy(unregistered);
}

TEST_CASE(object_type_registry_of_type_objects) {
    static constexpr InstrumentType kEquity{"Equity", InstrumentProperties{100}, Instrument::kType};
    static constexpr InstrumentType kFuture{"Future", InstrumentProperties{1}, Instrument::kType};
    static constexpr InstrumentType kIndexFuture{"IndexFuture", InstrumentProperties{10}, kFuture};
    static takt::ObjectPool<Instrument, 4U> instruments{};

    // One factory serves every instrument type; find() returns the TypeObject with its properties.
    takt::ObjectTypeRegistry<8U, InstrumentType> registry{};
    const takt::ObjectFactory factory{takt::pool_factory(instruments)};
    REQUIRE(registry.add(kEquity, factory) == takt::Status::kOk);
    REQUIRE(registry.add(kFuture, factory) == takt::Status::kOk);
    REQUIRE(registry.add(kIndexFuture, factory) == takt::Status::kOk);
    const InstrumentType* const found{registry.find("IndexFuture")};
    REQUIRE(found != nullptr);
    CHECK(found->properties().lot_size == 10);
    CHECK(found->parent_type() == &kFuture);

    const takt::Result<Instrument*> equity{registry.create_as<Instrument>("Equity")};
    const takt::Result<Instrument*> index_future{registry.create_as<Instrument>("IndexFuture")};
    REQUIRE(equity.has_value() && index_future.has_value());
    CHECK(&equity.value()->object_type() == &kEquity);
    CHECK(index_future.value()->is_a(kFuture));
    CHECK(!equity.value()->is_a(kFuture));
    CHECK(registry.destroy(*equity.value()) == takt::Status::kOk);
    CHECK(registry.destroy(*index_future.value()) == takt::Status::kOk);
    CHECK(instruments.in_use() == 0U);
}
