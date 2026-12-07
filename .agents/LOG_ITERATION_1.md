# Iteration 1 work log

Entries that happened on `iteration-1` only. `master`'s work log stays in `.agents/LOG.md`.
Newest first.

---

## 2026-12-07 — application entry point

Added the runnable application that closes iteration 1: `src/backend/main.c` replaces the old
clock demo, and the CMake file now defines the `Airport_Simu` executable from every back-end
source plus `gui_protocol.c` in every preset (the `BUILD_TESTING=OFF` placeholder is gone). The
entry point initialises logging, starts the clock, initialises telemetry and the stages, starts
the telemetry sender, runs the default simulation driver, then tears the stages and telemetry
down and reports the driver's outcome as the exit status. The clock thread has no teardown: it is
detached and runs until the process exits, which SAD-06 records.

The stage teardown was test-only (`#ifdef BUILD_TESTING` in `stage.[ch]`, the four stage
modules, `gate.[ch]` and `stages.[ch]`). It is now part of the production build; the gate
internals used only by tests (`gate_take`, `gate_shuffle`, `gate_size`, `gate_abandon`) stay
guarded.

Verified: the app builds warning-free in the debug preset and with `BUILD_TESTING=OFF`; at real
speed it starts and keeps running (killed after 5 s as expected); at a 100x clock multiplier it
runs the full default schedule to completion in 7.6 s (exit 0), writing the CSV event log; under
valgrind memcheck it reports `ERROR SUMMARY: 0 errors` and no leaks. All five presets pass 22/22.

---

## 2026-12-07 — passenger arena, service-time log and metrics script

**Passenger arena.** `flight_runtime` no longer stores 60 passenger records per runtime.
A file-scope arena of `FLIGHT_RUNTIME_PASSENGER_CHUNKS` (8) chunks holds them: a flight takes a
chunk at init and keeps it for the rest of the run, and init fails with `INVALID` when the arena
is empty. Returning a chunk at join and reusing it was tried first, but helgrind caught the
reuse racing with a stage server that still held a pointer into the chunk (a straggler of a
closed flight is abandoned while a new flight initialises its passengers), so chunks are never
reused within a run. The arena therefore caps a run at 8 flights, matching `SIMULATION_MAX_FLIGHTS`,
and a test-only `flight_runtime_reset_arena()` clears it between test cases. A failed init or
timeline creation releases the chunk, since no stage ever saw those passengers.
`test_flight_runtime` covers exhaustion, the no-reuse-after-join rule and the reset.

**Departure grid.** The flight generator now places departures on a 30-minute grid anchored at
`earliest_departure`, and with a configurable chance a flight shares the previous flight's tick
when a fifth concurrent flight still fits (`departure_granularity`, `coincidence_percent`).
`test_flight_generator` checks the grid on a shifted horizon, full coincidence, and rejects a
zero granularity or a percentage above 100.

**Service-time log.** `lane_serve()` returns the service duration it drew, and each server logs
it through the log module with the passenger's context (`LOG_DEBUG` in check-in, passport and
security; the gate's existing `LOG_INFO` gained the duration). Telemetry is untouched. The lines
only appear when the logger is initialised at DEBUG level in a non-`NDEBUG` build.

**Metrics script.** `tools/metrics.py` (SRS-F-06) reads the CSV event log and optionally the
service log. Queue occupancy and maximum length come from `stage_entry`/`stage_exit` rows; a
passenger's wait is `stage_exit - stage_entry` minus the lane's service time (the gate waiting
area has no lane service, so its queue time is the wait). Queues whose occupancy does not return
to zero are reported as unbalanced, which is where the late events dropped after a flight closes
show up.

**Plan.** SDD-16 records the arena; SDD-22 documents the lane mechanics that shipped (blocking
wait on a condition variable, lock-free length snapshot, optimistic lane choice with per-lane
push and retry); SAD-03 now matches the code; SAD-06 states the clock contract (single tick
writer, 64 shared alarm slots, advisory wake-ups, free-running 16-bit clock); SDD-11 is confirmed
and SDD-12 is marked for refinement toward 30-minute departure spacing. The GUI protocol gaps
moved to Deferred.

---

## 2026-12-07 — simulation driver (`simulation.[ch]`)

Added the driver that the plan was missing between the schedule and the per-flight runtime:
`src/backend/simulation.[ch]`, with one entry point, `simulation_run(config)`. It generates the
schedule with `flight_generator_generate`, then takes the flights in departure order: it waits
for the flight's check-in opening (T-180), joins the previous flight that used the same lane
group, and starts that flight's `flight_runtime`. The run ends when every flight's runtime is
joined. The schedule and the runtimes live in file-scope static storage for the whole run, as
the stage servers keep pointers into them (SDD-15, SDD-21). A process runs one simulation: a
second `simulation_run` returns `INVALID` instead of clearing storage the stage servers may
still reference and reusing flight identifiers that telemetry has already seen. An invalid
generator configuration is mapped to `INVALID`; only a schedule that cannot fit is
`SCHEDULE_ERROR`.

The lane group is the scarce resource: one check-in lane group, one gate slot and one telemetry
flight slot per group index, so the driver joins the previous flight of a group before the next
one starts. The generator already guarantees that the previous flight's gate has closed by then.

**Flight lifecycle moved to the runtime.** `flight_init` used to announce the flight to
telemetry, but the flight generator creates every flight of the schedule up front, and telemetry
holds one live flight per group: with the default schedule of 8 flights over 4 groups, the fifth
`flight_init` aborted the process. `flight_init` is now a plain constructor, and the flight
runtime tells telemetry that its flight becomes live when the timeline starts and that it
closes when the timeline ends. A flight is therefore reported exactly while it is active, and
the group's telemetry slot is free before the next flight in that group starts.

