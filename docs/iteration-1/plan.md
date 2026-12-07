# AI Smart Airport: Iteration 1 Plan

## 1. Project Context

AI Smart Airport is a real-time simulation of an airport that manages air traffic and passenger flow. Aircraft and passengers compete for shared, limited resources: the four checkpoints (check-in, passport control, security and the gate waiting area), the boarding gates and the runways. The system decides how those resources are allocated, first with simple routing policies, later with real-time scheduling algorithms (RM, DM, EDF) and AI-based decision making.

- **Back end:** the simulation core, written in C (C11) with POSIX threads and built with CMake.
- **Front end:** a separate 2D GUI that shows the state of the back end. It is planned in its own document.

**Terminology.** A **checkpoint** is one of the four places a departing passenger is processed or waits: check-in, passport control, security and the gate waiting area. A **stage** is a position in the passenger's pipeline (SRS-F-02): check-in, passport control, security and boarding. The first three checkpoints are stages; the gate waiting area is a holding area with no server and no queue, and boarding is a stage but not a checkpoint. A **lane** is one server and its FIFO within a stage (SAD-03).

## 2. Process

Development follows the **SWE process group of Automotive SPICE (ASPICE)**, applied as an **iterative V-model**. Each iteration runs the whole V on a small slice of the system:

| Left side (this plan) | Right side (verified by) |
| --- | --- |
| Software requirements specification (SRS) | System tests |
| Software architecture description (SAD) | Integration tests |
| Software detailed design (SDD), then implementation | Unit tests |

This document covers the left side of the V for iteration 1. The tests are planned in a separate test plan, and trace back to the IDs used here. ASPICE sets the process, not the document format: the SRS, SAD and SDD below are our own lightweight documents, and every requirement, architecture element and design decision has an ID so that it can be traced and verified.

## 3. Iteration 1 Scope

- **Component:** passenger flow management and queue modelling.
- **In scope:** departing passengers only.
- **Deferred:** arriving passengers, the aircraft side (runways, gates, taxiing) and the GUI front end. Flight departure times are mocked until the aircraft model replaces them.

## 4. Repository Baseline

What the repository already provides, and what it means for this iteration.

