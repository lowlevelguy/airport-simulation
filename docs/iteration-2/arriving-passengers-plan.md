# Iteration 2: Arriving Passengers

**Status:** Complete. All planned requirements and acceptance checks have supporting implementation
and validation evidence in §12.
**Branch:** `iteration-2/arriving-passengers`
**Baseline:** latest `origin/iteration-1` at the time this plan was started.

This document is the task tracker for iteration 2. Keep the checkboxes current as work is
completed, and add a short dated note under [Progress log](#12-progress-log) when a phase or
decision changes. A checked item means its stated completion evidence exists; it does not mean
that a nearby task is also complete.

## 1. Goal and terminology

Iteration 1 simulates passengers travelling on departing flights. In iteration 2, **arriving
passengers** means passengers disembarking from inbound flights and travelling through the
arrivals terminal. It does not mean passengers arriving at the airport to check in.

The goal is a reproducible, configurable simulation of inbound passenger processing, including
contention at arrivals passport control and the time passengers spend waiting for their bags.
The iteration uses mock flight arrivals. It does not yet simulate aircraft movement or runway
operations.

## 2. Working scope and model

### 2.1 Passenger paths

| Passenger type | Path |
| --- | --- |
| Domestic | Flight arrival → disembarkation release → baggage claim wait → landside exit |
| International | Flight arrival → disembarkation release → arrivals passport control → baggage claim wait → landside exit |

All passengers are assumed to have checked baggage in the initial scenario. Baggage claim is a
flight-level availability event, not a staffed FIFO lane: a passenger can leave the claim area
when both their terminal processing is complete and that flight's bags are available. Customs,
connecting passengers, unaccompanied minors, accessibility assistance, and passengers without
checked bags are outside this iteration.

### 2.2 Arrival event and passenger release

The configured flight arrival time means **touchdown time**. It is a schedule input only; no
runway, taxi, stand, aircraft, or gate occupancy is modelled. The first passenger is released
after a configurable disembarkation start delay. The flight's passengers are then released
individually over a configurable disembarkation window, using uniformly distributed offsets.
Domestic/international status belongs to the whole flight in this first model.

The arrival schedule is synthetic and configurable. Defaults are benchmark assumptions, not
claims about a particular airport: 8 flights, up to 8 active inbound flights, 30–60 passengers
per flight, and a 6-hour arrival horizon. (The departure limit of 4 exists to allocate
check-in/gate groups; arrivals do not have those groups.) New behavior defaults to a 5-minute
disembarkation start delay, a 10-minute passenger release window, a 30-minute touchdown-to-bags-
ready delay, and a 50/50 domestic/international flight mix. These settings must be exposed as
runtime configuration and clearly labelled synthetic.

Arrivals passport control starts with 6 shared lanes of capacity 60 each, least-populated-lane
routing with lowest-index tie breaking, and a 3-minute mean exponential service time capped at
five times the mean. A full stage retries until capacity is available; it does not discard a
passenger. These values match the existing departure passport-control assumptions as an initial
comparison point. Arrival passport parameters remain separately configurable; the two passport
flows are not the same resource and do not share queues in this iteration.

### 2.3 Explicitly out of scope

- Runway ordering, landing/take-off separation, taxiing, aircraft stands, gate allocation, and
  flight delays caused by aircraft resources.
- Changes to the departure passenger path, departure deadlines, or the GUI display.
- Customs, baggage search, connecting passengers, missed connections, and passenger-specific
  baggage counts.
- Machine-learning policies. The `ml` branch remains an offline training plan, not a runtime
  dependency for this iteration.

## 3. Proposed software requirements

| ID | Requirement |
| --- | --- |
| I2-F-01 | The simulation shall represent each inbound flight with a unique run-local identifier, touchdown tick, passenger count, and domestic/international category. A flight is active from touchdown until its last passenger exits. |
| I2-F-02 | The simulation shall create exactly the configured number of passenger records for each inbound flight and associate each passenger with that flight. |
| I2-F-03 | The simulation shall release passengers after touchdown according to the configured start delay and release window. Each generated release time shall fall in the inclusive start/exclusive end interval and be processed in chronological order. |
| I2-F-04 | Domestic passengers shall bypass arrivals passport control. International passengers shall enter one of the shared arrivals passport-control lanes. |
| I2-F-05 | Each arrivals passport-control lane shall be a bounded FIFO with one server. A passenger shall leave the lane only after service completes. A full stage shall follow a defined retry/failure policy and shall never overwrite another passenger. |
| I2-F-06 | A passenger shall become eligible to exit after the applicable passport-control path is complete and the flight's baggage-ready event has occurred. The passenger shall be counted at the landside exit exactly once. |
| I2-F-07 | Simulation completion shall account for every generated passenger as exited or unfinished; no passenger may disappear silently. |
| I2-F-08 | The simulation shall report per-flight passenger totals, exited and unfinished counts, average total terminal time, and per-queue throughput, average queue wait, and maximum occupancy. |
| I2-F-09 | The event log shall distinguish inbound flights and arrival stages from departure events, with simulated tick, event type, passenger ID when applicable, flight ID, and queue/stage when applicable. |
| I2-F-10 | Given the same configuration and seed, a run shall produce the same schedule and passenger-specific release/service draws. Routing and metrics shall be deterministic for the same logical arrival/service events, independent of thread scheduling. |
| I2-F-11 | Arrival schedule, counts, category mix, release timing, baggage-ready delay, passport lane count/capacity, service-time mean, and seed shall be configurable at run time without recompilation. |
| I2-C-01 | The implementation shall use the existing C11, POSIX threads, CMake, bounded queues, and static-allocation approach unless a documented requirement demonstrates that a change is needed. |
| I2-C-02 | Existing iteration 1 departure behavior and its tests shall remain passing and unchanged in behavior. |

## 4. Architecture and implementation direction

The current `stage_t` routes `passenger_t` objects tied to departure `flight_t` records; its
server functions implement departure deadlines and handoffs. Do not pass arrival records through
that interface by casting or overloading departure fields.

Use a separate arrivals domain in this iteration:

- `arrival_flight_t` owns touchdown, passenger count, category, and baggage-ready timing.
- `arrival_passenger_t` refers to its arrival flight and holds its run-local passenger ID and
  lifecycle state needed for exact accounting.
- `arrival_flight_generator.[ch]` creates a valid, sorted synthetic arrival schedule.
- `arrival_passenger_generator.[ch]` creates records and their sorted release schedule, then
  releases them into the arrivals flow.
- `arrival_passport.[ch]` owns the shared passport-control lanes and their server threads. It
  may reuse `queue_t`, the clock, and random primitives, but it must have type-safe arrival
  routing and arrival-specific event hooks.
- `arrival_simulation.[ch]` owns bounded flight/passenger storage, sorts all passenger releases
  globally by `(release_tick, passenger_id)`, and runs one dispatcher over that logical schedule.
  A flight remains active from touchdown through its final terminal outcome.
- Extend event logging and metrics with arrival event types and queue names. Keep the GUI wire
  protocol unchanged in iteration 2 unless a separate GUI requirement is accepted.

Prefer isolated arrival modules over refactoring the departure pipeline just to share typed
flight/passenger records. Reuse the low-level queue, clock, logging, and build infrastructure.
If a shared abstraction becomes necessary, first document the required interface and prove that
departure behavior remains unchanged.

### 4.1 Deterministic random streams and lane schedule

The current process-wide random stream is mutex-protected but draw ownership depends on thread
scheduling. I2-F-10 therefore requires independent deterministic streams. Derive a stream seed
from `(master_seed, flight_id, subsystem_id, passenger_id)` as applicable. Use distinct stream
IDs for schedule generation, release timing, and passport service. Baggage availability is a
configured deterministic offset.

The global dispatcher admits equal-time releases by passenger ID. Before admission, it updates
each lane's predicted waiting population against that logical tick; least-populated routing and
full-capacity retry do not depend on when a server thread wakes. A lane tracks planned FIFO
service starts and completion ticks while its server thread performs bounded queue handoff and
waits for those ticks. Arrival events are buffered and sorted by
`(tick, event priority, flight_id, passenger_id, lane)` before the CSV closes. This keeps lane
service threaded while making routing, event rows, and metrics reproducible.

### 4.2 Time and capacity limits

`tick_t` is currently 16-bit and wraps after roughly 9.1 simulated hours. Widen the shared clock
tick and alarm countdown to 32-bit before arrival scheduling is integrated; this preserves
iteration 1 timing semantics while removing the short wrap horizon. Use checked arithmetic for
all derived arrival ticks and reject durations that exceed the 32-bit range. Start with 8
flights per run, up to 8 active inbound flights, and 60 passengers per flight.

## 5. Metrics and event contract

The arrival event stream shall include at least:

| Event | Meaning |
| --- | --- |
| `arrival_flight_created` | Inbound flight becomes active at touchdown. |
| `arrival_passenger_created` | Passenger record is created for the inbound flight. |
| `arrival_passenger_released` | Passenger begins the terminal path after disembarkation. |
| `arrival_passport_entry` | Passenger joins a passport lane. |
| `arrival_passport_service_start` | The lane server begins serving that passenger. |
| `arrival_passport_exit` | Passport service completes and the passenger leaves the lane. |
| `arrival_bags_ready` | The flight-level baggage availability event occurs. |
| `arrival_passenger_exited` | Passenger reaches landside exit. |
| `arrival_flight_finished` | All passengers have exited or are explicitly counted unfinished. |

Queue wait is measured from passport-lane entry to service start; service duration is measured
from service start to passport exit. These timestamps are recorded in the event stream so wait
is not inferred by subtracting debug-log text. Total terminal time is measured from passenger
release to landside exit. Maximum occupancy is based on queue-entry/exit events.
The report shall identify incomplete or unbalanced event streams instead of silently treating
them as zero wait.

## 6. Verification and acceptance

Iteration 2 is accepted when all of the following hold:

1. Every generated passenger follows exactly one legal route for their flight category.
2. Domestic passengers never enter passport control; international passengers cannot exit
   before passport service completes.
3. No passenger exits before both required processing and the baggage-ready event.
4. Multiple inbound flights contend for the same passport lanes and no passenger is overwritten
   or lost when queues fill.
5. Counts balance per flight: generated = exited + unfinished, and every event references a
   valid passenger/flight pair.
6. Queue metrics match hand-calculated fixtures, including waits, service durations, occupancy,
   and maximum occupancy.
7. Identical seed/configuration runs have identical event and metric output, including with
   deliberately varied thread scheduling.
8. Invalid capacities, rates, time windows, and tick-overflow configurations are rejected.
9. The full iteration 1 test suite still passes; arrival tests pass in debug and relevant
   sanitizer/thread-checking presets.
10. A short documented command runs a representative arrivals scenario and produces the event
    log and metrics report.

## 7. Work plan and tickable task list

### Phase 0 — Requirements and baseline

- [x] **P0.1** Inspect the current branch, iteration 1 plan, build layout, event log, and passenger
  stage interfaces.
- [x] **P0.2** Create this iteration 2 plan with scope, proposed flow, requirements, architecture
  direction, acceptance checks, and a progress checklist.
- [x] **P0.3** Set the working assumptions: mock touchdown arrivals; 50/50 domestic/international
  flight mix; baggage-ready event; 5-minute start delay, 10-minute release window, and 30-minute
  bag delay; 8 flights/6-hour horizon/4 active/30–60 passengers; six 60-place immigration lanes;
  least-populated routing; 3-minute exponential service capped at 5× mean. These are synthetic,
  configurable defaults, not airport measurements.
- [x] **P0.4** Finalize the proposed SRS and traceability from every I2-F requirement to design
  items and tests; preserve this checklist as the execution tracker.

### Phase 1 — Detailed design

- [x] **P1.1** Define records and lifecycle. `arrival_flight_t`: `uint8_t id`, `uint8_t
  passenger_count`, category, touchdown/bags-ready ticks, exited count, baggage-ready flag, and
  completion synchronization. `arrival_passenger_t`: `uint16_t id`, flight pointer, release and
  passport/exit timestamps, and a state enum (`CREATED`, `RELEASED`, `QUEUED`, `SERVING`,
  `PASSPORT_DONE`, `EXITED`). Static storage is 8 flights × 60 passengers; IDs are
  `flight_id * 60 + passenger_index`.
- [x] **P1.2** Define defaults and validation: 8 flights max, 8 active, arrivals in a 6-hour
  horizon from simulation start, 30–60 passengers, 50% international flights, seed 1, touchdown
  grid points drawn uniformly with replacement, so coincident arrivals are valid. Reject out-of-range
  counts, reversed ranges, bad percentages,
  zero/overflowing durations, and ticks beyond `UINT32_MAX`. Report `SCHEDULE_ERROR` if
  configured flights cannot be placed without exceeding run limits.
- [x] **P1.3** Define release times in ticks: touchdown + 5-minute start delay + a uniform integer
  offset in `[0, 10 minutes)`, independently for each passenger using its flight's release
  stream. Sort by `(release_tick, passenger_id)`; exact ties are admitted in passenger-ID order.
- [x] **P1.4** Define bags-ready as touchdown + 30 minutes. Passenger exit occurs at the later of
  passport completion (or release for domestic) and bags-ready. Each flight emits one bags-ready
  event; passenger bag wait is reported separately from passport queue and service time.
- [x] **P1.5** Define six shared lanes, each with a 60-passenger FIFO; one server per lane;
  exponential service with 180-second mean and a 900-second cap. Choose the least-populated
  lane, tie by lowest lane index. If all queues are full, retry at the next tick; never drop.
  Lane mutex/condition protects queue availability and stop state; `queue_t` protects FIFO
  internals. Test teardown requests stop, drains/joins servers, then deinitializes queues.
- [x] **P1.6** Define CSV events in §5. Queue wait is entry→service-start; service is
  service-start→passport-exit; terminal time is release→landside exit. Ticks are converted to
  simulated milliseconds using `SIMULATION_MS_PER_TICK`. Metrics report mean and maximum wait,
  service and terminal time, completed count, max waiting occupancy, and incomplete count.
- [x] **P1.7** Define command-line runtime configuration: `--seed`, `--flights`,
  `--horizon-minutes`, `--min-passengers`, `--max-passengers`, `--international-percent`,
  `--disembark-delay-minutes`, `--disembark-window-minutes`, `--bags-delay-minutes`,
  `--passport-lanes`, `--passport-capacity`, and `--passport-mean-seconds`. Invalid/unknown
  options fail with usage text; defaults are printed in `--help`.
- [x] **P1.8** Define bounded storage, 32-bit tick migration, failure cleanup, separate arrivals
  types, direct CSV event path, and unchanged GUI/departure interfaces in §§4–5 and §9.

### Phase 2 — Randomness and data foundations

- [x] **P2.1** Add seedable deterministic PRNG stream support without changing existing callers'
  behavior until their migration is covered by tests.
- [x] **P2.2** Add tests for stream reproducibility, stream separation, and independence from
  thread call order.
- [x] **P2.3** Implement and test arrival flight configuration validation and sorted schedule
  generation.
- [x] **P2.4** Implement and test passenger creation, category assignment, unique IDs, and
  release-time generation.
- [x] **P2.5** Widen `tick_t` and alarm countdowns to 32-bit, add checked tick arithmetic, and
  test long durations and overflow boundaries without changing normal iteration 1 timing.

### Phase 3 — Arrivals processing

- [x] **P3.1** Implement arrival passenger and flight records with bounded static storage and
  explicit lifecycle/accounting.
- [x] **P3.2** Implement arrivals passport-control queues and server threads with safe blocking,
  full-queue handling, and deterministic service draws.
- [x] **P3.3** Implement domestic bypass and international passport routing.
- [x] **P3.4** Implement disembarkation release scheduling and flight-level baggage-ready events.
- [x] **P3.5** Implement passenger exit and flight completion, ensuring each passenger receives
  exactly one terminal outcome.
- [x] **P3.6** Implement the arrivals runtime and simulation coordinator with failure cleanup and
  worker joins.

### Phase 4 — Events, metrics, and application configuration

- [x] **P4.1** Extend the event log with arrival event types while preserving existing departure
  CSV compatibility or versioning the schema explicitly.
- [x] **P4.2** Emit flight, passenger, baggage, and passport-lane events at the points defined in §5.
- [x] **P4.3** Extend `tools/metrics.py` or add an arrivals metrics tool to calculate waits,
  service, occupancy, terminal time, and per-flight passenger balance.
- [x] **P4.4** Add run-time options for seed, flight count/horizon, passenger range/category mix,
  release profile, baggage delay, and passport resources.
- [x] **P4.5** Document a reproducible example invocation and the output fields in
  [`README.md`](README.md).

### Phase 5 — Verification and completion

- [x] **P5.1** Add unit tests for config validation, schedule generation, passenger release,
  random streams, and baggage timing.
- [x] **P5.2** Add passport queue/server tests for FIFO, service completion, contention,
  saturation, shutdown, and passenger conservation.
- [x] **P5.3a** Add integration tests for domestic and international paths, multiple concurrent
  flights, and baggage-ready exit gating.
- [x] **P5.3b** Add injected worker/clock failure tests and verify unfinished accounting and cleanup.
- [x] **P5.4** Add metrics tests using hand-built event fixtures and verify count balance and
  unbalanced-stream reporting.
- [x] **P5.5** Run the complete debug suite and arrivals ASan/UBSan and TSan checks; attempt
  Valgrind when installed. Record exact commands and outcomes here.
- [x] **P5.6** Run a seeded end-to-end scenario twice and compare event logs and metrics byte for
  byte.
- [x] **P5.7a** Review requirement traceability and record actual defaults, validation evidence,
  and known limitations in this plan.
- [x] **P5.7b** Implement deterministic routing/event ordering across thread schedules and close
  the I2-F-10 acceptance gap; verified below.

## 8. Requirement-to-test traceability

| Requirement | Planned verification |
| --- | --- |
| I2-F-01–02 | `test_arrival_flight_generator`, `test_arrival_passenger_generator`, and `test_arrival_simulation`: IDs, counts, ownership, categories, concurrent flight records. |
| I2-F-03 | `test_arrival_passenger_generator`: release bounds, chronological ordering, ID tie-breaks, and overflow. |
| I2-F-04–06 | `test_arrival_simulation`: domestic bypass, international passport entry, bags-ready gating, and single exits. |
| I2-F-05 | `test_arrival_passport`: FIFO, full queue retry, service completion, stop/drain; `test_arrival_simulation`: shared multi-lane contention. |
| I2-F-07 | `test_arrival_failure_cleanup`: injected dispatcher and clock-alarm failures account generated passengers as unfinished; successful integration test balances exits. |
| I2-F-08–09 | `tests/metrics/test_arrival_metrics.py`: hand-calculated time/occupancy and unbalanced streams; integration CSV checks event fields. |
| I2-F-10 | PRNG stream tests, same-process repeated simulation byte comparison under varied thread startup delays/yields, and separate seeded CLI event/metrics output comparisons. |
| I2-F-11 | CLI option parsing exercised by the representative seeded run and `Airport_Simu --arrivals --help`; generator tests cover invalid configs. |
| I2-C-01–02 | Full 28-test debug suite; arrivals ASan/UBSan and TSan suites; existing departure and real-clock GUI tests. |

## 9. Risks and controls

| Risk | Control |
| --- | --- |
| The departure stage API is typed around departure `flight_t`/`passenger_t`. | Keep arrival types and stage wrappers separate; do not cast arrival records through departure APIs. |
| Global PRNG draw order changes with thread scheduling. | Add deterministic independent streams and test against varied call order before concurrent flow integration. |
| `tick_t` wraps after about 9.1 simulated hours. | Validate total schedule plus drain time against the representable horizon; use checked additions. |
| Telemetry/GUI protocol has departure-specific stage IDs and fixed capacities. | Do not extend the GUI protocol in this scope; add arrivals to the CSV event/metrics path only. |
| Arrival profiles and service values lack airport-specific measurements. | Label defaults synthetic, make them configurable, and avoid presenting outputs as operational predictions. |
| Baggage availability can dominate total arrival time. | Track it as a distinct flight-level delay and report baggage wait separately from passport queue wait. |

## 10. Decisions and changes

Working choices in §2 are the implementation baseline unless changed here. Record any change
with date, choice, reason, and affected requirement/task IDs. Do not silently change event
semantics or defaults after tests are written.

| Date | Decision/change | Reason | Affected IDs/tasks |
| --- | --- | --- | --- |
| 2026-12-07 | Accepted for execution: touchdown-triggered mock arrivals; domestic bypass; international passport control; flight-level baggage-ready event; no aircraft/runway model; synthetic configurable defaults listed in §2. Use up to 8 active inbound flights because departure lane-group limits do not apply. | User authorized execution of this plan; defaults define a testable first scope without claiming airport-specific data. | I2-F-01–11, P0.3 |
| 2026-12-07 | Widen the shared simulated tick to 32-bit. | A full arrival run and its queue drain can exceed the existing 16-bit 9.1-hour horizon. | I2-C-01, P2.5 |
| 2026-12-07 | Add a globally ordered release dispatcher, predicted FIFO waiting counts/service timelines, and canonical arrival-event flush order. | Repeated multi-flight runs initially varied by row order and one tick. The logical timeline keeps lane workers but removes OS wake order from routing and timestamps. Repeated three-lane CLI runs and an in-process integration comparison then matched byte for byte. | I2-F-10, P5.6 |

## 11. Iteration 1 references

The departure requirements and design remain in [`../iteration-1/plan.md`](../iteration-1/plan.md).
Relevant reusable components include `queue_t`, the simulated clock, event logging, build/test
infrastructure, and established lane synchronization patterns. Review each component's interface
before reuse; the existing `stage_t` is not a type-safe arrivals-stage interface.

## 12. Progress log

- **2026-12-07:** Inspected the iteration 2 branch baseline and finalized the synthetic defaults.
  Added independent PRNG stream APIs and tests; widened `tick_t` and clock alarm counters to 32
  bits; updated flight-schedule overflow validation and preserved the GUI protocol's 16-bit wire
  tick. Added sorted inbound-flight and passenger-release generators with deterministic seed
  derivation, checked schedule bounds, and tests for tie order, reproducibility, category edges,
  invalid configs, and 32-bit horizon cases. Debug build succeeds without warnings; the focused
  random, clock, GUI protocol, departure-schedule, and arrival-generator tests pass.
- **2026-12-07:** Implemented arrival passport FIFO lanes, per-passenger deterministic service
  draws, flight processing, release/baggage gating, arrival CSV events, CLI configuration, and
  `tools/arrival_metrics.py`. Added hand-built metrics tests and documented example commands.
  Domestic and international end-to-end runs balance all passenger counts. Failure-injection
  tests cover dispatcher-thread creation and alarm failures with unfinished accounting. The full
  debug suite passes 28/28 with local Unix-domain socket access
  (the two socket receiver tests cannot bind inside the restricted sandbox). Added a four-flight domestic/international
  integration test for bags-ready gating; that test also passes in ASan/UBSan and TSan. Arrival
  metrics now check baggage and passport exit ordering and report mean/max wait and service.
  P5.5's available checks passed. ASan/UBSan arrival tests pass with
  `ASAN_OPTIONS=detect_leaks=0`; TSan arrival, queue-thread, and clock-thread tests pass. Valgrind
  is not installed. At this checkpoint repeated runs revealed row-order and one-tick variation;
  the deterministic dispatcher/service timeline in §4.1 was implemented in response.
- **2026-12-07:** Ran a four-flight, 32-passenger, three-lane international scenario twice in
  separate processes. `diff` found identical CSV event logs and identical JSON metrics. The
  integration test also runs the same four-flight simulation twice in one process and compares
  event files byte for byte; its test wrapper varies thread startup delay and yields between
  starts. Routing derives from globally ordered release ticks and planned waiting/service state;
  arrival records sort by logical tick and stable event priority. Failure-injection and integration
  tests pass after this change. All iteration 2 acceptance items now have supporting test or
  repeated-run evidence; the full debug suite passes 28/28, ASan/UBSan 6/6, and TSan 8/8.
- **2026-12-07 integration:** Merged this track with the aircraft and GUI integration branch.
  The on-block contract now carries flight ID, gate group, passenger count, and actual on-block
  tick. The default app drains those records into the arrivals simulation; `--arrivals` retains
  the standalone mock-schedule workflow. The combined real-clock integration test exercises the
  aircraft queue through passenger exits.
- **Validation commands:** `cmake --build --preset debug -j4`; full debug suite:
  `ctest --test-dir build/debug --output-on-failure` (28/28); ASan/UBSan build and focused tests:
  `CCACHE_DISABLE=1 cmake --build --preset asan -j4` and
  `ASAN_OPTIONS=detect_leaks=0 ctest --test-dir build/asan --output-on-failure -R 'test_random_stream|test_arrival_'`
  (6/6); TSan build and focused tests:
  `CCACHE_DISABLE=1 cmake --build --preset tsan -j4` and
  `ctest --test-dir build/tsan --output-on-failure -R 'test_random_stream|test_arrival_|test_queue_threads|test_clock_threads'`
  (8/8); metrics fixtures: `PYTHONDONTWRITEBYTECODE=1 python3 -m unittest tests/metrics/test_arrival_metrics.py` (3/3). Repeated-run commands use the example in `README.md` with `--seed 42 --flights 4 --horizon-minutes 2 --min-passengers 8 --max-passengers 8 --international-percent 100 --disembark-delay-minutes 1 --disembark-window-minutes 1 --bags-delay-minutes 1 --passport-lanes 3 --passport-capacity 2 --passport-mean-seconds 5`; both CSV and JSON outputs were diffed.