**Telemetry tolerates released passengers.** `telemetry_flight_finished` releases the flight's
passengers, but some of them are still queued upstream when the gate closes, and they are
observed again when the queues drain. Those observations returned `STATE_ERROR`, which the
callers turn into `abort()`. `telemetry_passenger_moved` and `telemetry_passenger_removed` now
ignore an observation of a passenger whose flight has closed and released it, and log it at
debug level; an observation of a passenger that was never tracked is still an error. The event
log loses the late stage events of those passengers (a handful per flight at most).

Added `tests/flight/test_simulation.c` and its target: an invalid configuration and a schedule
that cannot fit are rejected, the whole schedule of 8 flights runs with every lane group reused
and every flight reported in the CSV event log (a second run is rejected), a worker that cannot
be created is reported as a thread error, and a clock that refuses the driver's alarm is reported
as a clock error. The fake clock is guarded by a mutex
instead of C11 atomics: helgrind cannot model the atomics and reported the concurrent access of
the stage workers as a data race. The integration test also checks that every flight starts no
earlier than its T-180 opening, that a reused lane group's predecessor is closed in the CSV
before its successor is created, and that one passenger has a complete CSV trace from creation
to a terminal event. Separate cases inject a worker clock failure, a runtime-init failure and a
worker-creation failure after a flight has started, checking that the started flight is joined.
`tests/telemetry/test_telemetry.c` now announces its flight explicitly, since `flight_init` no
longer does, and covers the new rule that the observations of a closed flight's passengers are
ignored while an untracked passenger of a live flight is still an error.

Debug/asan/tsan/valgrind/helgrind all 21/21, the new test stable over 550 native runs, the
strict `-Werror` module compile clean and `git diff --check` clean.

**Real-clock and GUI integration test.** Added `tests/flight/test_realtime_gui.c` and its target:
it runs the driver with the real clock thread and a real telemetry sender over a bound UNIX
datagram socket, then decodes every received datagram, checks that update/snapshot packets
arrive with no malformed ones, and checks the CSV event log for one flight created and finished.
The flight is scheduled with a horizon that forces a departure just after its check-in opening,
and the clock multiplier is overridden to 8000 (20x faster than the default) so the test runs in
under three seconds; `REALTIME_TO_SIMULATION_MULTIPLIER` in `clock.h` is now guarded so a target
can override it. The telemetry snapshot and heartbeat periods are long, so the sender only
wakes for events: helgrind flags the glibc condition-variable wake on a timed wait as a
"dubious" broadcast, which is a false positive in glibc's internal condvar code, and the test
does not need periodic packets.

All five presets (debug, asan, tsan, valgrind, helgrind) pass 22/22, and the new test passed 30
repeated native runs.

Left for later: the application entry point that calls the driver (the CMake file still defines
no executable), and a production teardown path for the stages.

---

## 2026-12-07 — runtime coordinator (`flight_runtime.[ch]`)

Added the per-flight runtime the plan deferred: `src/backend/flight_runtime.[ch]`,
the lifecycle glue for one flight. `flight_runtime_init` creates the flight's
passenger records and check-in arrival schedule through `passenger_generator_init`;
`flight_runtime_start` spawns one flight-timeline thread that starts the passenger
generator and the flight's gate feeder, joins the generator, then joins the feeder at
gate close; `flight_runtime_join` returns the timeline's result. The runtime owns the
passenger storage (SDD-15) and references the caller's flight; per-flight accounting
stays with telemetry (SDD-03), so this resolves the SAD-05 thread-count question as one
flight-timeline thread per active flight (new SDD-20).

The gate feeder had no production join, so its gate slot could never be reused after a
flight closed: added `gate_feeder_join` / `stages_join_gate_feeder` (and factored
`gate_feeder_join_group`, now shared with `gate_stage_deinit`). Both `gate_feeder_start`
and the new join now return whether the thread was created/joined; the timeline maps a
failure to `THREAD_ERROR` instead of reporting success with a missing or still-running
feeder.

Added `tests/flight/test_flight_runtime.c` (init guards, ordered one-shot lifecycle,
full run, gate-feeder create failure, lane-group reuse after join) and its target. One
defect surfaced during testing: `flight_runtime_start` did not reject a call after
`join`, so the timeline could be replayed; rejected on `finished` as well.

Two reviewers then audited the change. Fixes applied:

- **`gate_shuffle` on a reused gate slot** (`gate.c`, pre-existing, newly reachable
  because the new join lets a group be reused): it assumed the ring's live window
  starts at index 0 and permuted `ring_buffer[0..count)`, which asserts in debug and
  corrupts the queue in release once the area has been popped from. It now permutes the
  live window across the ring wrap. New `test_deadlines` case
  `test_gate_shuffle_after_a_pop_keeps_live_passengers` (16 shuffle rounds).
- **Gate-close boundary** (`security.c`): security added to the waiting area while
  `remaining >= T-15` while the feeder stops at T-15, so a passenger clearing security
  exactly at the close could be stranded (and, on reuse, drained by the next flight).
  The check is now `remaining <= T-15`.
- **Runtime lifetime contract** (`flight_runtime.h`): documented that `join` is not a
  storage-quiescence barrier — the shared servers may still hold pointers into the
  runtime's passengers and the flight, so the runtime is one-shot and its storage must
  not be freed or reused during the run.
- A `pthread_join` failure now finishes the runtime's lifecycle so it cannot be
  re-joined, and the `@return` docs list every status.