| Item | Current state | Consequence for the plan |
| --- | --- | --- |
| `src/queue.[ch]` | Ring-buffer FIFO of fixed-size items over a caller-provided buffer. One internal mutex per queue, taken by both `queue_push` and `queue_pop`, neither of which blocks; they report full or empty. Occupancy is held in a `uint8_t` size field, so the capacity is at most 255 items. Lifecycle is `queue_init` and `queue_deinit`, and the header documents that deinit assumes the queue is quiescent. | Reused as the lane FIFO (SDD-17). It has no blocking wait, no length accessor and no way to inspect or lock several queues together (see open items). Covered by unit tests, see the tests row. |
| `src/backend/stages/` | Six modules: `stage.[ch]` (shared lane API and the three router policies), `check_in.[ch]`, `passport.[ch]`, `security.[ch]`, `gate.[ch]` and the `stages.[ch]` umbrella. Four exported stage descriptors: `check_in_stage` (12 lanes), `departure_passport_stage` (6), `departure_security_stage` (4) and `gate_stage` (4). Each `lane_t` wraps a `queue_t` over a static 60-slot buffer (SDD-17) and carries a mean serving time in simulated milliseconds, a last-served tick and a `server_thread` field. `stage_t` has a replaceable router pointer; `router_params_t` can restrict routing to a subset of lanes. `stages_init()` initialises every lane and starts every stage's servers; check-in and gate are T-minus state machines, and the gate also owns the per-flight waiting area and feeder, started and joined one flight at a time. | Partially implements SAD-03, SAD-05, SAD-07 and SRS-F-10; the concrete records and policies are in SDD-18/19. Current implementation gaps are tracked in `.agents/LOG_ITERATION_1.md`. |
| `src/backend/passenger.[ch]` | A passenger record: an identifier within its flight and a pointer to that flight. `passenger_init()` fills both; the storage is owned by the caller, per SDD-15. | The passenger half of SDD-03. |
| `src/backend/passenger_generator.[ch]` | Creates a flight's N passenger records and their sorted check-in arrival schedule, then runs a worker that routes each passenger into the flight's check-in lane group at its arrival time. Arrival times follow the §5.4 profile (12.5% T-180→T-150, 75% T-150→T-90, 12.5% T-90→T-60) drawn from the global generator. Passengers that cannot be routed before T-60 are counted as missed at check-in. | Implements SAD-02 and the check-in half of SDD-06; covered by `test_passenger_generator`. |
| `src/backend/flight_generator.[ch]` | Generates a sorted schedule of `flight_t` records with random departure times over a configurable horizon and random `N` in a configurable range from the global generator, enforcing at most `FLIGHTS_CONCURRENT_DEPARTURES_MAX_COUNT` (4) active flights (`[T-180, T-15)`) and assigning conflict-free `lane_group_idx` slots. | Implements SDD-04 slot allocation and SDD-11/SDD-12 schedule generation; covered by `test_flight_generator`. |
| `src/gui_protocol.[ch]` | Shared fixed-width little-endian codec for telemetry update, snapshot and heartbeat datagrams. Defines the five passenger locations and lane counts used by the GUI. | Backend and GUI must use the same wire contract. |
| `src/backend/event_log.[ch]` | Writes structured simulation events as CSV rows (`timestamp,event_type,passenger_id,flight_id,queue`) and reports I/O failures. | Implements the event-recording portion of SRS-F-07; event source hooks are in flight, passenger generation and stages. |
| `src/backend/telemetry.[ch]` | Observation state for up to four live flights and 240 passengers; queues updates in a fixed-size overwriting ring, sends nonblocking UNIX datagrams, periodic full snapshots and heartbeats, and requests a snapshot after ring overflow. It also writes the CSV event sink. Initialise it before creating flights; stop it after simulation workers have stopped. | Implements the current GUI branch back-end wire contract. Flight counts, registered N, and per-queue metrics are not carried by this protocol; SRS-F-06 and the GUI protocol gaps remain open. |
| `src/backend/flight_runtime.[ch]` | Per-flight lifecycle coordinator (the "runtime"): owns a flight's passenger records and passenger generator, runs one flight-timeline thread that starts the generator and the flight's gate feeder, joins both by gate close, and releases the gate slot. Passengers live in the runtime (SDD-15); per-flight accounting stays with telemetry (SDD-03). The runtime also tells telemetry when its flight becomes live and when it closes. | Implements SAD-05 and SDD-20; covered by `test_flight_runtime`. |
| `src/backend/simulation.[ch]` | Simulation driver: generates the flight schedule with the flight generator, waits for each flight's check-in opening (T-180), joins the previous flight of the same lane group before the group is reused, and starts that flight's runtime. The schedule and the runtimes live in static storage for the whole run. | Implements SDD-21; covered by `test_simulation`, an integration test that runs the full schedule through the generator, runtimes, stages, telemetry and CSV event log, including lane-group reuse, flight and passenger event ordering, and injected worker, clock and init failures, and by `test_realtime_gui`, which runs one flight on the real clock thread with a real telemetry datagram receiver. It is the link between the schedule and the per-flight runtime. |
| Build | CMake 3.22, C11. Strict warning set including `-Wconversion`, `-Waggregate-return` and, on GCC, `-Wstack-usage=1024`. Options for ASan/UBSan, TSan and valgrind (memcheck, helgrind, drd), with presets `debug`, `asan`, `tsan`, `valgrind` and `helgrind` in `CMakePresets.json`, one build directory each. `SIM_SANITIZER` and `SIM_VALGRIND`/`SIM_VALGRIND_TOOL` select the instrumentation; `SIM_TEST_ENV` and `SIM_TEST_WRAPPER` prefix or decorate the test command where the host environment needs it. | SRS-C-03. Large objects must be static, and no function returns a struct by value. |
| Tests | Unity and CMock (v2.7.0) through `add_cmock_test`, 60 s default timeout. The queue module has five registered targets: `test_queue` (14 tests), `test_queue_wrap_1`, `_7` and `_255` (ring wrapping, two fills each) and `test_queue_threads` (2 producers and 2 consumers under pseudo-random access). All pass under every preset, including `asan`, `tsan`, `valgrind` and `helgrind`. | One unit test target per module, with neighbouring modules mocked. The clock and logging modules add five more targets under the same presets, and the stage module adds `test_router_policies` for the three router policies and
`test_lane_servers` for the check-in/passport handoff. These targets set the pattern for the modules of this iteration. |
| Application target | `Airport_Simu`, built from every back-end source and `gui_protocol.c` (`src/backend/main.c` is the entry point). It initialises logging, the clock, telemetry and the stages, starts the telemetry sender, runs the default simulation driver, then tears the stages and telemetry down. The clock thread has no teardown and lives until the process exits. | The runnable composition of SAD-05. Built in every preset; a full default run takes about 4.5 real hours at the default speed factor, so the fast-clock test build is used to exercise it end to end. |
| Style guide | `.agents/STYLES.md`: tabs, K&R braces, Doxygen on every function, banner-style file sections, `STATIC` macro for testability (prescribed by the guide but not yet defined anywhere in the repository), an adopted MISRA C:2012 subset, British English comments. Accepted deviations are logged in that guide. | SRS-C-02. |
| README | Title only. | To be filled in. |

