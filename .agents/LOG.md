# Work log

One entry per session, newest first. Each entry records what changed, the reasoning
behind decisions that are not obvious from the code, and how the result was verified.
Test counts and preset results are the state at the end of the entry.

---

## 2026-11-30 — docs: iteration-1 plan brought in line with the stage module

The user had added `src/stage.[ch]` (staged, not yet in a CMake target). Added it to the
repository baseline with its three descriptors, static lane buffers, router pointer and
the fact that `stages_init()` only initialises queues. Updated the tests baseline (five
clock/log targets now exist; stage has none), the SRS-F-10 confirmation item and the lane
open item with what is still missing plus the two router defects visible in the code.

Classification matters here: architecture owns responsibilities and interactions, design
owns data and algorithms. Added SAD-07 for the stage module boundary (stage owns lanes and
routing, router may be limited to a lane subset) and amended SAD-06 with the router's
direct read of the tick count. Added SDD-18 for the concrete `stage_t`/`lane_t`/
`router_params_t` fields and static arrays, SDD-19 for the three router policies and
status codes, and amended SDD-17 to separate the intended pool-index FIFOs from the
implemented `passenger_t` buffers. No source code or tests changed in this session.

---

## 2026-11-29 — logging: cut the module and its tests down to the job it does

The logging API and its tests had grown far past what a timestamped event log needs.
`src/log.[ch]` went from 1354 to 393 lines and `tests/log/` from 1280 to 650 lines.
What remains: three macro calls — `LOG_ERROR(fmt, ...)`, `LOG_INFO(...)` and
`LOG_DEBUG(...)` — that take only the message and embed file, function and line from
the call site. A single `LogLevel_e` serves as both message severity and runtime
threshold; one mutex protects sequence, timestamps and format buffers. Sinks are
stream, file and optional callback. Public functions are `log_config_default`,
`log_init`, `log_deinit`, `log_set_level` and `log_write`. SRS-F-07 (timestamped
event log) and SRS-C-03 (clean under sanitizers and valgrind) are still covered.
Per-level macros are stripped at build time without evaluating their arguments.

Removed as unnecessary surface: public `log_vwrite` (variadic formatting stays private
inside `log_write`), `LOG_WARN`, the separate trace macros, hex dumps, thread names
and IDs, colour, source-mode switches, per-field timestamp toggles, statistics,
conversions and `log_flush`. `log_config_t` is level, stream, file path, append flag
and optional sink; `log_record_t` carries sequence, both clocks, level, file, function,
line and message.

Tests are 6 + 1 + 2 instead of 16 + 2 + 3, and assert the same properties with far
less setup: defaults and sequence reset, level filtering and all three macros, both
clocks and source location, stream/file sinks and truncation, invalid arguments,
release-build stripping, concurrent total/per-thread order, and causal ordering under
concurrent level changes. `test_log_threads` uses a fixed-count ticker: a stop flag
written outside a mutex reads as a Helgrind race even when atomic, while a plain
`atomic_fetch_add` counter does not.

Verification: all five presets pass 10/10 with no build warnings. Debug 0.33 s,
asan 0.37 s, tsan 2.46 s, memcheck 8.06 s, helgrind 27.30 s.

---

## 2026-11-28 — clock: unit tests, and `tick_count` made atomic

Two new targets, `test_clock` (5 tests) and `test_clock_threads` (3 tests). The clock
thread is started once in each `main()` because `clock_init()` is not repeatable, so the
init test measures the effect of that one call. In `test_clock`, the accessor test runs
before that start so it can compare against an exact value without a racing writer.

`src/clock.c` changes needed by the tests:

- `tick_count` is now `STATIC _Atomic tick_t`, incremented and read with
  `atomic_fetch_add_explicit` / `atomic_load_explicit` (`memory_order_relaxed`). The
  read in `clock_get_tick_count` was a data race: ThreadSanitizer reports it, and
  marking the variable `volatile` does **not** silence the report, because volatility
  is not synchronisation. Only the variable is exported under `BUILD_TESTING`, so
  `clock_get_tick_count` can be compared against `tick_count` directly; `clock_thread`
  stays plain `static`, since exporting it would trip `-Wmissing-prototypes`.