Removed a `CLOCK_ERROR` runtime test as written: with the fake clock the feeder thread
can advance time past the generator's first arrival before the generator runs, so the
generator skips its alarm and returns `OK`; the mapping is not deterministically
reachable at runtime level (the generator's `CLOCK_ERROR` stays covered by
`test_passenger_generator`). Runtime tests that drive the stages now use
`TEST_PROTECT()` so a failed assertion still runs `stages_deinit()`.

Debug/asan/tsan/valgrind/helgrind all 17/17 (valgrind repeated); strict module compile
clean.

Committed and rebased onto the telemetry and event-log commits that landed upstream in
the meantime. The rebase touched `docs/iteration-1/plan.md` only: SAD-05 and SAD-06
now keep the upstream telemetry wording and add the flight-timeline thread. The
runtime's test target also had to link `TELEMETRY_SOURCES`, because the stages and the
passenger generator now call into telemetry. All five presets pass 20/20 after the
rebase.

---

## 2026-12-06 — flight generator / departure scheduler (`flight_generator.[ch]`)

Added `src/backend/flight_generator.[ch]` to generate a flight schedule for
iteration 1 (`flight_generator_config_default` and `flight_generator_generate`):

- **Configuration & defaults**: `flight_generator_config_t` exposes `flight_count`
  (default 8), `min_registrations` / `max_registrations` (default 30..60, SDD-11),
  `earliest_departure` (default `STAGE_CHECK_IN_OPENS_T_MINUS_TICKS`, so check-in
  opens at tick `>= 0` and satisfies `passenger_generator_init`), and
  `horizon_ticks` (default 6 simulated hours, SDD-12). Rejects `NULL` pointers,
  zero counts/horizons, inverted or oversized registration bounds, departures
  earlier than T-180, and `tick_t` (`uint16_t`) overflows.
- **Exact free-tick sweep & slot assignment**: each flight is active over
  `[T - 180 min, T - 15 min)` (`19800` ticks, SDD-04). Rather than rejection
  sampling (which can stall when the horizon grows dense), `flight_generator_scan_free_ticks`
  performs a single O(k) linear pass over the sorted partial schedule to compute
  all ticks where `< 4` flights overlap, then picks uniformly from those valid ticks
  with `random_uniform_uint()`. Once all departures are drawn and sorted ascending
  in place inside the caller's `flights` buffer (zero stack arrays, `-Wstack-usage=1024`),
  `flight_generator_assign_group` rotates across groups `0..3` to balance slot
  utilisation without overlapping active windows, and calls `flight_init()`.
- **Style & conventions**: `#pragma once`, `extern "C"` guard, `FlightGeneratorStatus_e`
  (`CamelCase_e` per `.agents/STYLES.md` §4), `//` single-line notes, `STATIC`
  helpers defined before use, British English Doxygen, and MISRA C:2012 subset.

Added `tests/flight/test_flight_generator.c` (8 tests covering defaults, sorted
schedule invariants, 16-round concurrency/disjoint-group stress, single-tick 4-slot
saturation and `CAPACITY_EXCEEDED` on 5-in-1-tick and 13-in-6h with zeroed output,
shifted horizon + single-flight boundary, fixed `N` bounds including 0 and 60,
argument/`UINT16_MAX` overflow validation, and `passenger_generator_init` handoff)
and registered `test_flight_generator` (mocking `clock.h`) in `tests/CMakeLists.txt`.
Updated `docs/iteration-1/plan.md` §4 and SDD-11/SDD-12.

Verification: all five presets (`debug`, `asan`, `tsan`, `valgrind`, `helgrind`)
pass 16/16 with zero warnings, plus standalone GCC `-O2 -DNDEBUG` and Clang
strict checks clean.

---

## 2026-12-06 — passenger module and check-in generator