## 5. Software Requirements Specification (SRS)

Queue parameters (lanes, service times, generation profiles) describe the behaviour of the modelled system and are not under its control. The time constraints are the deadlines the system must meet. The two are linked: if arrivals outpace a queue's service capacity, its deadlines are missed.

### 5.1 Requirements

| ID | Category | Requirement |
| --- | --- | --- |
| SRS-F-01 | Functional | The system shall model the four departing-passenger queuing stages (check-in, passport control, security, boarding). Each stage consists of lanes with the parameters in 5.2, and each lane is a FIFO queue with one server (M/M/1). |
| SRS-F-02 | Functional | A passenger shall go through these stages in order: check-in, passport control, security, gate waiting area, boarding. The gate waiting area is a holding area, not a queue. |
| SRS-F-03 | Functional | The system shall create the passengers of each flight, with their flight built in, according to the generation profiles in 5.4, and shall route them to a check-in lane of that flight. |
| SRS-F-04 | Functional | The system shall enforce the time constraints in 5.3. |
| SRS-F-05 | Functional | The system shall run on a simulated clock whose speed relative to real time is configurable at startup. |
| SRS-F-06 | Functional | The system shall record, per flight, the number of passengers checked in, boarded, missed at check-in and missed at the gate, and, per queue, the average waiting time and the maximum length, and shall report them at the end of the run. |
| SRS-F-07 | Functional | The system shall write a timestamped event log of passenger and flight events (stage entry and exit, deadline events). |
| SRS-F-08 | Functional | All random draws (departure times, arrival times, service times) shall be reproducible from a seed given at startup, independently of thread scheduling. |
| SRS-F-09 | Functional | Queue parameters, time constraints, generation profiles and the range of N shall be configurable at startup without recompiling. |
| SRS-F-10 | Functional | A passenger entering a stage shall be routed to one of its lanes by a routing policy. The policy shall be replaceable. The default policy is to join the shortest line (proposed). |
| SRS-C-01 | Constraint | The back end shall be implemented in C (C11) with POSIX threads and built with CMake. |
| SRS-C-02 | Constraint | The code shall follow the project style guide (`.agents/STYLES.md`), including its adopted MISRA C:2012 subset. Violations are flagged, and accepted deviations are logged in the guide. |
| SRS-C-03 | Constraint | The code shall build without warnings under the project's warning set, and its unit tests shall pass under the `asan`, `tsan` and `valgrind` presets. |

