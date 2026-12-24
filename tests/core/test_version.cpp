#include <cstring>

#include "takt/core/version.hpp"
#include "test_framework.hpp"

#define TAKT_TEST_STRINGIFY_(value) #value
#define TAKT_TEST_STRINGIFY(value) TAKT_TEST_STRINGIFY_(value)

TEST_CASE(version_macros_agree) {
    // Compile-time facts: a CHECK on a constant is MSVC C4127.
    static_assert(TAKT_VERSION_MAJOR >= 0, "the major version is not negative");
    static_assert(TAKT_VERSION_MINOR >= 0, "the minor version is not negative");
    static_assert(TAKT_VERSION_PATCH >= 0, "the patch version is not negative");

    const char* const expected = TAKT_TEST_STRINGIFY(TAKT_VERSION_MAJOR) "." TAKT_TEST_STRINGIFY(
        TAKT_VERSION_MINOR) "." TAKT_TEST_STRINGIFY(TAKT_VERSION_PATCH);
    CHECK(std::strcmp(TAKT_VERSION_STRING, expected) == 0);
}