Added `passenger.[ch]` (a real `passenger_init`) and `passenger_generator.[ch]`:
the generator creates a flight's N passenger records, draws their check-in arrival
times from the §5.4 profile (12.5% T-180→T-150, 75% T-150→T-90, 12.5% T-90→T-60)
via a new global `random_bounded()`, sorts the schedule, then runs a worker that
routes each passenger into the flight's own check-in lane group at its arrival time
and counts those it cannot route before T-60 as unrouted. It relies on the existing
`router_check_in` default (`params == NULL` → the flight's lane group) and the global
RNG, so no stage module changed and no runtime coordinator was added. `flight.[ch]`
needed no change.

New `test_passenger_generator`, and a `test_passenger_generator` target in the CMake
file. Debug/asan/tsan/valgrind/helgrind all 15/15; the modules compile clean under the
strict warning set. Plan §4 (new `passenger`/`passenger_generator` rows, stage path),
SAD-02 and SDD-06 updated.

Two reviewers then audited the change. Fixes applied: renamed `missed_count` to
`unrouted_count` (the generator counts never-routed passengers, not the SDD-08
missed-at-check-in metric, which the stage/telemetry own); replaced the 1-tick
busy-poll with a 10 s backoff clamped to close; a failed `init` now leaves a defined
state (`flight == NULL`) and `start` rejects uninitialised/misused calls; added a
one-shot `finished` flag so `join`→`start` cannot replay; documented the single-owner,
join-before-teardown and initialised-stage contracts and the partial counts on a
non-OK result; added `#include <stdbool.h>` and completed the `@return` docs. New
tests: clock-error, invalid departure and registration count, failed-init state, and
one-shot lifecycle (7 tests total). Not fixed here: the pre-existing `clock_set_alarm`
condition-variable predicate defect in `clock.c`, and no integration test running the
generator against the real check-in stage and clock.

---

## 2026-12-06 — merge origin/iteration-1 (our stage work wins)

Merged the remote `iteration-1` (seven commits by EladabYoussef) and resolved in favour
of our six-module stage split: kept `src/backend/main.c` from the remote, deferred the
remote per-flight runtime stack (`flight_runtime`, `passenger_generator`,
`boarding_timeline` and their tests) and its SDD-03, and took our side everywhere else.
The merged tree is our branch plus `main.c`. Committed as the merge `bc88908` and pushed
to `origin/iteration-1`.

---

## 2026-12-06 — flight/passenger trimmed to what the stage modules need

Removed the bookkeeping no stage-module logic reads:

- `flight_t` dropped `missed_check_in`/`missed_gate` (and its `<stdatomic.h>`); it now
  holds only `id`, `group_index`, `registrations_count` and `departure_time`.
- `passenger_t` dropped `passenger_status_e status`; it now holds only `id` and `flight`.
- `passenger_abandon()` and the gate server no longer write status or counters; they
  only log. Per-flight counts and per-passenger status are telemetry's job (SDD-03),
  derived from the events the modules report.

Tests now observe lane/area occupancy instead of the removed fields: `test_deadlines`
asserts drained lanes, an empty gate area and, to tell "served" from "abandoned",
whether the fake clock advanced; the security late-arrival case asserts the area stays
empty. `test_flight` checks only the four remaining fields. `stage.h` includes
`<stdatomic.h>` directly for its `_Atomic last_served_tick`, which `passenger.h` used
to supply transitively.

Debug/asan/tsan/valgrind/helgrind all 14/14, production compile clean. SDD-03/05/08
updated.

---

## 2026-12-06 — lane capacity sized per stage, not per lane

Corrected the sizing rule: it is the *stage* that must hold all concurrent
passengers, not a single lane. The tightest stage has the fewest lanes (one per
concurrent flight: security and the gate, 4 each), so
`STAGE_LANE_CAPACITY = STAGE_MAX_CONCURRENT_PASSENGERS / 4 = 240 / 4 = 60`
(one flight's registrations). `stages.h` now `_Static_assert`s that every stage's
lane count × capacity covers `STAGE_MAX_CONCURRENT_PASSENGERS`. Dropped the old
"one lane holds everyone" value of 240.

Also fixed `SIMULATION_MS_TO_TICKS`, which had been left as
`ceil((double)(x)) / (float)SIMULATION_MS_PER_TICK` — the mixed double/float
division tripped `-Wdouble-promotion`. It is back to the `ceilf` float form.
Debug/asan/tsan/valgrind/helgrind all 14/14, production compile clean.

---

## 2026-12-06 — gate lane routing and late arrivals

- The gate now routes with `router_policy_first_non_full_lane` restricted to the
  passenger flight's own gate lane (`router_params_t{lane_group_offset =
  group_index, lane_group_size = 1}`), so a flight boards only at its own gate
  slot instead of across all four lanes. `lane_forward_passenger()` takes a
  `params` argument for this; check-in→passport and passport→security pass NULL.
- Fixed a late-arrival hole: the security server now checks the flight's gate
  close (T-15) before `gate_add`. A passenger who clears security after the gate
  has closed is marked missed at the gate instead of being queued in a waiting
  area that no feeder will drain. New test
  `test_security_after_gate_close_marks_missed`.
- `STAGE_LANE_CAPACITY` stays 240: passport and security lanes are still shared
  across up to 4 flights (SDD-17 worst case); only the gate lane is now per-flight.

SDD-08 and SDD-19 updated. Debug/asan/tsan/valgrind/helgrind all 14/14, production
compile clean.

---

## 2026-12-06 — restore dropped comments; `//` for single-line notes

Restored the author's inline comments that the split and simplification pass had
dropped: `// Not STATIC; it is not exported to any test.` (clock.c), the two
`// Return error if queue is full|empty` notes (queue.c), the
`// The gate server starts once its waiting-area release path is driven by
flights.` note (gate.c), and the Doxygen block on `lane_push()`.

Converted every single-line `/* ... */` note to `//` per STYLES §7 (section
banners keep `/* ... */`). That covered the new stage modules and tests, plus
four pre-existing notes in queue.c/log.c/log.h that were the author's originals.
Comments that describe removed code (e.g. the const-`lane_count` note) were left
out on purpose. Debug/asan/tsan/valgrind/helgrind all 14/14.

---

## 2026-12-06 — atomic status, global RNG, lane capacity, CEIL

- `passenger_t.status` is now `_Atomic passenger_status_e`, so telemetry can read it
  while server threads write it. Server writes are unchanged (plain assignment).
- SDD-10 dropped the per-flight generator: the plan now states the RNG is a single
  global, thread-safe generator and accepts scheduler-dependent results.
- Lane capacity raised from 20 to `FLIGHT_MAX_REGISTRATIONS *
  FLIGHTS_CONCURRENT_DEPARTURES_MAX_COUNT` (240, the SDD-17 worst case), so the
  gate lane holds the early line-up instead of stalling the feeder at T-40.
  Guarded with `_Static_assert(STAGE_LANE_CAPACITY <= 255)` and
  `_Static_assert(FLIGHT_MAX_REGISTRATIONS <= GATE_CAPACITY)`.
- `SIMULATION_MS_TO_TICKS` now calls `ceilf`, evaluating its argument once. SDD-03
  trimmed to the fields actually used; telemetry consumes reported events rather
  than reading per-passenger timings.

Confirmed the router fallback question: `least_populated` and
`least_expected_serving_time` already retry the rest of the group when the chosen
lane's snapshot is stale (stage.c); `first_non_full` finds any free lane by
construction. No change needed. Debug/asan/tsan/valgrind suites 14/14, helgrind
14/14, production compile clean.

---

## 2026-12-06 — logging in the stage modules

Wired `LOG_ERROR`/`LOG_INFO`/`LOG_DEBUG` through all six stage modules. Levels
chosen so a default build is readable and a release build is quiet:

- **ERROR** — invariant violations that already `abort()`: security with no
  flight, or `gate_add` rejecting a full waiting area.
- **INFO** — lifecycle (`stages_init`/`stages_deinit`), a passenger missing
  check-in or the gate, and a passenger boarding.
- **DEBUG** — per-passenger stage movement (check-in/passport/security/feeder,
  and the T-180 hold), plus the feeder's shuffle count.

The three stage test targets now link `src/backend/log.c`; since the tests never
call `log_init`, the default level is `NONE` and nothing is printed. Verified with
a throwaway program that called `log_init` and `passenger_abandon`: INFO lines
appear with file, line, function and simulated tick. Debug/asan/tsan/valgrind
suites 14/14, helgrind 14/14, production compile clean (default and
`LOG_BUILD_LEVEL_RELEASE`).

---

## 2026-12-06 — whole-tree simplification pass

Four reviewer subagents audited every module for "smallest change that fully works";
applied the safe findings:

- Deleted `src/backend/main.c` (a scratch clock benchmark, built by no target) and
  the no-op `flight_deinit()` plus its call sites.
- `stages`: extracted `lane_serve()` so the four identical per-lane service blocks
  (check-in, passport, security, gate) collapse into one call; deleted
  `gate_route_passenger()` in favour of `lane_forward_passenger(&gate_stage, ...)`;
  `gate_abandon()` now calls `passenger_abandon(..., false)`; `lane_push()` made
  file-local; gate test internals moved into `gate.h`'s `BUILD_TESTING` block, so
  the hand-written `extern`s in the stage tests are gone.
- `clock`: dropped the one-use `UNUSED` macro; `alarms` is now plain `static` and
  the detached thread handle is a local (only `tick_count` stays test-visible).
- `log`: dropped two redundant includes, collapsed the zero-init initializer,
  inlined a one-use local, dropped two restating comments. `queue`: dropped two
  restating comments. Tests: dropped a dead `round` parameter.

Two latent bugs fixed (flagged: these change simulation trajectories):

- `SIMULATION_MS_TO_TICKS` evaluates its argument several times, and every service
  time passed `random_exp(...)` directly, so each draw was taken three times and
  the ceiling compared unrelated samples. The draws are now hoisted into a local
  (in `lane_serve` and the gate feeder); the macro carries a warning comment.
- `random_permute_fisher_yates` picked `j % i`, which is Sattolo's algorithm
  (cyclic permutations only); corrected to `% (i + 1)`.

Removed the now-dead `random_uniform_ticks`. Debug/asan/tsan/valgrind suites 14/14,
helgrind 10/10, production compile clean.

---

## 2026-12-06 — gate: generator-style feeder, in-place shuffle

Replaced the precomputed boarding schedule with the model the user asked for:

- `gate_shuffle()` no longer drains the waiting area through a staging array; it
  Fisher–Yates-permutes the queue's underlying ring buffer directly (valid because
  the feeder is the only popper and shuffles before its first pop).