- `ALARM_COUNT` is now overridable (`#ifndef`), and both clock test targets compile
  `clock.c` with `ALARM_COUNT=4`, the same trick as `QUEUE_TEST_CAP`. Filling 64 slots
  needs 64 live threads and an O(n²) claim scan, which under helgrind costs ~15 ticks of
  wall time per test; with 4 slots the full-slot tests run in one or two ticks. The
  production default stays 64.
- `REALTIME_NS_PER_TICK` is integer arithmetic (`500 * 1000000L / 80`) instead of
  `1e6 * 500 / 80`, which was a double converted to `long` on every use.

What the tests establish, per function: `clock_init()` leaves a clock that advances on
its own at one tick per period; `clock_get_tick_count()` returns the exact value written
to `tick_count` before the clock thread starts; `clock_set_alarm(0)` returns `OK` without
consuming a tick; a non-zero duration blocks for that many ticks; `ALARMS_FULL` is returned
immediately when all slots are held, and the holders still complete. The threaded suite
covers identical and differing durations registered simultaneously, and a thread that is
refused while all slots are held, waits for one to be freed, and then blocks for its own
duration.

`clock_init()` is checked by effect (ticks advance), not by a CMock `pthread_create`
expectation. The one real clock thread is started in `main()` and shared by every test
after that point, so mocking `pthread_create` for that target would stop the clock for all
of them. An interaction check would need a separate init-only binary with a mock and a
second `main()`, plus an exported `clock_thread` for the expected function pointer — more
code for a weaker assertion, since a mock returning 0 does not prove the clock runs.

Two limits found by running the sanitizer and valgrind presets rather than by reasoning:

- Accepted API semantics, not a defect: the tick-count difference around a blocking call is
  `duration - 1` to `duration + 2`. The clock increments the counter before sweeping the alarm
  slots, so a registration reaching its slot before the sweep visits it is decremented in that
  same tick; a waiter descheduled after the broadcast reads the counter one or two ticks late.
  Registering before a period's `nanosleep` expires, or after it but before the next sweep, is
  the same case: the boundary is the slot's place in the sweep, not the counter increment. This
  is documented on `clock_set_alarm()` in `src/clock.h`. Locking the tick update or adding a
  condition around registration was considered and rejected — tick granularity is the
  contract. The single-waiter test repeats a measurement and compares its shortest sample
  exactly, which still fails if the alarm is systematically a tick long or short.
- A test-harness quirk, not a clock issue: under valgrind, thread switches happen at
  scheduling points such as blocking syscalls, so the retry loop in the threaded test — where
  `clock_set_alarm(1)` returns `ALARMS_FULL` immediately — could spin without ever letting the
  clock thread run to free a slot. `sched_yield()` supplies that handoff point; native Linux
  preempts the spinner anyway, as the queue tests also found.

Verification: 10/10 ctest targets pass on debug, asan, tsan, valgrind and helgrind with
no warnings. Debug runs the whole suite in 0.30 s (clock tests 0.14 s and 0.16 s).
Stability over 170 repeat runs of the two clock binaries: 60 debug, 40 asan, 40 tsan,
20 memcheck, 10 helgrind, no failures. Five injected defects in a throwaway copy were
all caught: dropping the zero-duration shortcut, returning `OK` when full, an alarm one
tick long, two decrements per tick, and an accessor offset by one.

---

## 2026-11-26 — logging: thread-safe ordered tracing module (`src/log.[ch]`)

Added a standard C11 tracing and logging module in `src/log.h` and `src/log.c`,
following `.agents/STYLES.md` (tabs, K&R braces, 100-column wrap, `CamelCase_e`
enums with trailing commas, `snake_case_t` structs, `#pragma once` + `extern "C"`
guards, Doxygen on every function, `STATIC` testability macro, MISRA C:2012 subset).

### Design decisions

- **Log types vs levels**: `LogType_e` provides `ERROR`, `WARN`, `INFO`, and
  `DEBUG`; `LogLevel_e` provides `NONE`, `ERROR`, `RELEASE` (suppresses `DEBUG`),
  and `DEBUG`. Compile-time gating via `LOG_BUILD_LEVEL` defaults from `NDEBUG`
  (`LOG_BUILD_LEVEL_RELEASE` when defined, `LOG_BUILD_LEVEL_DEBUG` otherwise) and
  keeps `if (false)` format-checking in stripped macros so release builds get zero
  runtime cost and zero unused-variable warnings on debug-only variables.
