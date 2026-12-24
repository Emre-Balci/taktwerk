#include <cstdio>
#include <cstdlib>
#include <cstring>

#if defined(_WIN32)
#include <crtdbg.h>

#include "test_platform.hpp"
#endif

#include "test_framework.hpp"

namespace test {
namespace {
std::atomic<std::uint32_t> g_failures{0U};

bool path_has_group(const char* const file, const char* const group) noexcept {
    const std::size_t length{std::strlen(group)};
    for (const char* cursor{file}; *cursor != '\0'; ++cursor) {
        const char separator{*cursor};
        if (((separator == '/') || (separator == '\\')) && (std::strncmp(cursor + 1, group, length) == 0) &&
            (cursor[length + 1] == separator)) {
            return true;
        }
    }
    return false;
}
}  // namespace

Registry& Registry::instance() noexcept {
    static Registry registry{};
    return registry;
}

void Registry::add(const char* const name, const char* const file, const TestFunction function) noexcept {
    if (count_ >= kMaxTests) {
        std::fprintf(stderr, "too many tests, raise Registry::kMaxTests\n");
        std::abort();
    }
    cases_[count_] = TestCase{name, file, function};
    ++count_;
}

void report_failure(const char* const file, const std::int32_t line, const char* const expression) noexcept {
    g_failures.fetch_add(1U, std::memory_order_relaxed);
    std::fprintf(stderr, "  FAILED %s:%d: %s\n", file, line, expression);
}

std::uint32_t failure_count() noexcept {
    return g_failures.load(std::memory_order_relaxed);
}

}  // namespace test

/// Usage: <test program> [--group <name>] [substring]: runs the tests whose file path contains the
/// directory <name> (for example concurrency) and whose name contains substring. Either filter may
/// be left out; a run that matches no test ends with failure.
// NOLINTNEXTLINE(readability-function-cognitive-complexity): argument parsing and the run loop in one place
int main(const int argc, const char* const argv[]) {
#if defined(_WIN32)
    // A failure must end the run, not wait for someone to close a dialog: the debug C runtime reports
    // its assertions and errors on stderr, and abort() and crashes end the process at once.
    static_cast<void>(_CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_FILE));
    static_cast<void>(_CrtSetReportFile(_CRT_ASSERT, _CRTDBG_FILE_STDERR));
    static_cast<void>(_CrtSetReportMode(_CRT_ERROR, _CRTDBG_MODE_FILE));
    static_cast<void>(_CrtSetReportFile(_CRT_ERROR, _CRTDBG_FILE_STDERR));
    static_cast<void>(_set_abort_behavior(0U, _WRITE_ABORT_MSG | _CALL_REPORTFAULT));
    static_cast<void>(::SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX));
#endif
    const char* filter{nullptr};
    const char* group{nullptr};
    for (int i{1}; i < argc; ++i) {
        if (std::strcmp(argv[i], "--group") == 0) {
            if ((i + 1) >= argc) {
                std::fprintf(stderr, "usage: %s [--group <name>] [substring]\n", argv[0]);
                return EXIT_FAILURE;
            }
            ++i;
            group = argv[i];
        } else {
            filter = argv[i];
        }
    }
    const test::Registry& registry{test::Registry::instance()};
    std::uint32_t run{0U};
    std::uint32_t failed{0U};
    for (std::size_t i{0U}; i < registry.size(); ++i) {
        const test::TestCase& test_case{registry.at(i)};
        if ((filter != nullptr) && (std::strstr(test_case.name, filter) == nullptr)) {
            continue;
        }
        if ((group != nullptr) && !test::path_has_group(test_case.file, group)) {
            continue;
        }
        const std::uint32_t before{test::failure_count()};
        std::printf("[ RUN  ] %s\n", test_case.name);
        std::fflush(stdout);
        test_case.function();
        const bool ok{test::failure_count() == before};
        std::printf("[ %s ] %s\n", ok ? " OK " : "FAIL", test_case.name);
        ++run;
        failed += ok ? 0U : 1U;
    }
    std::printf("\n%u test(s) run, %u failed\n", run, failed);
    if (((filter != nullptr) || (group != nullptr)) && (run == 0U)) {
        if (group != nullptr) {
            if (filter != nullptr) {
                std::fprintf(stderr, "no test matches '%s' in group '%s'\n", filter, group);
            } else {
                std::fprintf(stderr, "no test matches group '%s'\n", group);
            }
        } else {
            std::fprintf(stderr, "no test matches '%s'\n", filter);
        }
        return EXIT_FAILURE;
    }
    return (failed == 0U) ? EXIT_SUCCESS : EXIT_FAILURE;
}