- The feeder no longer pre-draws join times. It acts as an arrival generator:
  each step takes the §5.4 boarding rate for the current time (4N/hour before
  T-40, 0.8N/hour after), samples an exponential inter-arrival, waits, then moves
  the next waiting passenger into the gate lane until T-15.
- This removes the shared `gate_staging`/`boarding_join_deadlines` statics and the
  empty-area `sched_yield` busy-wait; `close_at` is clamped with `deadline_before`
  so it cannot wrap.

`random_uniform_ticks` is no longer used by the stage code. `test_deadlines` now
links the real `random.c` (mutex-protected) instead of mocking `random.h`, since
the feeder and gate server call it concurrently; added shuffle, feeder-drain and
empty-area-termination tests. Debug/asan/tsan/valgrind suites 14/14, helgrind
stage/flight targets 4/4. SDD-05/06/07/10 updated to match.

---

## 2026-12-06 — stage: split into six modules

Moved the stage module into `src/backend/stages/`, headers and implementations:

- `stage.[ch]` — shared lane API, `stage_t`, routing policies, T-minus phase helper.
- `check_in.[ch]`, `passport.[ch]`, `security.[ch]`, `gate.[ch]` — each stage's
  configuration, lanes, buffers, server and stage instance. `gate.h` owns `gate_t`
  and the gate waiting-area API.
- `stages.[ch]` — the umbrella header consumers include, plus lifecycle
  orchestration (`stages_init`, `stages_start_gate_feeder`, test-only `stages_deinit`).

`stages_init()` starts downstream first (gate, security, passport, check-in) so a
server never forwards into an uninitialised stage. The old `src/backend/stage.c`
is gone; stage tests include `stages/stages.h` and link all six modules.

Verified: debug/asan/tsan/valgrind suites 14/14, helgrind stage/flight targets 4/4,
and a standalone production-mode compile of all six modules with warnings as errors.

---

## 2026-12-06 — stage: fold remaining helpers into their callers

Reduced the exported surface without losing behaviour:

- `lanes_scope()` now holds the lane-range parsing that the three router policies
  each repeated.
- Check-in routing defaults to the passenger's flight group inside `router_check_in()`,
  so `stages_check_in_params()` is gone.
- `gate_add/take/size/shuffle` take a `flight_t*` and resolve the area themselves, so
  `stages_gate_area()` is gone.