- **Total-order preservation across threads**: sequence numbers (`uint64_t seq`),
  real-time wall clock (`clock_gettime(CLOCK_REALTIME, ...)` to microsecond
  precision via `localtime_r`/`gmtime_r`), and simulation ticks (`clock_get_tick_count()`
  converted via `SIMULATION_MS_PER_TICK` in `uint64_t` arithmetic) are captured
  inside `logger.mutex`, followed by formatting into file-scope `msg_buf`/`line_buf`
  and sink dispatch. Capturing timestamps inside the mutex prevents scheduler
  preemption between timestamp acquisition and output from inverting log order,
  while static buffers avoid dynamic allocation (SDD-15) and satisfy
  `-Wstack-usage=1024`.
- **Pure mutex synchronisation**: `logger.mutex` uses `PTHREAD_MUTEX_INITIALIZER`
  so early/uninitialised logging works safely without setup, and all shared state
  (`config.level`, `stats`, `seq`, `next_thread_id`) stays under `logger.mutex`.
  An earlier lock-free `<stdatomic.h>` fast-path (`atomic_load_explicit` /
  `atomic_store_explicit`) was removed after Helgrind flagged plain x86 `MOV` atomic
  loads/stores as data races against mutex-protected writes.
- **Tracing & sinks**: every `LOG_*` macro captures `__FILE__` (basename by default,
  full path configurable), `__func__`, and `(uint32_t)__LINE__`, plus compact
  per-thread TLS IDs (`T1`, `T2`, ...) and optional labels (`log_set_thread_name`).
  Includes `LOG_TRACE_ENTER()`, `LOG_TRACE_EXIT()`, `LOG_TRACE_MSG()`,
  atomic multi-row `LOG_HEX_DUMP()`, ANSI-coloured stream output, plain-text file
  output, and a structured `log_sink_fn` callback.

### Unit & concurrency tests (`tests/log/`, `tests/CMakeLists.txt`)

- `test_log` (16 tests, mocking `src/clock.h` with CMock): defaults, lazy init,
  all types/levels, microsecond real-time formatting (local + UTC), tick-resolution
  simulation time (0 to `UINT16_MAX`), source tracing modes, hex dump, thread
  labels, coloured stream vs plain file sinks, truncation, error handling, and
  `log_vwrite`.
- `test_log_release` (2 tests, `LOG_BUILD_LEVEL=LOG_BUILD_LEVEL_RELEASE`, mocking
  `src/clock.h`): verifies release-build default level, macro stripping, zero
  side-effect evaluation, and zero unused-variable warnings.
