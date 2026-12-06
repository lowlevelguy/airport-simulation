# Iteration 1 work log

Entries that happened on `iteration-1` only. `master`'s work log stays in `.agents/LOG.md`.
Newest first.

---

## 2026-12-06 — stage: enforce boarding window and gate close

Boarding arrivals now open at T-50, boarding service opens at T-40, and the gate lane
uses a 10-second mean service time. `gate_server()` rechecks T-15 after waiting for
boarding to open and after sampling service time, so it does not start service at or
after closing; service already started before closing may finish. Added deterministic
tests for these timing boundaries and updated SDD-07/08. Tests were not run in this
session.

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