- `stages_abandon_gate()` became the private `gate_abandon()`.
- `stages_join_gate_feeder()` is gone; `stages_deinit()` joins any started feeder before
  stopping the gate servers.

`stage.h` now exports only `stages_init`, `stages_start_gate_feeder` and the
test-only `stages_deinit`. Tests reach the private helpers through extern
declarations, as with the router policies. Debug/asan/tsan/valgrind suites 14/14;
helgrind stage/flight targets pass.

---

## 2026-12-06 — stage: minimal `gate_*` API

Simplified the folded waiting area: the type is `gate_t`, capacity is `GATE_CAPACITY`,
and there is no bespoke status enum or size accessor. `gate_add`/`gate_take` return
`queue_status_e` directly, callers read occupancy with `QUEUE_SIZE`, and
`gate_init/add/take/shuffle/deinit` are all `STATIC` (visible to tests only under
`BUILD_TESTING`). Tests declare them extern, as the router tests already do.

Debug/asan/tsan/valgrind suites 14/14; helgrind stage/flight targets pass.

---

## 2026-12-06 — stage: gate waiting area folded in

`gate_waiting_area.[ch]` is gone. Its type, status enum and operations now live in
`stage.[ch]`, next to the gate arrays that own the instances. `stage.h` no longer
includes any gate-specific header and exposes the waiting-area API directly;
`flight.h` was already free of it. Tests that used the standalone module moved to the
`test_lane_servers` target (which links `stage.c`), and `test_flight` now covers only
flight data. All `gate_waiting_area.c` entries are removed from the test CMake files.

Debug/asan/tsan/valgrind suites 14/14; helgrind stage/flight targets pass.

---

## 2026-12-06 — data model: flights reference stages by index