- `test_log_threads` (3 tests, relaxed-atomic tick stub instead of `src/clock.c`):
  4 concurrent workers + concurrent ticker verifying contiguous global `seq`,
  monotonic timestamps, per-thread FIFO order, clean file lines, causal
  condvar ordering, and concurrent level toggling. The stub used to guard its
  counter with a mutex because `clock.c`'s `tick_count` was unsynchronised; once
  that counter became atomic, the mutex was dropped. Linking the real `clock.c`
  would need `BUILD_TESTING` on that source alone (target-wide it also exposes
  `log.c`'s internals and trips `-Wmissing-prototypes`), so the 3-line stub is
  the smaller option.

### Verification

All five CMake presets (`debug`, `asan`, `tsan`, `valgrind`, `helgrind`), 8 test
targets each (21 new logging tests + 5 existing queue targets), 0 warnings under
GCC and Clang (`-std=gnu11`, `-std=c11`, and `-DNDEBUG`):

```
debug asan tsan valgrind helgrind    100% tests passed, 0 failed (8)
```

---

---

## 2026-11-24 — clock: real-time drift diagnosed as relative sleeping

`src/clock.c` blocks in `nanosleep(&timer, NULL)` once per tick, i.e. relative
sleeping. Measured with `src/a.out`: **+100 µs of excess per tick** (320 ticks take
2030 ms instead of 2000 ms), while the tick and alarm counts are exact.

Evidence, in order:

- `strace -f -T -e trace=clock_nanosleep ./a.out` — glibc's `nanosleep` issues the
  `clock_nanosleep` syscall, so tracing `nanosleep` itself shows nothing. Each 6 250 000
  ns request takes 6 355 to 6 541 µs, so the sleep always overshoots and never wakes
  early.
- Control experiment (`/tmp/sleep_probe.c`, not part of the repo): the same 6.25 ms
  period over 320 iterations, relative `nanosleep` drifts +30 to +37 ms
  (+95 to +116 µs/tick), while `clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, next)`
  with `next += period` drifts +0.06 to +0.17 ms (+0.2 to +0.5 µs/tick). No alarm code
  and no second thread were involved, so the drift is the sleep strategy, not the clock
  thread or the alarm bookkeeping.

A second experiment measured why subtracting the elapsed work from the next sleep does
not help. Over the same 320 ticks, with one tick of work emulated as in `clock_thread()`:
plain relative sleep drifts +100.6 to +105.6 us/tick, "subtract the work then sleep the
remainder" drifts +91.6 to +96.1 us/tick (it removes 5 to 10 us of the ~100), and an
absolute deadline grid drifts +0.2 to +0.3 us/tick. Wake lateness on the absolute grid is
33 to 52 us minimum, 75 to 89 us at the median and 176 to 193 us at p99, occasionally
about 1 ms. The work term is therefore small; the dominant term is the lateness incurred
*after* the sleep returns, which no arithmetic done before the sleep can observe. The
absolute grid cancels it by keeping the next deadline fixed rather than by predicting the
latency, so per-tick lateness stays ~100 us while accumulated drift goes to zero.

Cause: a relative sleep guarantees *at least* the requested time, so every period costs
`work + wakeup latency + P` and the error accumulates without bound. A SysTick, by
contrast, reloads from a fixed period in hardware, which is absolute by construction.
At 80x speed the drift is 1.6% of the period, about 5.8 simulated minutes per 6-hour run.

Fix direction: an absolute deadline per tick, accumulated in `struct timespec`
(`clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, ...)`), which needs no POSIX timer
API. It also stops the tick being tied to `CLOCK_REALTIME`, which strace shows glibc's
`nanosleep` uses, so an NTP step cannot distort the simulation. Not applied yet.

Adjacent findings in the same module, not yet fixed: `nanosleep(&timer, NULL)` discards
its remainder on `EINTR`; `tick_count` is read by `clock_get_tick_count` without
synchronisation; and an alarm slot is treated as free when `remaining_ticks == 0`, so a
second caller can claim it before the first waiter reacquires the mutex.

perf is unusable on this host (`kernel.perf_event_paranoid=4`); `cyclictest` is not
installed.

---

## 2026-11-22 — documentation: "checkpoint" as the generic term

`docs/iteration-1/plan.md` now names the four places a departing passenger is
processed or waits as **checkpoints**: check-in, passport control, security and the
gate waiting area.

- Added a **Terminology** paragraph in §1 that fixes three terms and, importantly,
sets out how they overlap: a checkpoint is one of those four places; a stage is a
position in the passenger's pipeline (check-in, passport control, security, boarding).
The first three checkpoints are also stages, the gate waiting area is a holding area
with no server and no queue, and boarding is a stage but not a checkpoint. A lane is
one server and its FIFO within a stage.
- §1's resource enumeration now reads "the four checkpoints", instead of listing
counters and lanes again.
- Renamed **gate lounge** to **gate waiting area** throughout (SRS-F-02, SAD-04,
SAD-05, SDD-03 to SDD-07, SDD-10, SDD-15), so the fourth checkpoint has one name in
the document. "Lounge" no longer appears.
- Left "stage" and every requirement ID untouched; SRS-F-01 and SRS-F-02 keep their
meaning and their traceability. A checkpoint is deliberately **not** a replacement
for a stage, because the two groupings differ in their fourth member (boarding versus
the gate waiting area).

---

## 2026-11-22 — queue hardening, build system, queue unit tests

### `src/queue.[ch]` — audited and repaired

The module was reworked before anything else was built on it. Defects found and fixed:

| Defect | Symptom |
| --- | --- |
| Mutexes never initialised (`PTHREAD_MUTEX_INITIALIZER` was rejected) | undefined behaviour on first lock |
| `memcpy` missing in `queue_push` | popped values were whatever the slot already held |
| Slot address computed from the wrong index | items read back from the wrong slot |
| Cursors advanced with `U8(idx + 1)` instead of `U8((idx + 1) % capacity)` | for capacities that do not divide 256 the cursor left the ring, writing past the buffer; first visible at item 259 for capacity 7 |
| `push_mtx` left locked on the empty and success paths | deadlock |
| Element published before the payload was written | readers could observe a slot before its contents |

Final design: **one mutex per queue** plus an explicit `size` field. `push_idx` and
`pop_idx` are slot cursors only, advanced with `U8((idx + 1) % ring_capacity)`;
occupancy is authoritative in `size`, never derived from the cursors. A single mutex
retires the lock-ordering question entirely and puts every access to the ring in one
critical section.

Rejected deliberately:

- `PTHREAD_MUTEX_INITIALIZER` — the queue is initialised by `queue_init`.
- An `initialised` flag — lifetime stays the caller's responsibility, documented with
  `@warning` in the header instead ("the internal mutex is assumed unlocked").
- `assert(pthread_mutex_destroy(...) == 0)` — under `NDEBUG` the assert expands to
  nothing, which deletes the *call*, not just the check. Verified with a test binary:
  after a `NDEBUG` build the mutex still locks (`trylock` returns 0) where a debug
  build returns `EINVAL`.

Known outstanding in the module: `queue_deinit` discards the return value of
`pthread_mutex_destroy` (`src/queue.c:80`), so an `EBUSY` from a still-locked mutex is
silent. The intended form is `int rc = pthread_mutex_destroy(&q->mutex);
assert(rc == 0); (void)rc;`. Not applied yet.

### Build system (`CMakeLists.txt`, `CMakePresets.json`, `.gitignore`)

CMake chosen over a hand-written Makefile for the test matrix (ten-odd test targets
with per-target defines), `ctest` timeouts, and one build directory per sanitizer.

- `option(BUILD_TESTING ... ON)` plus `add_subdirectory(tests)`; the application
  target is still a documented placeholder in the `else()` branch.
- `sim_warnings` INTERFACE library carries the maximal warning set that stays clean
  on both GCC and Clang: `-Wall -Wextra -Wpedantic -Wshadow -Wconversion
  -Wsign-conversion -Wcast-align -Wcast-qual -Wwrite-strings -Wundef
  -Wpointer-arith -Wstrict-prototypes -Wmissing-prototypes -Wmissing-declarations
  -Wold-style-definition -Wredundant-decls -Wnested-externs -Wswitch-enum
  -Wswitch-default -Wformat=2 -Wformat-security -Wnull-dereference -Wvla
  -Wdouble-promotion -Wfloat-equal -Wstrict-overflow=2 -Waggregate-return
  -Werror=implicit-function-declaration`, plus GCC-only `-Wduplicated-cond
  -Wduplicated-branches -Wlogical-op -Wjump-misses-init -Wstack-usage=1024`.
- `SIM_SANITIZER` (`none|address|thread|undefined|address,undefined`) injects
  `-fsanitize` at compile and link time; `SIM_VALGRIND` with `SIM_VALGRIND_TOOL`
  (`memcheck|helgrind|drd`) wraps every test in valgrind from `sim_register_test()`.
  The two are mutually exclusive and the configure step fails loudly if both are set.
- Presets `debug`, `asan`, `tsan`, `valgrind`, `helgrind`, one build directory each,
  all `Debug` — `-DNDEBUG` would strip every `assert` in the queue, including the
  `item_size == ring_alignment` guard.
- Knobs added for this machine: `SIM_TEST_ENV` (environment for the test command) and
  `SIM_TEST_WRAPPER` (command prefix). Two desktop-session facts forced them:
  `LD_PRELOAD=libgtk3-nocsd.so.0` is exported globally and loads ahead of `libasan`,
  which aborts both ASan and TSan with "runtime does not come first in initial library
  list"; and TSan on this kernel (`vm.mmap_rnd_bits=32`) needs ASLR off. Hence
  `asan`/`tsan` set `SIM_TEST_ENV=LD_PRELOAD=` and `tsan` adds
  `SIM_TEST_WRAPPER=setarch;-R`. A hand-run TSan binary therefore needs
  `env -u LD_PRELOAD setarch -R ./build/tsan/tests/...`.

### Test infrastructure (`tests/CMakeLists.txt`, `tests/cmock_config.yml`)

Follows the shape of `lora_app_v1` and `atwinc1500_first_contact`: `FetchContent` for
CMock v2.7.0 with Unity, `add_cmock_test(NAME SOURCES MOCKS INCLUDES COMPILE_DEFS
LIBS LINK_OPTIONS)`, and `sim_register_test()` doing the valgrind/wrapper/timeout
plumbing. Two additions to the old `add_cmock_test`: `LIBS` (so queue tests link
`Threads::Threads`) and `LINK_OPTIONS` (for `-Wl,--wrap`, see below). No blanket
`BUILD_TESTING` compile definition; it stays a per-target `COMPILE_DEFS` choice, as in
the older projects.

### Unit tests (`tests/queue/`)

Five registered targets, 20 assertions' worth of behaviour in total:

| Target | Tests | Covers |
| --- | --- | --- |
| `test_queue` | 14 | init, the four boundary cases, round trip, rejected operations leaving state intact, capacity 1 and 255, item sizes of 1 and 9 bytes, deinit destroying the mutex, init/deinit repetition |
| `test_queue_wrap_1`, `_7`, `_255` | 2 each | `WRAP_FILLS = 2` fill/drain rounds and a sliding window, with a cursor invariant |
| `test_queue_threads` | 1 | 2 producers / 2 consumers, pseudo-random pacing, 2 rounds |

Notable decisions:

- **`deinit` is verified by interposing on `pthread_mutex_destroy`** (`-Wl,--wrap`),
  asserting exactly one call with `&queue.mutex`. The obvious alternative, probing the
  destroyed mutex with `trylock` and expecting `EINVAL`, passes on glibc but is
  undefined behaviour — helgrind failed the run for it, correctly. The double
  underscore names are logged as a MISRA 21.1 deviation in `.agents/STYLES.md`.
- **Threads never call Unity**, which is not thread safe. They bump atomic counters;
  the main thread asserts afterwards. Failures are classified as duplicate, torn copy,
  FIFO violation per consumer, or leftover in the queue.
- **Capacities 1, 7 and 255** are the wrap matrix: 1 is strict alternation, 7 does not
  divide 256, 255 is the maximum the `uint8_t` capacity allows.
- **Two fills per capacity**, the same number everywhere. The suite tests ring
  wrapping only; the cursor invariant in `push_checked()` fires on the first step past
  the ring, so the count does not need to reach 256.
- **Retry loops call `sched_yield()`** or valgrind livelocks: it serialises threads, so
  a bare spin never lets the other side run.

### Verification

All five presets, 5 targets each, 0 warnings:

```
debug asan tsan valgrind helgrind    100% tests passed, 0 failed (5)
```

Beyond the plain run:

- **Mutation testing** (in throwaway copies under `/tmp`, never in the repo) injects
  each defect the module was audited for and checks the suite notices: dropped
  `size++`/`size--`, `FULL`/`EMPTY` returned as `OK`, LIFO ordering, missing `memcpy`,
  `sizeof(uint32_t)` hard-coded for the slot stride, both cursor moduli removed,
  missing `pthread_mutex_destroy`, and a missing unlock on the `FULL` path. All are
  caught; the last-run table is in the session transcript. The cursor-modulus mutation
  is caught at all three capacities, with or without a sanitizer.
- **Stability**: `test_queue_threads` 50/50 in debug, 20/20 under TSan, 20/20 under
  ASan, 10/10 under helgrind.
- **Style**: banners at 80 columns (matching `test_bus_wrapper.c`), Doxygen on every
  function, tab-aligned macros, no line over 100 columns, no trailing whitespace.

### Conventions established in this session

- `while (1)` for intentional infinite loops, never `for (;;)`. Logged as a MISRA
  14.4 deviation in `.agents/STYLES.md`.
- `<stdatomic.h>` (`atomic_load_explicit` and friends with `memory_order_relaxed`) for
  atomics, never the GCC `__atomic_*` builtins.
- `STATIC` macro from STYLES §7 is **not defined anywhere in the repo**; file-scope
  statics in `src/` and `tests/` are plain `static` until it gets a home header.
- Test-file layout follows `test_bus_wrapper.c`: banners `Types`, `Private variables`,
  `External functions`, `Helper functions`, `Unit tests`, `Unity harness`, with no
  `Includes` or `Macros` banner.

### Open

- `queue_deinit` should check the `pthread_mutex_destroy` result (`queue.c:80`).
- Deinit under contention: a thread blocked in `queue_push` while another calls
  `queue_deinit` is still undefined; either document the quiescence contract harder or
  make the destroy failure loud.
- The threaded fuzz costs 16.6 s under helgrind; halving `ITEMS_PER_PRODUCER` to 1000
  would bring that to about 4 s.
- Death tests for the `assert` contracts (`NULL` arguments, `item_size != alignment`,
  zero capacity) are not written; they only exist in Debug builds.
