# taktwerk

```text
████████╗ █████╗ ██╗  ██╗████████╗██╗    ██╗███████╗██████╗ ██╗  ██╗
╚══██╔══╝██╔══██╗██║ ██╔╝╚══██╔══╝██║    ██║██╔════╝██╔══██╗██║ ██╔╝
   ██║   ███████║█████╔╝    ██║   ██║ █╗ ██║█████╗  ██████╔╝█████╔╝
   ██║   ██╔══██║██╔═██╗    ██║   ██║███╗██║██╔══╝  ██╔══██╗██╔═██╗
   ██║   ██║  ██║██║  ██╗   ██║   ╚███╔███╔╝███████╗██║  ██║██║  ██╗
   ╚═╝   ╚═╝  ╚═╝╚═╝  ╚═╝   ╚═╝    ╚══╝╚══╝ ╚══════╝╚═╝  ╚═╝╚═╝  ╚═╝

        tick ─────── tock ─────── tick ─────── tock ─────── tick
```

**Clockwork for C++17.** Taktwerk is a toolkit for programs that must do the right thing *at the
right time*: control loops, trading systems, robots, anything with a deadline and a grudge.

*(Takt + Werk: German for "beat" + "works". Say it like a clock would.)*

```text
        .-------.
      .'   12    '.         On the real-time path:
     /      |      \
    |       |       |         no heap .......... new? never heard of her
    | 9     o---- 3 |         no locks ......... nobody waits in line
    |               |         no exceptions .... errors are values, not surprises
     \             /          no endless loops . every loop has a limit
      '.    6    .'
        '-------'
```

## What's in the box

```text
    .----------------------.                       .----------------------.
    |   REAL-TIME THREAD   |   ===[ o o o o ]==>   |   EVERYBODY ELSE     |
    |   tick. tick. tick.  |    lock-free queue    |   logs, files, HTTP  |
    '----------------------'                       '----------------------'
        never waits                                     may drink coffee
```

| Library | You get |
|---|---|
| `takt::base` | Lock-free queues, fixed-size containers, drift-free timers, real-time threads, PID and filters, watchdog, logger, JSON, files, serial ports |
| `takt::takt` | Bigger gears: task scheduler, worker pool, active objects, state machines, signals, app lifecycle, command lines |
| `takt::net` | A small HTTPS client, kept well away from the real-time path |

## Hear it tick

Run a 1 kHz loop and ask how late it woke up:

```cpp
#include <chrono>
#include <cstdio>

#include "takt/base.hpp"

int main() {
    using namespace std::chrono_literals;

    takt::PeriodicTimer timer{1ms};
    takt::LatencyHistogram<1000U, 1000> lateness{};  // 1 us buckets, up to 1 ms

    timer.start();
    for (int tick = 0; tick < 1000; ++tick) {
        static_cast<void>(timer.wait());  // sleeps to an absolute time, so it never drifts
        lateness.record(takt::MonotonicClock::now() - timer.activation_time());
    }
    std::printf("99%% of ticks were at most %lld ns late\n",
                static_cast<long long>(lateness.percentile_ns(0.99)));
}
```

## Wind it up

Add it to your CMake project:

```cmake
include(FetchContent)
FetchContent_Declare(takt GIT_REPOSITORY https://github.com/Emre-Balci/taktwerk.git GIT_TAG main)
FetchContent_MakeAvailable(takt)
target_link_libraries(my_app PRIVATE takt::takt)
```

Or build it here and play with the examples (CMake 3.21+, Ninja, GCC 9+ or Clang 10+):

```bash
cmake --preset gcc-debug && cmake --build --preset gcc-debug && ctest --preset gcc-debug
./build/gcc-debug/examples/rt_periodic_loop
```

Home is Linux. It also builds for Windows, Android, macOS and iOS.

## Look inside the clock

- **[The full guide](docs/GUIDE.md)**: every component, the real-time rules, platforms, MISRA notes
- **[Examples](examples)**: a real-time loop, a latency benchmark, a whole application, a CLI tool

```text
     _____
    /     \     A library can't make your kernel real-time.
   | () () |    For hard deadlines, bring PREEMPT_RT, the right
    \  ^  /     privileges, and a healthy fear of page faults.
     |||||
```

[MIT](LICENSE). Take it apart, see what makes it tick.