`flight_t` no longer embeds gate infrastructure: it keeps only id, an assigned
`group_index`, departure data and missed counters, so `flight.h` depends on nothing but
clock/stdint/stdatomic. Gate waiting areas, feeder threads and their start flags now live
in `stage.c`, indexed by `group_index` (`STAGE_GATES_COUNT` entries). `stage.h` exposes
`stages_check_in_params()` (the three check-in lanes of a flight's group),
`stages_gate_area()`, `stages_abandon_gate_waiting_area()` and the feeder start/join.
This mirrors how a flight is assigned check-in lanes without depending on the stage
module. Tests were updated to reach the owned objects through these accessors, and
`test_flight` now exercises flight data and the gate area directly.

Debug/asan/tsan/valgrind suites 14/14; helgrind stage/flight targets pass.

---

## 2026-12-06 — gate waiting area refactor

The gate waiting area is now a `queue_t` over passenger pointers, reusing the queue's
mutex and blocking-safe operations, with explicit `add`/`take`/`size`/`shuffle`
helpers. Replaced the single-deadline watcher with `stages_start_gate_feeder()`:
at T-50 it shuffles the waiting queue with Fisher–Yates, draws N boarding join times
from §5.4, and routes passengers into the gate lane at those absolute deadlines;
leftovers are abandoned at T-15. Added `random_uniform_ticks()` for the draws.
`test_deadlines` now proves a feeder moves one passenger and abandons the rest;
`test_flight` was rewritten against the queue API. Full suites pass 14/14 on debug,
asan, tsan and valgrind; helgrind stage/flight targets pass.

---

## 2026-12-06 — automatic gate deadline timeline

`flight_start_gate_timeline()` starts the per-flight timeline thread that waits to the
supplied T-minus deadline with the new absolute `clock_set_alarm_until()` API, then calls
`flight_abandon_gate_waiting_area()` itself. The thread handle and threshold live on
`flight_t`; `flight_deinit()` refuses to run while a timeline is active, and a
`BUILD_TESTING` join helper makes tests deterministic. `test_deadlines` gained a case
proving automatic abandonment after exactly the wait to T-15. The FSM waits for check-in
and boarding windows also use `clock_set_alarm_until()`. `test_flight` now links
`clock.c` for the timeline's clock calls. Full suites pass
14/14 on debug, asan, tsan and valgrind; helgrind deadlines/flight targets pass.

---

## 2026-12-06 — deadlines and missed passengers implemented

`flight_t` gained atomic `missed_check_in` / `missed_gate` counters, reset by
`flight_init()`, and `passenger_t` gained a status enum. Check-in and gate servers now
abandon passengers still queued after T-60 / T-15 by popping them without forwarding;
passengers already in service complete and continue. `flight_abandon_gate_waiting_area()`
marks passengers still held at the gate at T-15. Gate servers now start and stop with
the other stages. Added `test_deadlines` (5 tests) with a fake clock and mocked
`random_exp`. Full debug/asan/tsan/valgrind suites 14/14; helgrind stage/flight targets
pass.

---

## 2026-12-06 — plan: missed-passenger semantics and speed factor

Corrected the plan after clarification: "sending back" means popping a passenger from
its lane without routing it onward — the same disappearance as after boarding; with
static allocation the record returns to the pool. SDD-08 now says this, and the open
item asking for a definition was removed. SDD-13 now points at
`REALTIME_TO_SIMULATION_MULTIPLIER` in `clock.h`, and the speed factor is no longer
listed as unconfirmed. Also acknowledged that shortest-line routing is the existing
least-populated policy and is already the default on all four stages.

---

## 2026-12-06 — cleanups: warning-free debug build

With the user's explicit cast in `random.c` and a non-const `stage_t::lane_count`
(replacing the test fixture's cast), the debug build is warning-free and 13/13 tests
pass. `SDD-18` already described `lane_count` as non-const. No `_Static_assert` was
added, per decision.

---

## 2026-12-05 — merge: gate waiting areas into the independent-server stage

Resolved the merge of the remote gate-area commits with our stage refactor. Kept the
four independent servers, no `kind`, direct `clock_set_alarm` assertions, `QUEUE_SIZE`
and test-only teardown. Ported the remote handoff into `security_server()` via
`gate_waiting_area_add()`, started the security server, and converted
`test_lane_servers` to `flight_init()` plus gate-area assertions. `stages_deinit()`
now drains security too. Full debug suite 13/13.

---

## 2026-12-05 — clock/stage: explicit ceil cast, no wait helper

The `int64_t`→`float` conversion came from `CEIL()` in `clock.h`: it compared `x`
against `(int64_t)(x)`, so the compiler converted the truncated integer back to float.
The cast is now explicit. Removed `lane_wait_ticks()` from `stage.c`; every server now
calls `clock_set_alarm()` directly and asserts `CLOCK_STATUS_OK`, so a full alarm set
is a hard failure rather than a retry. Debug suite 12/12; no new warnings.

---

## 2026-12-05 — style: gate count public, lane count private

`STAGE_GATE_COUNT` is now the public configuration macro in `stage.h`, equal to the
maximum concurrent departures. `STAGE_GATE_LANE_COUNT` is a private alias in
`stage.c`, used only to size the gate lane and buffer arrays. Same value, no behaviour
change; debug suite 12/12.

---

## 2026-12-05 — style: queue occupancy accessor is a macro

Replaced the `static inline queue_size()` function in `queue.h` with `QUEUE_SIZE(q)`,
a single relaxed atomic load. The reason was stylistic: this project keeps macros in
headers and functions in `.c` files; a function definition in a header felt out of
place. Call sites in `stage.c` now use `QUEUE_SIZE`. Debug suite 12/12.

---

## 2026-12-05 — style: no server function-pointer typedef

Dropped `stage_server_fn` from `src/stage.c`; `stage_start_servers()` now spells out
`void* (*server)(void*)`, matching the inline router pointer in `stage_t`. Purely a
stylistic change; debug suite 12/12.

---

## 2026-12-05 — stage: teardown is test-only

The shutdown path exists only so the test binaries can join lane servers and exit.
Moved `stage_request_stop`, `stage_join_servers`, `stage_deinit_lanes` and
`stages_deinit()` into a dedicated `#ifdef BUILD_TESTING` section at the very bottom
of `stage.c`, and guarded the header declaration the same way. Production builds
compile `stage.c` cleanly without any teardown entry point; `stages_init()` is the
only public lifecycle function there. Debug suite 12/12; stage targets also pass
under asan, tsan, valgrind and helgrind.

---

## 2026-12-05 — style: stage helpers back under Private functions

The four-server refactor left `stage_init_lanes`, `stage_start_servers`,
`stage_request_stop`, `stage_join_servers` and `stage_deinit_lanes` below the
"Public functions" banner even though they are `STATIC` helpers. `STATIC` only widens
visibility for tests; it does not make something public API. Moved the five helpers
into the Private functions section; only `stages_init` and `stages_deinit` remain
public. Debug suite 12/12.

---

## 2026-12-05 — queue/stage: relaxed snapshot, no router mutex

`queue_size()` is a `static inline` header accessor with `memory_order_relaxed` — the
advice was that relaxed is sufficient for a heuristic snapshot and TSan-clean; `seq_cst`
would add ordering nobody uses. Condvar wakeups and shutdown were left untouched.

Dropped `router_mutex` from `stage_t`, its initialisers and all three routers, and
removed it from the router fixture. Routers now read occupancy through `queue_size()`
and push via a small `lane_push()` helper that still signals under the lane mutex. The
least-populated and least-expected policies retry the rest of the lane group when the
chosen lane turns out full, since the snapshot can be stale. `stage.c` also moved to
the renamed `random_exp()` API. Full debug suite 12/12; both stage targets pass under
asan, tsan, valgrind and helgrind.

---

## 2026-12-05 — stage: four independent servers, no `kind`

Moved the mean-service macros and T-minus thresholds into `src/stage.h`, added the
security mean and a gate mean/lane count, and deleted the `service_mean_seconds[]`
table. `lane_t` no longer carries `kind`; `stage_init_lanes()` takes the mean directly
in simulated milliseconds.

Replaced the unified `lane_server()` and its forwarding switch with four servers:
`check_in_server` (T-180/T-60 FSM → passport), `passport_server` (→ security),
`security_server` (→ gate) and `gate_server` (T-40/T-15 FSM, passenger leaves). The
sampling helper is gone: each server calls `exponential_rand` directly and passes the
result to `SIMULATION_MS_TO_TICKS`, which now does the ceiling. Security and gate
servers are defined but not started until their upstream path is driven by flights.

`test_lane_servers` now sets a departure time inside the check-in window. Full debug
suite 12/12; both stage targets pass on asan, tsan, valgrind and helgrind. Plan
baseline and SDD-18 updated for the four stages.

---

## 2026-12-05 — style: `(void)` removed from pthread calls

With 17.7 dropped, removed the cast from all 58 `pthread_*` calls in `src/` and
`tests/`. Other `(void)` casts (`fclose`, `sched_yield`, ...) were left alone. Full
debug suite passes 12/12; the only build warning is the pre-existing const cast in
`tests/stage/test_router_policies.c:49`.

---

## 2026-12-05 — style: MISRA 17.7 dropped

Removed rule 17.7 from the adopted MISRA subset in `.agents/STYLES.md` and listed it
under "Not adopted": unused return values may be ignored without a `(void)` cast. The
new stage commit's many `(void)pthread_*` calls prompted the change. Existing casts were
left untouched — they are harmless and no code behaviour changed.

---

## 2026-12-04 — stage: pointer buffer declaration fix

Caught a C declarator trap: `STATIC passenger_t* a[][], b[][], c[][];` makes only `a`
an array of pointers. The passport and security buffers were `passenger_t[][]` (16-byte
elements) while `queue_init` assumed 8-byte pointer slots. Added `passenger_slot_t` so
the pointer is part of the base type shared by all three declarators. Full debug suite
11/11.

---

## 2026-12-04 — stage: pointer queues and router fixture

Lane queues now hold pointers to passenger objects; production buffers and all router
pushes use `sizeof(passenger_t*)`. The router test fixture was converted to pointer
buffers and pointer-sized pushes, and `fill_lane()` now fills to a target occupancy
instead of pushing a fixed count on top of already-routed items. `test_router_policies`
passes 3/3 on debug, asan, tsan, valgrind and helgrind; the full debug suite is 11/11.

SDD-17 now describes pointers to passenger objects. Constness is left open: routers take
`const passenger_t*` while the buffers hold non-const pointers; that is a design
decision, not a defect. No change to `queue_push_overwrite` — it is not a passenger-queue
operation, and servicing a passenger before popping would be a different operation.

---

## 2026-12-04 — plan: decisions in the plan, gaps in this log

The plan is for architecture and design decisions plus open design questions; the
inventory of what is not implemented yet belongs here. Removed that inventory from the
baseline and §8, and corrected stale facts: SDD-18/19 now name `mean_serving_time`,
the stage test target is listed, and the claims about inverted router status and a
missing comparison were dropped because both were fixed. SDD-17/18/19 keep only the
design decisions.

Stage implementation gaps as of today:

- `lane_server()` is one-shot: no loop, no pop or hand-off to the next stage, and it
  ignores `ALARMS_FULL`. No lane server threads are created; `server_thread` is unused,
  and there is no condition variable or empty-lane wait.
- `mean_serving_time` is never initialised (static zero) although `lane_server` asserts
  it is positive; the SRS §5.2 service times still need installing, with unit conversion.
  `last_served_tick` is never updated, so the least-time router's elapsed term is wrong.
- Routing is select-then-push, not an atomic choose-and-join; the queue has no length
  accessor or blocking wait.
- No stage chaining, no gate waiting area, no boarding stage.
- `router_params_t` supports lane subsets, but no code allocates three check-in lanes
  per flight; the exported stages use least-populated, not SRS-F-10's shortest line.
- `passenger_t` and `flight_t` are stubs against SDD-03; `exponential_rand` has no seed
  API; no passenger pool exists yet, and lane buffers have no capacity `_Static_assert`.
  Constness of the stored passenger pointers is still undecided.
- No application CMake target; `main.c` is still the clock demo, so `stages_init()` is
  never called by the application.
- `test_router_policies` was 1/3 because `fill_lane()` overfilled lanes; the fixture
  conversion above fixes it.

---

## 2026-12-04 — build: link libm for the router tests

`test_router_policies` now compiles `src/random.c`, whose `exponential_rand` calls
`logf`; added `m` to that target's `LIBS` in `tests/CMakeLists.txt`. The target links
again. Its two router assertions still fail — unchanged by this fix.

---

## 2026-12-04 — build: prototype/declaration warnings removed

Removed `-Wmissing-prototypes` from `sim_warnings` in `CMakeLists.txt` on request.
`-Wmissing-declarations` then produced the same "no previous declaration" noise, so that
flag was dropped too; a rebuild confirms neither warning class remains. The rest of the
warning set is unchanged, and `test_queue` still passes. The full debug build still fails
to link `test_router_policies` on `exponential_rand`, from the in-progress stage/random
changes — unrelated to this flag change.

---

## 2026-12-03 — queue: fix and test `queue_push_overwrite`

Review found that the new function copied `queue_push` without the full check: on a full
queue it wrote over the oldest slot but left `pop_idx` unchanged and incremented `size`
past capacity (a `uint8_t` wrap at 255). Fixed in `src/queue.c` by advancing `pop_idx`
when full and capping `size` at capacity; `src/queue.h` now states the drop-oldest
semantics.

Four tests were added to `test_queue`: non-full overwrite behaves like `queue_push`,
repeated overwrites on a full queue drop the oldest and keep FIFO order, capacity one
keeps the newest item, and maximum capacity does not wrap the occupancy. `test_queue`
now has 18 tests and passes on debug, asan, tsan, valgrind and helgrind. The two
`test_router_policies` failures in the full debug suite are from the stage tests commit
and were not touched here.

---

## 2026-12-03 — work logs split

`.agents/LOG.md` is now byte-for-byte the master version (verified with
`git diff master -- .agents/LOG.md`), and the two iteration-only entries were moved here.
No code or tests changed.

---

## 2026-11-30 — git: stage work moved to `iteration-1`

The two latest commits on `master` (`b6e2abd`, stub flight/passenger headers, and
`5a86722`, rough stage module) were kept intact: created `iteration-1` at 5a86722, then
moved the local `master` ref back to `8049844`. No reset or cherry-pick — the working tree
was untouched because the new branch pointed at the old tip.

On request, pushed `iteration-1` (new branch, upstream set) and force-pushed `master` to
8049844 with `--force-with-lease`. `ls-remote` confirms origin/iteration-1 = 5a86722 and
origin/master = 8049844. `src/main.c` remains untracked; no code or tests changed.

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