### 5.2 Queue parameters

| Queue | Scope | Lanes (c) | Mean service time | Max throughput |
| --- | --- | --- | --- | --- |
| Check-in | per flight | 3 | 5 min | 36 per hour per flight |
| Passport control | shared | 6 | 3 min | 120 per hour |
| Security | shared | 4 | 20 s | 720 per hour |
| Boarding | per flight | 1 | 10 s | 360 per hour per flight |

Service time is the time spent at the server, excluding waiting, and is exponentially distributed. The values are assumptions from the team's experience, to be tuned. The 20 s security value is consistent with the roughly 14 s per passenger per lane implied by Wang (2017, Journal of Applied Mathematics and Physics).

### 5.3 Time constraints

T is the scheduled departure time of the flight.

| ID | Queue | Event | Time |
| --- | --- | --- | --- |
| SRS-T-01 | Check-in | opens | T-180 min |
| SRS-T-02 | Check-in | closes (including bag drop) | T-60 min |
| SRS-T-03 | Boarding | opens | T-40 min |
| SRS-T-04 | Boarding | gate closes | T-15 min |

Check-in is active from T-180 to T-60, and boarding service from T-40 to T-15. Passport control and security have no window of their own. The values are typical industry timings (check-in opens 2 to 3 hours before departure, closes 45 to 60 minutes before for domestic and 60 or more for international flights, boarding opens 30 to 45 minutes before, the gate closes 15 to 20 minutes before). Sources: Travel Sentry, Transpovia, Airclaim, LABUSA Travel. Exact cutoffs vary by airline.

### 5.4 Passenger generation profiles

These are the generation profiles of the passengers of a flight, expressed as expected shares of its N registered passengers, so they scale with flight size. They are applied by the passenger generator, not by the queues.

| Queue | Phase | Window | Expected share of N | Expected rate (share of N per hour) |
| --- | --- | --- | --- | --- |
| Check-in | early | T-180 to T-150 | 12.5% | 25% |
| Check-in | rush | T-150 to T-90 | 75% | 75% |
| Check-in | late | T-90 to T-60 | 12.5% | 25% |
| Boarding | early line-up | T-50 to T-40 | 66.7% | 400% |
| Boarding | trickle | T-40 to T-15 | 33.3% | 80% |

Example for N = 48: check-in 12, 36 and 12 passengers per hour; boarding 192 and 38 per hour. The check-in peak equals the capacity of 3 counters (36 per hour), so a queue builds during the rush and drains afterwards. Passport control and security have no external arrival rate (see SAD-01).

## 6. Software Architecture Description (SAD)

