# taktwerk: the full guide

A C++17 foundation library for real-time applications on Linux, such as automotive control
loops and trading systems. It provides the pieces a real-time program needs. On the
real-time path, none of them allocate, block or throw, and every loop has a fixed upper bound.

It is built as three libraries:

| Library | CMake target | What it holds |
|---|---|---|
| `takt-base` | `takt::base` | The real-time foundation: error handling, arithmetic, containers, lock-free queues, time, threads, diagnostics, control, protocols, JSON and files ([components](#takt-base-components)) |
| `takt` | `takt::takt` | Patterns for building larger applications on that foundation: lifecycle units, tasks with a scheduler and an executor, active objects, signals, state machines, object types and heap-free callables ([components](#takt-components)). It links `takt-base`, so `takt::takt` gives both |
| `takt-net` | `takt::net` | The HTTPS client of the operating system's network (libcurl, WinHTTP), for the initialisation phase and non-real-time threads; optional ([components](#takt-net-components)). It links `takt-base` |

`takt-base` builds on its own: none of its files includes a header of `takt` or `takt-net`,
which a test checks.

It also builds and runs on Windows with MSVC, for tools, simulators and development, where the
same code compiles on both platforms; see [Windows](#windows) for what differs there. And on
Android (64-bit, API level 28 or later), macOS and iOS, for apps and tools; see [Android](#android)
and [macOS and iOS](#macos-and-ios).

On Linux it also builds for 32-bit x86 (`gcc-debug-32`, `gcc-release-32`: `g++ -m32`, which needs
`g++-multilib` and glibc 2.34 or later). There `takt-base` makes `time_t` and `off_t` 64-bit
(`_FILE_OFFSET_BITS=64 _TIME_BITS=64`) and uses SSE2 for floating point (`-msse2 -mfpmath=sse`), so that
doubles round as on 64-bit targets; both are public, so they reach every target linking it. These presets leave
`takt-net` out (`TAKT_BUILD_NET=OFF`): a 64-bit host rarely has a 32-bit libcurl.

## takt-base components

Headers are grouped by purpose in `include/takt/<group>/`. `#include "takt/base.hpp"` pulls in
every header of `takt-base`, `#include "takt/takt.hpp"` those of `takt` too, and
`#include "takt/net.hpp"` those of `takt-net`. Sources
and tests mirror the groups in `src/<group>/` and `tests/<group>/`.
The last column says whether a component may be used on the real-time path.

### core: foundations every other header builds on

| Header | Purpose | RT-path safe |
|---|---|---|
| `core/config.hpp` | Platform checks (Linux, Android 9 or later, macOS, iOS or Windows, C++17, no `-ffast-math` or `/fp:fast`), `TAKT_LINUX_API` (the calls of Linux beyond POSIX), cache-line and page size, `NativeHandle` (a descriptor, or a Windows `HANDLE`) | yes |
| `core/status.hpp` | `Status` (`[[nodiscard]]` enum) and `Result<T>`, used instead of exceptions | yes |
| `core/assert.hpp` | `TAKT_ASSERT`: never throws; calls a handler that must not allocate, then aborts | yes |
| `core/version.hpp` | `TAKT_VERSION_MAJOR`, `TAKT_VERSION_MINOR`, `TAKT_VERSION_PATCH` and `TAKT_VERSION_STRING`, generated from the project `VERSION` | yes |

### numeric: arithmetic without undefined behaviour

| Header | Purpose | RT-path safe |
|---|---|---|
| `numeric/integer.hpp` | Overflow-checked (`Result<T>`) and saturating integer arithmetic, range-checked integer conversions | yes |
| `numeric/float.hpp` | FTZ/DAZ, FP exception flags and traps, tolerance compare, saturating float→int | yes |
| `numeric/decimal.hpp` | `Decimal<N>`: exact fixed-point decimals (prices, quantities) with checked arithmetic, an explicit `RoundingMode` for every rounding, and text parsing and formatting | yes |
| `numeric/number_text.hpp` | `format_fixed()` writes a `double` rounded to a number of decimals without trailing zeros or `-0`; `parse_number()` reads a whole decimal text as the nearest `double` (no `inf`, `nan`, hexadecimal or spaces); both without stdio and whatever the locale | yes |

### containers: fixed capacity, no heap

| Header | Purpose | RT-path safe |
|---|---|---|
| `containers/span.hpp` | Non-owning, bounds-checked view of contiguous elements (C++17 stand-in for `std::span`) | yes |
| `containers/static_vector.hpp` | Fixed-capacity vector with inline storage | yes |
| `containers/static_string.hpp` | Fixed-capacity NUL-terminated string; appends that do not fit fail as a whole | yes |
| `containers/object_pool.hpp` | O(1) fixed-capacity object pool, replaces `new`/`delete` | yes |
| `containers/ring_buffer.hpp` | Overwrite-oldest circular buffer for sliding windows | yes |
| `containers/intrusive_list.hpp` | O(1) doubly-linked list whose links live in the elements (one hook per list an element can be in), e.g. for elements from an `ObjectPool` | yes |

### concurrency: lock-free communication between threads

| Header | Purpose | RT-path safe |
|---|---|---|
| `concurrency/spsc_queue.hpp` | Wait-free bounded single-producer/single-consumer ring buffer | yes |
| `concurrency/mpmc_queue.hpp` | Lock-free bounded multi-producer/multi-consumer queue (Vyukov), bounded CAS retries | yes |
| `concurrency/seqlock.hpp` | Single writer, many readers, "latest value" channel (e.g. quotes, sensor state) | yes |
| `concurrency/triple_buffer.hpp` | Wait-free single-writer/single-reader "latest value" channel for any copyable type; reads never fail | yes |
| `concurrency/broadcast_queue.hpp` | Wait-free single-producer/multi-consumer broadcast; each consumer has its own cursor, and a slow one skips the oldest messages with an exact loss count | yes |
| `concurrency/spin.hpp` | `cpu_relax()` pause hint for spin loops | yes |

### time: monotonic time and periodic activation

| Header | Purpose | RT-path safe |
|---|---|---|
| `time/clock.hpp` | `MonotonicClock` (CLOCK_MONOTONIC), absolute `sleep_until`, drift-free `PeriodicTimer` | yes |
| `time/deadline.hpp` | `Deadline`: one absolute timeout shared by the steps of an operation, saturating, with `never()` | yes |
| `time/timer_wheel.hpp` | `TimerWheel`: many timeouts with O(1) schedule, cancel and reschedule; never fires early, and runs a bounded number of callbacks per `advance()` | yes |

### system: process and thread set-up

| Header | Purpose | RT-path safe |
|---|---|---|
| `system/thread.hpp` | `RtThread` with explicit policy/priority/affinity, `CpuSet`, current-thread setters | init phase |
| `system/memory.hpp` | `mlockall`, glibc malloc tuning, stack pre-faulting | init phase |

### diagnostics: measuring and supervising the real-time phase

| Header | Purpose | RT-path safe |
|---|---|---|
| `diagnostics/latency_histogram.hpp` | O(1) latency recording with min/mean/max/percentiles | `record()` yes |
| `diagnostics/watchdog.hpp` | `Heartbeat` beaten by a supervised thread, `Watchdog` deadline supervision with an expiry handler | `beat()`, `check()` yes |
| `diagnostics/logger.hpp` | `Logger`: a real-time thread queues compact binary log records (wait-free, no formatting); a non-real-time thread formats and writes them, and reports dropped records. `drain_merged()` merges the loggers of several threads by time | `log()` yes, `drain()` and `drain_merged()` no |

### control: signal conditioning and feedback control for cyclic loops

| Header | Purpose | RT-path safe |
|---|---|---|
| `control/pid_controller.hpp` | `PidController`: anti-windup, derivative on measurement, holds its output on faulty input | yes |
| `control/low_pass_filter.hpp` | First-order IIR filter, configurable by cut-off frequency | yes |
| `control/moving_average.hpp` | `MovingAverage<T, N>`: boxcar average of the last N samples, without drift; skips NaN and infinity | yes |
| `control/slew_rate_limiter.hpp` | Limits the rate of change of a command | yes |
| `control/hysteresis.hpp` | Two-threshold switch (Schmitt trigger) | yes |
| `control/debouncer.hpp` | Accepts a change of a binary input after N stable samples | yes |

Choose `MovingAverage` when the window is a fixed number of samples and the settling time must be exact, and
`LowPassFilter` when a cut-off frequency is what is known and no buffer may be spent on the history.

### protocol: exchanging messages with other systems

| Header | Purpose | RT-path safe |
|---|---|---|
| `protocol/rate_limiter.hpp` | O(1) `TokenBucket` (GCRA) and exact `SlidingWindowLimiter` ("N messages per window") | yes |
| `protocol/sequence_tracker.hpp` | `SequenceTracker`: classifies sequence numbers and E2E alive counters as in order, gap, jump, duplicate, stale or invalid, with statistics | yes |
| `protocol/delimited_framer.hpp` | `DelimitedFramer`: reassembles delimiter-terminated frames (e.g. lines) from a byte stream, drops ignored bytes, truncates overlong frames and resynchronises; `ByteSet` | yes |
| `protocol/text.hpp` | Text matching (`trim`, `starts_with`, `find`, ...), checked decimal/hex parsing (`parse_hex`, `decode_hex_bytes`) and formatting into buffers or a `StaticString` | yes |
| `protocol/byte_order.hpp` | Bounds-checked big/little-endian field reads and writes, MSB/LSB-first bit tests | yes |
| `protocol/backoff.hpp` | `ExponentialBackoff`: doubling, capped, bounded retry delays (e.g. reconnecting a device) | yes |

### json: JSON text without heap

| Header | Purpose | RT-path safe |
|---|---|---|
| `json/json_reader.hpp` | `JsonReader`: a pull reader of JSON text in a caller's buffer (RFC 8259) that allocates nothing and does not recurse. The caller asks for an object, visits its members by name (`for_each_member`, `for_each_element`), reads the values it needs (`read_double`, `read_unsigned`, `read_text` with the escapes decoded, `read_decimal` for a `Decimal` written as a string or a number, exactly, `read_bool`) and skips the others (`skip_value`, nesting up to 64 levels). Strings and numbers are views into the buffer | yes (every loop is bounded by the text's length) |
| `json/json_writer.hpp` | `JsonWriter`: writes JSON into a caller's buffer, pretty-printed or compact, objects and arrays opened and closed explicitly (16 levels), numbers with a fixed number of decimals (`number`) or a `Decimal` exactly (`decimal`, without the trailing zeros of its fraction). The first error sticks, and `finish()` reports it | yes |

### file: file operations for initialisation and non-RT threads

File and device operations block in the kernel (page cache, storage, serial lines), so they belong
to the initialisation phase or to a non-real-time thread that real-time threads feed through a queue.

| Header | Purpose | RT-path safe |
|---|---|---|
| `file/file.hpp` | `File`: owning POSIX file handle (full reads/writes, positional I/O, sync, preallocate) and file-system functions | no |
| `file/whole_file.hpp` | `read_file`/`read_text_file` into a caller's buffer (also /proc and /sys), `write_file`, and crash-safe `write_file_atomically` | no |
| `file/line_reader.hpp` | `LineReader`: line-by-line reading of a text file through a fixed buffer (`\n` and `\r\n`) | no |
| `file/mapped_file.hpp` | `MappedFile`: memory mapping set up during initialisation, e.g. for reference data or a persistent state block | reading a populated, locked mapping yes |
| `file/serial_port.hpp` | `SerialPort`: raw-mode UART/USB-serial/pty with baud, parity, stop bits, RTS/CTS and exclusive access; reads and writes bounded by a `Deadline`; reports an unplugged device as `kDisconnected` | no |

## takt components

Patterns for building larger applications (an ECU, a trading system, a simulator) from the pieces
of `takt-base`. They follow the same rules: no heap, no exceptions, bounded loops, and nothing
that blocks on the real-time path. Headers are in `include/takt/<group>/` like those of
`takt-base`; link `takt::takt`.

Three base classes are designed to be derived from: `Task`, `Unit` and `Object`. A class derived from
them is `final`, or, in the middle of a hierarchy, declares a protected non-virtual destructor and no
friends (otherwise `-Wnon-virtual-dtor` or MSVC's C4265 fails the build).

### functional: callables without heap

| Header | Purpose | RT-path safe |
|---|---|---|
| `functional/inplace_function.hpp` | `InplaceFunction<R(Args...), Capacity>`: a callable (e.g. a lambda with captures) stored inside the object, as `std::function` without the heap. It must be `noexcept`, callable as const and return exactly `R`, so a dropped `[[nodiscard]] Status` does not compile | yes |

### object: run-time types without RTTI

| Header | Purpose | RT-path safe |
|---|---|---|
| `object/object_type.hpp` | `ObjectType` (name, optional id, parent; `is_a`), `ObjectTypeOf<T, Base>` for C++ classes, `TypeObject<Properties>` for types defined by data (the Type Object pattern, e.g. instrument types from reference data), the base `Object` and the checked `object_cast<T>` | yes |
| `object/object_type_registry.hpp` | `ObjectTypeRegistry`: types found by name or id, objects created through factories that receive the type and per-instance arguments (e.g. units from a configuration file); `pool_factory()` creates them in an `ObjectPool` | `find` yes; `create`/`destroy` as the factory |

### cli: command-line interfaces

| Header | Purpose | RT-path safe |
|---|---|---|
| `cli/command_line.hpp` | `CommandLine<MaxCommands>`: a command interpreter without heap for tools and consoles. Commands (name, summary, usage, handler lambda) are added by the application or by its modules through the `CommandRegistry` interface; `execute()` runs `main()` arguments or a typed line (`tokenize()`, with double quotes); `CommandArguments` gives positional arguments, flags (`--verbose`) and options (`--rate=100`); a built-in `help` | no (console thread; the handlers decide) |

### event: notification

| Header | Purpose | RT-path safe |
|---|---|---|
| `event/signal.hpp` | `Signal<void(Args...), MaxSlots>` (observer pattern): `notify()` calls the connected slots in connection order; slots may connect and disconnect during a notification; `ScopedConnection` disconnects on destruction | yes |

### state: state machines

| Header | Purpose | RT-path safe |
|---|---|---|
| `state/state_machine.hpp` | `StateMachine<State, Event, Context, Data>`: table-driven, with guards, transition actions, entry/exit actions, event data and an observer; the validated tables (`Definition`) are shared by any number of machines, e.g. one per order | yes (the `Definition` is built during initialisation) |

### task: work on threads

| Header | Purpose | RT-path safe |
|---|---|---|
| `task/task.hpp` | `Task`: the interface of the scheduler and the executor (`run()`), with a state, statistics (execution times, overruns, deadline misses, missed activations) readable from any thread, and wait-free requests (`cancel`, `trigger`, `suspend`, `resume`) | `state()`, statistics, requests yes |
| `task/task_scheduler.hpp` | `TaskScheduler`: a cyclic executive for periodic tasks (period, offset, priority, budget, deadline) and triggered tasks, on a thread of its own or driven by `run_once()`; a late task runs its latest activation and counts the skipped ones | `run_once()` yes; `add`/`start`/`stop` init phase |
| `task/task_executor.hpp` | `TaskExecutor`: a fixed pool of worker threads for one-shot jobs submitted from any thread without blocking; `stop()` drains or cancels, and never loses an accepted job | `submit()` yes; `start`/`stop` no |
| `task/active_object.hpp` | `ActiveObject`: a thread of its own that runs commands (lambdas) posted from any thread one at a time, so the state they touch needs no locks; a poll hook for the thread's periodic work, e.g. a `TimerWheel` | `post()` yes; `start`/`stop` no |

The runners (`TaskScheduler`, `TaskExecutor`, `ActiveObject`) beat `Heartbeat`s for a `Watchdog`,
parked (`TimePoint::max()`) while they are not running, so that supervision set up during
initialisation reports neither before the start nor after an orderly stop. They can be started again
after `stop()`.

### app: application structure

| Header | Purpose | RT-path safe |
|---|---|---|
| `app/unit.hpp` | `Unit`: a part of an application with `on_initialize`/`on_start`/`on_stop`/`on_shutdown` hooks and dependencies on other units; the header shows how a unit owns tasks, active objects and signal connections | `state()` yes; lifecycle init phase |
| `app/unit_manager.hpp` | `UnitManager`: brings the units up in dependency order and down in reverse; checks the wiring before any hook runs, and on a failing hook takes down exactly what the same call brought up | no (init and shutdown phase) |

See [examples/unit_application.cpp](../examples/unit_application.cpp) for an application built from
these patterns: vehicle types defined by data, a periodic sensor task publishing its speed through a
signal, a control unit's mode state machine, a logger active object, and a summary job at shutdown.

## takt-net components

The HTTPS client for services that are not real-time: it blocks, and libcurl and WinHTTP allocate inside, so use it
in the initialisation phase or on a thread that may block, never on the real-time path. The library is built where
the system has such a library: libcurl on Linux and macOS (the development package, e.g. `libcurl4-openssl-dev`),
WinHTTP on Windows; not on Android and iOS. `TAKT_BUILD_NET` is `AUTO` (build it if the library is found), `ON`
(an error if it is not) or `OFF`. Headers are in `include/takt/net/`; link `takt::net`. The `net` group is not
in `takt-base`: a test checks that no file of `takt-base` includes one of it.

### net: HTTPS requests

| Header | Purpose | RT-path safe |
|---|---|---|
| `net/http_transport.hpp` | `HttpTransport`: the interface of an HTTPS request (`send()` a `HttpRequest` of host, target, up to two extra headers, a header to capture and a timeout into a caller's buffer; the response keeps the `Location` of a redirect), so that the code that asks can be tested with a fake; `send_following_redirects()` follows the redirects of a GET to HTTPS addresses (at most `kMaxRedirects`) and drops the extra headers, such as a token, once the request leaves its host; `split_https_url()`, `is_valid_request()`, `is_header_text()`, `match_header()` | no |
| `net/http_client.hpp` | `HttpClient`: an `HttpTransport` over libcurl (system TLS and certificates) or WinHTTP (the user's proxy settings), with gzip decoding, the connection kept open between requests, a `set_user_agent()`, and `initialize_network()` / `shutdown_network()` for the process. Redirects are answers on every platform (WinHTTP's own following is turned off). An error answer (status 300 or more) whose body cannot be decoded is still an answer, with its status and no body | no |

Call `initialize_network()` once from `main()` before any thread makes a request (libcurl's global
initialisation is not thread-safe); a client belongs to the thread that makes its requests.

## Real-time rules this library follows (and you should too)

1. **Two phases.** Initialisation may allocate, block and fail. After it ends, the
   real-time phase only uses the operations marked RT-safe above.
2. **No heap on the RT path.** Containers have compile-time capacity. Queues and pools embed
   their storage, so give them static storage duration, not stack.
3. **No blocking.** Threads talk through `SpscQueue`, `MpmcQueue`, `SeqLock`, `TripleBuffer` and
   `BroadcastQueue`, never mutexes. A full queue returns `false`. The RT thread then drops the item
   or degrades; it never waits. An RT thread logs through a `Logger`, which queues the record and
   leaves formatting and I/O to a non-RT thread. Clang 20 and later check this: the functions for the real-time path are
   marked `TAKT_NONBLOCKING`, which is `[[clang::nonblocking]]`. Mark your own loop too and build it with
   `-Wfunction-effects`; then Clang reports every call below it that can allocate, lock or wait.
4. **No exceptions.** Everything is `noexcept`. Errors are `Status`/`Result<T>`, and contract
   violations go through `TAKT_ASSERT`. Library targets build with `-fno-exceptions -fno-rtti`.
5. **Explicit scheduling.** `RtThread` creates threads with `PTHREAD_EXPLICIT_SCHED`, so the policy,
   priority and affinity are set at creation and never inherited by accident. Insufficient
   privilege is reported as `kPermissionDenied`, never silently ignored.
6. **Monotonic time only.** `MonotonicClock` for timestamps. `PeriodicTimer` sleeps to absolute
   deadlines (`start + k·period`), so jitter does not accumulate. Overruns are detected and
   counted, and the schedule realigns without a catch-up burst.
7. **Floating point.**
   - `-ffast-math` is rejected at compile time.
   - `-ffp-contract=off` keeps results identical across builds.
   - Call `enable_flush_denormals()` on each RT thread to avoid denormal slowdowns.
   - Check the sticky flags with `test_fp_exceptions()`. In debug builds, `enable_fp_traps()`
     raises SIGFPE at the first faulty operation.
   - Compare with `approx_equal`, never `==`. Convert with `saturating_cast`/`saturating_round`,
     because a plain cast of an out-of-range value is undefined behaviour.
8. **Bounded loops.** Every loop has a compile-time or capacity bound, including CAS and seqlock
   retries and EINTR restarts.
9. **Integer overflow.** Signed overflow is undefined behaviour, and unsigned wrap-around is rarely
   intended. Where an operand can be out of range, use `checked_add/sub/mul/div` (they return
   `Result<T>` with `kOverflow`) or the `saturating_*` versions. Convert between integer types
   with `checked_narrow`/`saturating_narrow`.
10. **Supervision and fault containment.** Each RT thread beats a `Heartbeat` every cycle. A
    supervisor thread runs a `Watchdog` and reacts to an expiry, e.g. by commanding a safe state
    or cancelling orders. The filter, slew-rate limiter and PID controller skip a NaN or
    infinite sample and hold their output instead of propagating it.

See [examples/rt_periodic_loop.cpp](../examples/rt_periodic_loop.cpp) for the whole pattern: a
1 kHz RT loop that measures its own wake-up latency, filters it, and hands data to a non-RT
thread that also supervises it with a watchdog.

## Building (WSL / Linux)

Requires CMake ≥ 3.21, Ninja, and GCC ≥ 9 or Clang ≥ 10. `takt-net` (the HTTPS client) also needs libcurl's
development files (`sudo apt install libcurl4-openssl-dev`); without them it is left out, and the rest builds as
before (`-DTAKT_BUILD_NET=ON` makes their absence an error). Libraries installed without root can be found through
`CMAKE_PREFIX_PATH`.

```bash
cmake --preset gcc-debug          # also: gcc-release, clang-debug, clang-release, asan, tsan, tidy, gcc-debug-32
cmake --build --preset gcc-debug
ctest --preset gcc-debug
./build/gcc-debug/examples/rt_periodic_loop 1 2000   # [cpu] [cycles]
./build/gcc-debug/examples/latency_bench               # queue and logger latencies, in nanoseconds
./build/gcc-debug/examples/unit_application 500 truck   # [milliseconds] [car|truck]
./build/gcc-debug/examples/cli_tool help                # also: math.add 2 40, greet Ada --shout, shell
```

`ctest` runs one entry per test group: `takt_base_tests.<group>` (the tests of `takt-base`, linked
with it alone), `takt_tests.<group>` (the tests of `takt`) and `takt_net_tests.net` (the tests of
`takt-net`, when it is built), each with a 300-second timeout, plus `takt_base_layering`, the check
that `takt-base` includes no header of `takt` or `takt-net`. A test program also runs on its own,
optionally with `--group <group>` and/or a substring of test names, e.g.
`./build/gcc-debug/tests/takt_tests --group task task`. The tests need no network.

Always run the `tsan` and `asan` presets after changing anything concurrent. The `tidy` preset
needs `sudo apt install clang-tidy`; it fails on any clang-tidy warning (`WarningsAsErrors` in
`.clang-tidy`, which also says why each check that is off is off). It is clean with clang-tidy 10, 18 and 21.

## Fuzzing

The parsers have libFuzzer targets, built with Clang under AddressSanitizer and
UndefinedBehaviorSanitizer:

```bash
cmake --preset fuzz && cmake --build --preset fuzz
./build/fuzz/fuzz/fuzz_json_reader -max_total_time=60
```

The targets are `fuzz_json_reader`, `fuzz_number_text`, `fuzz_delimited_framer`, `fuzz_command_line`
and, when `takt-net` is built, `fuzz_http_transport`. Each one is a single file in `fuzz/`; give it
its own seed corpus directory or let it start from an empty one.

## Building (Windows)

Requires Visual Studio 2022 (MSVC 19.30 or later) with the "Desktop development with C++"
workload, which includes CMake and Ninja, on Windows 10 1803 or later (x64). In a Developer
PowerShell or Developer Command Prompt for VS 2022 (the other presets are `msvc-release` and
`msvc-asan`):

```bat
cmake --preset msvc-debug
cmake --build --preset msvc-debug
ctest --preset msvc-debug
build\msvc-debug\examples\rt_periodic_loop.exe 1 2000
```

Visual Studio and VS Code (CMake Tools) open the folder and offer the same presets; each host only
lists its own. The MSVC build uses `/W4` with extra warnings close to the GCC/Clang set, `/WX`,
`/permissive-`, `/fp:precise` (no contraction into FMA), and turns off exceptions and RTTI.
Run `msvc-release` too before finishing a change: MSVC's optimizer has produced wrong code that
the debug build did not show (see the comment in `protocol/rate_limiter.hpp`).

## Building (Android)

Requires the Android NDK (tested with r29) on a Linux host, with `ANDROID_NDK_HOME` set to it, e.g.
`~/Android/Sdk/ndk/29.0.14206865`:

```bash
cmake --preset android-arm64 && cmake --build --preset android-arm64     # phones and tablets
cmake --preset android-x86_64 && cmake --build --preset android-x86_64   # also runs the tests
ctest --preset android-x86_64
```

Both presets build for API level 28 (Android 9). `android-x86_64` links the executables
statically, so the tests run on the Linux host itself, with Android's C library (bionic) and
libc++, without an emulator. `adb push` them to a device to run them there.

## Building (macOS and iOS)

Requires the Xcode command line tools (Apple Clang), CMake 3.21 or later and Ninja; the iOS build
needs Xcode itself.

```bash
cmake --preset macos-debug && cmake --build --preset macos-debug && ctest --preset macos-debug
cmake --preset ios && cmake --build --preset ios   # the library for iOS 15 and later (arm64)
```

This support was written without a Mac. Where macOS and iOS lack calls of Linux, they take portable
POSIX code, and the `portable` preset runs all the tests on Linux with exactly that code
(`TAKT_PORTABLE_POSIX`, under AddressSanitizer and UndefinedBehaviorSanitizer). The few calls of
Apple's own (see below) have only been reviewed, not compiled.

## Using it in a project

```cmake
# As a git submodule or a copy in third_party/takt:
add_subdirectory(third_party/takt)

# Or fetched:
include(FetchContent)
FetchContent_Declare(takt GIT_REPOSITORY <url-of-this-repo> GIT_TAG <tag>)
FetchContent_MakeAvailable(takt)

target_link_libraries(my_app PRIVATE takt::takt takt::options)
```

Or from an installed copy:

```cmake
# cmake --install <build-dir> --prefix <prefix>
find_package(takt REQUIRED)
target_link_libraries(my_app PRIVATE takt::takt takt::options)
```

Point `CMAKE_PREFIX_PATH` at the install prefix. `TAKT_INSTALL` is `ON` by default when takt is
the top-level project. The installed targets keep the names `takt::base`, `takt::takt`,
`takt::net` and `takt::options`; the package finds Threads, and libcurl where `takt-net` was
built with it. `taktConfigVersion.cmake` uses `SameMinorVersion`: before 1.0, a new
minor version may change the interface, so `find_package(takt 0.1)` does not take a 0.2. The version is in
`takt/core/version.hpp`, as `TAKT_VERSION_MAJOR`, `TAKT_VERSION_MINOR`, `TAKT_VERSION_PATCH`
and `TAKT_VERSION_STRING`, generated from the project version.

`takt::takt` brings `takt-base` with it. A program that only needs the real-time foundation
links `takt::base` instead (the target itself is `takt-base`). The libraries are
`libtakt-base.a` and `libtakt.a` (`takt-base.lib` and `takt.lib` on Windows); outside CMake,
link both, `takt` first. The HTTPS client is `takt::net` (`libtakt-net.a`, with libcurl or `winhttp`):
it exists where the system has such a library, so a project that needs it can check `TARGET takt::net`, or
set `TAKT_BUILD_NET` to `ON` before `add_subdirectory()` to make its absence an error.

`takt::options` applies the same warnings, `-Werror` (when building this project at top level),
`-ffp-contract=off` and `-fno-exceptions -fno-rtti` to your target. Leave it out if you need
different flags. Tests and examples are only built when this project is the top-level project.

With MSVC, `takt::options` adds `/EHs-c- /GR-` and `_HAS_EXCEPTIONS=0`. CMake's default flags
contain `/EHsc /GR`, so cl warns (D9025) that it overrides them; remove them from
`CMAKE_CXX_FLAGS` in your project to silence that, as this project does for its own targets.

## Windows

Every component builds on Windows, and the tests pass there. What is Linux-only either has a
Windows equivalent or reports `Status::kNotSupported`:

| Component | On Windows |
|---|---|
| `MonotonicClock` | `QueryPerformanceCounter` (through `std::chrono::steady_clock`); `to_timespec()` is Linux-only |
| `sleep_until`, `PeriodicTimer` | A high-resolution waitable timer per thread, created by the thread's first sleep; never wakes early |
| `RtThread` and the current-thread functions | `kOther` only: Windows has no `SCHED_FIFO`/`SCHED_RR`, so those report `kNotSupported`. Affinity is limited to one processor group, and names are thread descriptions |
| `lock_process_memory`, `configure_allocator_for_rt` | `kNotSupported` (no `mlockall` or glibc malloc) |
| `enable_flush_denormals`, `enable_fp_traps` | MXCSR, and `_controlfp_s` (traps raise structured exceptions) |
| `File`, file-system functions | UTF-8 paths through the wide-character API; files shared like POSIX files; `rename_file` replaces open files, and `remove_file` deletes open and mapped files, where NTFS offers POSIX semantics; `File::open` tries again, for at most two timer ticks (about 31 ms), when it meets a file being replaced; permission bits are checked but have no effect |
| `MappedFile` | `CreateFileMapping`/`MapViewOfFile`, `VirtualLock`; see `file/mapped_file.hpp` for the differences |
| `SerialPort` | COM ports (`"COM3"`), overlapped I/O cancelled at the `Deadline`; always exclusive; bytes with parity errors are passed on |
| `write_log_line_to_fd` | Takes a `HANDLE` (`NativeHandle`), e.g. `GetStdHandle(STD_ERROR_HANDLE)` |
| `HttpClient` (`takt-net`) | WinHTTP with the user's proxy settings and its own TLS; HTTP decompression needs Windows 8.1 or later; a timeout applies to each phase (resolve, connect, send, receive), where libcurl's covers connecting and the whole request |

**Windows is not a real-time operating system.** Without real-time policies, locked memory or
isolated cores, wake-up latency is in the range of milliseconds and unbounded. Use it for tools,
simulators and tests; deploy real-time code on Linux.

The serial tests cannot open a COM port without hardware, so on Windows they drive the overlapped
I/O through named pipes. To test a real port, set `TAKT_TEST_SERIAL_PORT` (e.g. `COM4`, or
`/dev/ttyUSB0` on Linux): `serial_port_device_from_environment` then opens it, changes its speed and
waits for input, without sending anything.

## Android

Every component builds for 64-bit Android (arm64-v8a, x86_64) from API level 28 (Android 9) on,
and the tests pass with bionic. The 32-bit ABIs are refused: their `time_t` and `off_t` have 32
bits. Android is Linux, so the Linux code applies, except:

| Component | On Android |
|---|---|
| `RtThread` | `ThreadConfig::affinity` reports `kNotSupported`: bionic cannot create a thread with an affinity, so the thread calls `set_current_thread_affinity()` (`sched_setaffinity`) itself |
| `RtThread` and the current-thread functions | `SCHED_FIFO`/`SCHED_RR` report `kPermissionDenied`: apps have no `CAP_SYS_NICE` |
| `enable_fp_traps` | `kNotSupported` (bionic has no `feenableexcept`) |
| `configure_allocator_for_rt` | `kNotSupported` (no glibc malloc) |
| `SerialPort` | Terminal devices an app may open: pseudo-terminals, and USB serial adapters only on rooted devices |
| `takt-net` | Not built (`TAKT_BUILD_NET=AUTO` finds no libcurl; `ON` is an error): the NDK has no HTTPS client library to link |

API level 28 is required because `pthread_attr_setinheritsched` came with it: without it, bionic
lets a `kOther` thread inherit the policy of its creator.

## macOS and iOS

Every component is meant to build on macOS and iOS (64-bit), from the POSIX code. What Linux has
beyond POSIX either has an equivalent or reports `Status::kNotSupported`:

| Component | On macOS and iOS |
|---|---|
| `sleep_until`, `PeriodicTimer` | No `clock_nanosleep`: `nanosleep` for the time that is left, again until `MonotonicClock` reaches the deadline; never early |
| `RtThread` and the current-thread functions | `kOther` only, at the default priority: as on Windows, `kFifo`/`kRoundRobin` report `kNotSupported` (Darwin's `SCHED_FIFO`/`SCHED_RR` are not real-time classes). No CPU affinity (`kNotSupported`), and `current_cpu()` is -1; names through `pthread_setname_np(name)` |
| `lock_process_memory`, `configure_allocator_for_rt` | `kNotSupported` (no `mlockall` or glibc malloc) |
| `enable_fp_traps` | `kNotSupported` (no `feenableexcept`) |
| `File::preallocate`, `sync`, `sync_data` | `F_PREALLOCATE` and `ftruncate`; `F_FULLFSYNC`, which flushes the drive's cache as `fsync` does on Linux (`fsync` where the file system lacks it) |
| `MappedFile` | No `MAP_POPULATE`: population touches every page after mapping |
| `SerialPort` | `poll` in place of `ppoll`; speeds up to 230400 bit/s, faster ones `kNotSupported`. Pseudo-terminals do not enforce exclusive access (`TIOCEXCL`). iOS apps have no serial ports |
| `kCacheLineSize` (queues, `SeqLock`, `TripleBuffer`, `Logger`) | 128 bytes on Apple silicon, whose cache lines are that long (64 elsewhere), so objects aligned to it are larger there |
| `takt-net` | macOS: libcurl (which the system provides, with Apple's TLS or LibreSSL; not compiled here). iOS: not built |

`TAKT_LINUX_API` in `core/config.hpp` tells the code which calls it has: 1 on Linux and Android,
0 on macOS and iOS, and 0 on Linux with `TAKT_PORTABLE_POSIX`, which is how the tests cover the
portable code.

## Real-time privileges

`SCHED_FIFO`/`SCHED_RR` need `CAP_SYS_NICE` or an `rtprio` limit. A large `mlockall` needs
`CAP_IPC_LOCK` or a `memlock` limit. Choose one of these:

```bash
# a) Grant limits to a group (takes effect at next login session)
sudo groupadd -f realtime && sudo usermod -aG realtime "$USER"
printf '@realtime - rtprio 98\n@realtime - memlock unlimited\n' | sudo tee /etc/security/limits.d/99-realtime.conf

# b) Grant capabilities to one binary (the file must live on a Linux filesystem, not /mnt/<drive>)
sudo setcap cap_sys_nice,cap_ipc_lock+ep ./my_app
```

**WSL is for development only.** Its kernel is not PREEMPT_RT and runs under the Hyper-V
scheduler, so its latency numbers only show trends. For deployment, use a PREEMPT_RT kernel
with isolated cores (`isolcpus=`, `nohz_full=`, `rcu_nocbs=`), IRQ affinity moved off the RT
cores, and CPU frequency scaling and deep C-states disabled.

## MISRA C++

The code targets **MISRA C++:2023**, which is based on C++17. In practice that means:
- fixed-width integer types and explicit casts, with `-Wconversion -Wsign-conversion -Wold-style-cast` as errors
- braces on every branch and no implicit fall-through
- `noexcept` throughout and `[[nodiscard]]` results
- no dynamic memory, `final` classes, and no C-style arrays in the library
- the numerical value of a character is never used (Rule 7.0.3): characters are only compared with
  `==` and `!=`, digits are converted through lookup tables, and bytes and characters meet only as
  two views of the same storage

GCC/Clang warnings and `.clang-tidy` only *approximate* the rule set. Compliance must be
confirmed with a qualified checker, such as Helix QAC, Parasoft C++test, PC-lint Plus or
Polyspace.

Documented deviations (each is also marked in the code):

| Rule | Where | Rationale |
|---|---|---|
| 19.0.2 function-like macros | `TAKT_ASSERT`, `TAKT_TRUSTED_CALL` | Needs call-site file/line and the expression text; switches a warning off for one statement |
| 15.1.3 implicit converting constructors | `Span` | Like `std::span`: a container or `Span<T>` can be passed where a span (of const) is expected; it only creates a view |
| 30.0.1 `<cstdio>` | `rename_file` (Linux) | `rename()` is declared in `<cstdio>`, but it is the POSIX call that replaces a file atomically; no stream I/O is used |
| 21.6.3 advanced memory management | `StaticVector`, `ObjectPool`, `InplaceFunction` | Placement new into owned, aligned inline storage; this is what removes heap use |
| 8.2.5 `reinterpret_cast` | `StaticVector`, `ObjectPool`, `InplaceFunction`, `RtThread` (Windows) | Access to objects created in raw storage (with `std::launder`) and an address range check; `_beginthreadex()` returns the thread's `HANDLE` as an integer |
| 21.2.4 `offsetof` | `rename_file` (Windows) | `FILE_RENAME_INFO` ends in a variable-length name, which starts at `offsetof(FILE_RENAME_INFO, FileName)` |
| 10.4.1 `asm` | `cpu_relax`, FPCR access (AArch64 only) | No intrinsic exists |

For projects that use the object types of `takt`: each class of an `Object` hierarchy declares its
own `kType`, which hides its base's (`object_cast` relies on that and checks it at compile time). If a
checker applies Rule 6.4.1 (hiding) to class scopes, the project records a deviation for this idiom;
the library itself hides nothing.

Tests and examples use `<cstdio>` and `std::thread` and are outside the compliance scope.

## License

MIT; see [LICENSE](../LICENSE).