| ID | Element | Decision |
| --- | --- | --- |
| SAD-01 | Stage chaining | Check-in lanes feed passport control, and passport control lanes feed security. Each passenger leaving a lane is routed to a lane of the next stage, so the arrivals of passport control and security are the departures of the previous stage. |
| SAD-02 | Passenger generation | A passenger generator, separate from the queues, creates each passenger with its flight built in and routes it to a check-in lane of that flight. Queues never generate passengers. The generation profiles of 5.4 are applied by the generator. Implemented by `passenger_generator.[ch]` (SDD-06). |
| SAD-03 | Lanes and routing | Every lane is a monitor (mutex and condition variable) holding a FIFO, served by one server thread that blocks while the lane is empty. Each stage has a router that picks the lane by the routing policy of SRS-F-10. The pick is optimistic and the join is per-lane, retried on the rest of the group when the chosen lane is full (SDD-22); an atomic choose-and-join was considered and rejected. This matters most for passport control and security, which are shared by up to 4 flights. |
| SAD-04 | Gate waiting area and boarding | The gate waiting area is a plain buffer without queue behaviour. Boarding is a single lane per flight. A passenger who has been through boarding leaves the system and is only counted. |
| SAD-05 | Threads | One server thread per lane; one flight-timeline thread per active flight that runs its passenger generator and gate feeder; one telemetry sender thread drains state updates and sends snapshots/heartbeats; one global clock thread (SAD-06). The main thread initialises telemetry, clock, stages and flights in dependency order, then runs the simulation driver, which activates one flight per lane group at its check-in opening (SDD-21). |
| SAD-06 | Global clock thread | A global clock thread is the only writer of the simulated tick count and the only thread that paces it; every other thread reads the tick or waits on an alarm. A wait goes through a bounded pool of 64 alarm slots shared by all threads, so it can fail with `CLOCK_STATUS_ALARMS_FULL`, and a wake-up is advisory: the condition has no predicate, so callers re-check the tick. The clock runs free and is never stopped, and its 16-bit tick count wraps after 65536 ticks (about 9.1 simulated hours), so a run must fit that window. Stage and passenger events are timestamped from the tick count. The telemetry sender is the exception: it uses real time for its heartbeat and snapshot periods, and tests substitute a fake clock for the whole mechanism. |
| SAD-07 | Stage module boundary | The stage module owns the lane sets and the routing service: three stage instances are exported for check-in, passport control and security, each with a replaceable router. A router may be limited to a subset of lanes so one flight's check-in passengers stay in its allocated group. Lanes themselves do not choose their arrivals. |

## 7. Software Detailed Design (SDD)

| ID | Kind | Decision |
| --- | --- | --- |
| SDD-01 | Simplification | Passengers are individuals; there are no groups or families. |
| SDD-02 | Simplification | There is no walking time between queues. |
| SDD-03 | Design decision | A flight holds: run-unique identifier, assigned group index (three check-in lanes and one gate slot), scheduled departure time T and registered passengers N. It holds no pointers or objects belonging to stages. A passenger holds a run-unique 16-bit identifier and a pointer to its flight. Per-flight counters (checked in, boarded, missed at check-in, missed at gate) and per-passenger status are not stored: stages report events and telemetry consumes them rather than reading stage internals. Random draws and per-stage timings are not stored either. |
| SDD-04 | Design decision | A flight is active from check-in opening (T-180) until the gate closes (T-15). At most 4 flights are active at any time. The airport has 12 pre-defined check-in lanes, allocated dynamically to flights at runtime, 3 per active flight. This also bounds the gate waiting areas and boarding lanes at 4 each. |
| SDD-05 | Design decision | The gate stage owns one waiting area per group index, each a `queue_t` over `GATE_CAPACITY` (60) passenger pointers, reusing the queue's mutex and blocking-safe operations. Security adds passengers to the area selected by the passenger's flight group index, reporting a full area rather than overwriting. At T-50 the feeder shuffles that queue in place with Fisher–Yates, permuting the live window of the queue's underlying ring buffer across its wrap. |
| SDD-06 | Design decision | Because N is fixed, each passenger's check-in arrival time is drawn from the profiles in 5.4 (pick a phase with its expected share, then a uniform time inside it) by `passenger_generator.[ch]` from the global generator. The count per phase is random and the total is exactly N. Boarding join times are not pre-drawn; they are generated online by the gate feeder (SDD-07). |
| SDD-07 | Design decision | A per-flight gate feeder waits to T-50 and shuffles the waiting queue in place. It then acts as an arrival generator until the gate closes at T-15: at each step it takes the current boarding rate from §5.4 (4N passengers per hour in T-50→T-40, 0.8N per hour in T-40→T-15), samples an exponential inter-arrival time from that rate, waits for it, then takes the next passenger from the waiting queue and routes it into the gate lane. Passengers still waiting at T-15 are marked missed. |
| SDD-08 | Design decision | A passenger who has not completed check-in service by T-60, or boarding service by T-15, has missed the flight. A passenger already in service at the deadline is allowed to finish. "Sending back" means popping the passenger from its lane without routing it to the next stage — the same disappearance as after boarding. Passengers still in a flight's gate waiting area at T-15 are marked missed by `stages_abandon_gate_waiting_area()`, invoked by the per-flight gate feeder started with `stages_start_gate_feeder()`. A passenger who clears security at or after the flight's gate has closed is marked missed at the gate instead of being added to the waiting area, since no feeder is left to drain it. With static allocation the record returns to the pool rather than being freed. The missed stage is reported in the event log. Rebooking on the next flight is not modelled. |
| SDD-09 | Simplification | Whether a registered passenger makes the flight depends only on the queue simulation and randomness. |
| SDD-10 | Simplification | All random draws (check-in arrival times, service times, boarding inter-arrival times and the waiting-area shuffle order) come from a single global, thread-safe generator seeded once. It is not per-flight, so results can depend on thread scheduling; that is accepted. |
| SDD-11 | Design decision | N is drawn uniformly from the integers 30 to 60 per flight (default in `flight_generator.[ch]`, configurable). At N = 48 the check-in peak matches the counter capacity, so larger flights stress check-in. The range is confirmed by the team. |
| SDD-12 | Design decision | Mock departure times fall on a 30-minute grid (3600 ticks) anchored at `earliest_departure`: each flight takes a uniformly random valid grid slot in `[earliest_departure, earliest_departure + horizon)`, and with `coincidence_percent` (default 10%) chance it instead shares the previous flight's tick when a fifth concurrent flight still fits. Slots that would make a fifth flight active in `[T-180, T-15)` are excluded. Default: 6 simulated hours, 8 flights, i.e. 12 slots for at most 4 concurrent flights. |
| SDD-13 | Design decision | The speed factor is 80 (one simulated hour per 45 real seconds), shipped as `REALTIME_TO_SIMULATION_MULTIPLIER` in `src/backend/clock.h`. |
| SDD-14 | Design decision | The event log is a CSV file with one line per event: simulated tick, event type, passenger identifier, flight identifier and queue. `event_log.[ch]` writes stage entry/exit, flight lifecycle, boarding and deadline events. |
| SDD-15 | Design decision | Static allocation is the default. Lanes, gate waiting areas, passenger and flight records, telemetry state, update ring and log buffers are file-scope arrays sized by compile-time maxima; start-up rejects any configuration that exceeds them, and nothing is allocated dynamically after start-up. Large objects are never locals, which `-Wstack-usage=1024` enforces on GCC. |
| SDD-16 | Design decision | A passenger who has finished boarding or has been sent back is counted in the flight's metrics and no longer modelled. Its record is not freed but returned to a fixed pool, in line with SDD-15. The pool is an arena of `FLIGHT_RUNTIME_PASSENGER_CHUNKS` (8) chunks of `FLIGHT_MAX_REGISTRATIONS` records, one per flight of a run. A flight takes a chunk at runtime init and keeps it until the process ends: stage servers may still reference a joined flight's passengers, so a reused chunk would race with them (observed under helgrind). This makes the arena, and therefore `SIMULATION_MAX_FLIGHTS` (8), the cap on flights per run; init fails with `INVALID` when it is exhausted. A test-only `flight_runtime_reset_arena()` clears it between test cases. A chunk is returned early only when no timeline ever ran (init failure, timeline creation failure), since no stage saw those passengers. |
| SDD-17 | Design decision | Each lane FIFO is an instance of the existing queue module (`src/queue.[ch]`) over a static buffer of pointers to passenger objects. Passenger objects are created once and only their pointers move through the lanes; the queues never copy passenger records. The queue holds at most 255 items. A lane is sized so the stage with the fewest lanes (one per concurrent flight) still holds every concurrent passenger, 240 / 4 = 60 per lane; every stage's total capacity is checked at compile time with `_Static_assert`. |
| SDD-18 | Design decision | `stage_t` holds a pointer to its `lane_t` array, a `uint8_t` lane count and a router function pointer. `lane_t` holds a `queue_t`, the mean serving time in simulated milliseconds (`mean_serving_time`), the tick of the last service and a `pthread_t` for its server. `router_params_t` carries `lane_group_offset` and `lane_group_size` for check-in subsets. The four exported instances (check-in, passport, security, gate) have 12, 6, 4 and 4 lanes; lanes and their buffers are file-scope arrays. Each stage has its own server function; check-in and gate switch on T-minus thresholds. |
| SDD-19 | Design decision | Routers return `ROUTER_STATUS_OK` or `ROUTER_STATUS_LANES_FULL`. Three policies are defined: first non-full lane, least-populated lane and least expected remaining serving time (`mean_serving_time * queue.size - (now - last_served_tick)`). Check-in uses least-populated restricted to the flight's three-lane group; the gate uses first non-full restricted to the flight's single gate lane; passport control and security use least-populated over all their lanes. |
| SDD-20 | Design decision | A per-flight runtime (`flight_runtime.[ch]`) owns the flight's lifecycle: its passenger records, its passenger generator and one flight-timeline thread. It initialises the passengers and their arrival schedule, then the timeline starts the generator and the flight's gate feeder, joins the generator, and joins the feeder at gate close, releasing the gate slot for the next flight in that group. The runtime holds the passenger storage (SDD-15) and references the caller's flight; per-flight accounting stays with telemetry (SDD-03). |
| SDD-21 | Design decision | The simulation driver (`simulation.[ch]`) owns the schedule and the per-flight runtimes in static storage (SDD-15). It generates the schedule with the flight generator, then takes the flights in departure order: it waits for the flight's check-in opening (T-180), joins the previous flight that used the same lane group, and starts the flight's runtime. The run ends when every flight's runtime is joined. A flight becomes live when its runtime starts and is released when its timeline ends, which is when telemetry is told about it; `flight_init` only records the flight's data, so a planned flight is not reported before it runs. The driver reports the first failure it meets (an invalid configuration, a schedule the generator cannot fit into the horizon, a clock that refuses an alarm, or a worker that cannot be created or joined) and joins the flights that are still running before it returns. An invalid generator configuration is reported as `INVALID`, not as a schedule error. A process runs one simulation: a second call is rejected, because the stage servers may still hold pointers into the schedule and runtime storage and telemetry keeps the flight identifiers it has already seen. |
| SDD-22 | Design decision | Lane queue mechanics. A lane is a `queue_t` (SDD-17) plus a mutex and a condition variable (SDD-18). Its server blocks in `lane_take_passenger()` while the queue is empty and no stop has been requested; `lane_push()` signals the condition after a successful push, and a stop request broadcasts it so the server can exit. Lane length is read with `QUEUE_SIZE(q)`, an atomic load of the queue's size without the lane lock, so it is a snapshot that may be stale when the router pushes. Routers therefore choose optimistically and push under the chosen lane's lock; when that lane is full they try the rest of the lane group before returning `ROUTER_STATUS_LANES_FULL`. No router holds two lane locks at once, so lane choice is not atomic across lanes: two routers may pick the same lane and one falls back. This is deliberate, not an omission: an atomic choose-and-join was considered and rejected, and the optimistic pick with a bounded retry was chosen instead. It is safe (a queue never overflows) at the cost of occasionally serving a longer lane. The queue's capacity type is `uint8_t`, so a lane holds at most 255 items (SDD-17). |

## 8. Open Items

- **To confirm by the team:** the default routing policy of SRS-F-10 (shortest line).
- **To define later:** tuning of service times and generation profiles after the first runs. An optional luggage queue at check-in is deferred: bag drop is already part of the 5-minute check-in service time.
- **Deferred:** the GUI front end, planned in its own document; the test plan for the right side of the V; and the remaining GUI protocol gaps (registered passenger counts, repairable boarded/missed counters), which the current wire format intentionally does not carry.
