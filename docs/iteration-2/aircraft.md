# AI Smart Airport: Iteration 2, Aircraft Track Plan

Status: elaborated draft for confirmation. Branch `iteration-2/aircraft`, based on
`iteration-2-integration` at `a5b2427` (iteration 1 merged, GUI merged in). No code yet; §8 lists
the decisions this plan proposes and needs confirmed before implementation starts.

## 1. Sources

- The global architecture diagram (`Airport Simulation Architecture-Global.drawio.png`, "Global"
  page, in the team lead's Downloads): the backend half below is the reference for this track.
- `docs/iteration-2/plan.md`: the track split and the contract with the arrival-passenger track
  (this track publishes an on-block event per arriving flight; that track consumes it).
- `docs/iteration-1/plan.md`: the baseline this track extends (SRS/SAD/SDD numbering, the clock,
  stages, telemetry and the simulation driver).

### 1.1 What the diagram shows

Legend: a **Component** contains **Sub-components**, which contain **Modules**; a dashed box is a
**Thread**. A solid arrow is communication via API, a dotted arrow via socket, and a dash-dot
arrow is **sequential order** (the target may not start before the source has finished).

Backend, two sub-components, both notifying a single **State management** module on change.
State management is used by the **Server** thread, which sends state updates over a socket to the
frontend **Client** thread.

| Sub-component | Path | Chain (arrows read left to right) |
| --- | --- | --- |
| Departure | Passenger path | Passenger generator (thread) → Check-in → Passport control → Security → Boarding Gates |
| Departure | Aircraft path | Flight generator (thread) → Taxi → Runway; Boarding Gates also has a sequential-order arrow into Taxi |
| Arrival | Aircraft path | Flight generator (thread) → Runway → Taxi; Taxi also has a sequential-order arrow into the passenger generator |
| Arrival | Passenger path | Passenger generator (thread) → Passport control |

The arrival passenger path is the arrival-passenger track's concern, except for the sequential
arrow into it, which is this track's output. The frontend half of the diagram is out of scope
here (§2).

### 1.2 Reading of the aircraft paths

- There is **no aircraft entity, tail pairing, turnaround or gate box** in the diagram. Each
  aircraft path is a chain of two modules (Taxi, Runway) fed by a Flight generator thread. The
  departure chain runs Taxi → Runway; the arrival chain runs Runway → Taxi.
- The only couplings to the passenger side are the two sequential-order arrows: departure Taxi
  may not start before Boarding Gates has finished (gate close), and the arrival passenger
  generator may not start before arrival Taxi has finished (aircraft parked at the gate).
- Runway and Taxi are **Modules**, not threads: in code they are stage-like servers (a FIFO, one
  server each) that the flows pass through, not timelines of their own.
- "Notifies on change" is drawn per sub-component, not per module. In the current code that role
  is split between telemetry (wire state to the GUI) and the CSV event log; §5 (AC-SDD-09) says
  which half aircraft events use in this iteration.

### 1.3 Where the earlier draft differed, and the resolution proposed here

The first draft of this plan assumed a paired aircraft (one arrival leg and the following
departure leg at the same gate, with a turnaround dwell and pushback). The diagram draws neither
pairing nor pushback. This plan keeps pairing, for three reasons, and drops pushback as a
separate step:

1. `docs/iteration-2/plan.md` and the arrival-passenger draft (SRS-AP-04) already speak of the
   arriving and departing legs of the **same flight**, and one flight identifier per visit keeps
   a single ID namespace against telemetry's caps (4 live flights, 240 passengers).
2. Physically, the aircraft that deplanes must be the aircraft that later boards; independent
   legs would have the arrival aircraft vanish after Taxi and a different one appear at Taxi.
3. Pairing costs one generated tick per flight (§6, AC-SDD-05) and one timeline thread (§5,
   AC-SDD-03); it does not add a module the diagram does not draw. The dwell at the gate is the
   interval between the two legs of one timeline, not a box.

Pushback is folded into the start of the departure Taxi service (the diagram has no pushback
module); its duration, if ever modelled, is part of the taxi-out draw.

## 2. Scope

In scope, on this branch:

- **Arrival leg:** scheduled approach tick → landing **Runway** (single FIFO server, minimum
  separation between successive landings) → **Taxi-in** (single FIFO server, drawn duration) →
  on-block at the flight's gate group, publishing the on-block event (§5, AC-SDD-07).
- **Departure leg:** gate close (T-15, unchanged) → **Taxi-out** (single FIFO server, drawn
  duration) → takeoff **Runway** (single FIFO server, minimum separation) → flown.
- **Generation:** the existing flight generator additionally emits a scheduled approach tick per
  flight, derived from a drawn turnaround, so that gate-group occupancy windows never overlap
  (§6, AC-SDD-05).
- **Wiring:** the simulation driver starts and joins one aircraft timeline per flight; the CSV
  event log gains the aircraft transitions.

Out of scope: the taxiway graph and taxi conflict routing (Taxi is one FIFO server per
direction); turnaround servicing (fuelling, cleaning, catering); connecting passengers
(arrival-passenger track); aircraft state on the GUI wire and in the frontend (decision D4, §8);
ML scheduling and allocation (iteration 3).

## 3. Requirements (SRS-AC)

| ID | Requirement |
| --- | --- |
| SRS-AC-01 | Each flight shall have one aircraft visit: one arrival leg and the following departure leg at the same gate group (`lane_group_idx`). Subject to decision D1. |
| SRS-AC-02 | No two aircraft shall be on-block at one gate group at once. Generation shall be clash-free, and the runtime shall enforce it even when queueing delays drift actual times from scheduled ones. |
| SRS-AC-03 | Landings shall use a single FIFO runway server with a fixed minimum separation between successive landing grants; a delayed aircraft shall queue rather than violate the separation. |
| SRS-AC-04 | Takeoffs shall use a single FIFO runway server with a fixed minimum separation, as SRS-AC-03. |
| SRS-AC-05 | Taxi-in and taxi-out shall each be a single FIFO server with a drawn duration per aircraft, one server per direction. |
| SRS-AC-06 | Sequential order (diagram): taxi-out shall not start before the flight's gate closes, and the on-block event shall not be published before taxi-in completes. |
| SRS-AC-07 | Passenger deadlines anchored to the scheduled departure `departure_time` (check-in T-180..T-60, boarding to gate close T-15) shall not move because of aircraft timing; actual takeoff is recorded, never fed back into them. |
| SRS-AC-08 | On completion of taxi-in, the aircraft track shall publish an on-block event carrying flight identifier, gate group and tick, through a FIFO the arrival-passenger track can consume without depending on this track's threads. |
| SRS-AC-09 | Landing grant, taxi-in entry, on-block, taxi-out entry and takeoff grant shall be recorded in the CSV event log by flight identifier. |
| SRS-AC-10 | All aircraft draws (turnaround, taxi durations, runway occupancy) shall come from the single global generator of SRS-F-08, and all aircraft storage shall be static (SDD-15). |

## 4. Parameters (proposed defaults, to confirm — decision D3)

Assumptions in the style of iteration 1 §5.2: indicative values from typical operations, to be
tuned after the first runs. One tick is 500 simulated ms (`SIMULATION_MS_PER_TICK`), so
90 s is 180 ticks and 1 min is 120 ticks.

| Parameter | Proposed value | Notes |
| --- | --- | --- |
| Turnaround (scheduled on-block to gate close T-15) | uniform integer minutes in [75, 180] | Upper bound is load-bearing: see AC-SDD-05. |
| Landing / takeoff runway separation | 90 s grant-to-grant, per runway | SRS-AC-03/04. |
| Runway occupancy (landing roll / takeoff roll) | exponential, mean 60 s, cap 180 s | Drawn at grant time by the runway server. |
| Taxi-in duration | exponential, mean 6 min, cap 20 min | Drawn when taxi-in service starts. |
| Taxi-out duration | exponential, mean 8 min, cap 25 min | Drawn when taxi-out service starts. |
| Nominal landing + taxi-in allowance | 12 min | Only converts a generated on-block tick into a scheduled approach tick (AC-SDD-05); actual durations are the runtime draws above. |
| Stage capacities | 8 aircraft (`SIMULATION_MAX_FLIGHTS`) | Static FIFOs, as everywhere (SDD-15). |

## 5. Architecture (AC-SAD)

**AC-SAD-01 — Diagram mapping.** Flight generator (thread in the diagram) maps to the existing
pure generator function called by the driver — the iteration-1 deviation, kept. Taxi and Runway
map to two new single-server stage modules, one instance per direction: `taxi_in`, `taxi_out`
(`taxi.[ch]`, two instances) and `runway_landing`, `runway_takeoff` (`runway.[ch]`, two
instances). State management maps to the existing telemetry/event-log pair, split as AC-SDD-09.

**AC-SAD-02 — Token.** The object flowing through Taxi and Runway is the `flight_t` itself; there
is no new aircraft record. `flight_t` already carries the identifier, the gate group and the
scheduled departure. Scheduled aircraft ticks live in the aircraft runtime and in a parallel
generated array (§6), so `flight.h`, passenger code and telemetry stay untouched.

**AC-SAD-03 — Aircraft timeline.** One timeline thread per flight (`aircraft_runtime.[ch]`),
mirroring `flight_runtime`: wait until the scheduled approach tick, push onto the landing
runway, wait for taxi-in completion, publish on-block, wait until gate close (T-15), push onto
taxi-out, wait for the takeoff grant, finish. The driver starts all aircraft timelines right
after generation — the threads pace themselves on the clock, so the driver does not have to merge
arrival order into its departure-ordered loop — and joins every started timeline before returning,
on success and on failure alike (the `simulation_fail` pattern). `flight_runtime` is unchanged:
its timeline still ends at gate close, and the sequential edge Boarding Gates → Taxi is honoured
because the aircraft timeline waits for the gate-close **tick**, not for a join.

**AC-SAD-04 — Stage modules are separate from the passenger stages.** `stages/stage.[ch]` lanes
are typed to `passenger_t` (queues of passenger pointers, passenger telemetry on every move), so
they cannot carry `flight_t` tokens without generalising code this iteration should not touch.
`taxi.[ch]` and `runway.[ch]` therefore repeat the lane pattern small: a `queue_t` FIFO of
`flight_t*` under a mutex/cond, one server thread, a stop flag broadcast at deinit. Each server
forwards the flight through a function pointer supplied at init (arrival taxi-in forwards to the
on-block publish; takeoff runway forwards nowhere but the event log), which keeps the modules
free of arrival-passenger dependencies. Waiting uses the run-until pattern of `simulation.c`: a
loop that re-checks the tick after every alarm, because the clock's condition has no predicate
(SAD-06).

**AC-SAD-05** is generation; see §6.

**AC-SAD-06 — Gate token.** Each gate group gets a token in `aircraft_runtime` (mutex + condition
variables, static): a timeline acquires its group immediately before publishing on-block and
releases it as taxi-out service starts. Per flight there is one timeline owning both legs, so the
token can never deadlock against itself; a following same-group flight's timeline simply waits,
which is the modelled "hold short of the gate". This makes SRS-AC-02 a runtime guarantee, not
only a generation property, covering drift between scheduled and actual times.

**AC-SAD-07 — On-block contract (frozen for the arrival-passenger track).** In `aircraft.h`:

```c
typedef struct {
        uint8_t flight_id;
        uint8_t lane_group;
        tick_t tick;
} on_block_event_t;

/* Non-blocking pop; false when empty. */
bool aircraft_on_block_next(on_block_event_t* event);
```

Backed by a static FIFO of `SIMULATION_MAX_FLIGHTS` events under a mutex. Push never blocks: the
eight-flight run cap bounds the queue, and a full queue is a logged error, not a stall. For tests
across tracks, the push function is exported under `BUILD_TESTING` (the `gate.h` internals
pattern), so the arrival-passenger track can stub on-block events against the real header.

**AC-SAD-08 — Driver and app wiring.** `simulation.c` gains a static `aircraft_runtime_t` array
next to the existing flights/runtimes, started after generation and joined before the run
returns (success or failure). `main.c` order becomes: log → clock → telemetry → stages → aircraft
stages (`taxi`/`runway` init) → telemetry start → `simulation_run` → aircraft stages deinit →
stages deinit → telemetry stop/deinit. The one-shot-per-process rule (SDD-21) applies unchanged.

**AC-SAD-09 — State reporting.** Aircraft transitions go to the CSV event log only this
iteration: five new event types (`EVENT_LOG_LANDING`, `EVENT_LOG_TAXI_IN`, `EVENT_LOG_ON_BLOCK`,
`EVENT_LOG_TAXI_OUT`, `EVENT_LOG_TAKEOFF`), written with `has_passenger == false`. No telemetry
observation and no wire element — the protocol has no aircraft element type, and adding one is
decision D4. A failed aircraft event-log write is logged and ignored; unlike passenger
observations it aborts nothing, because nothing downstream reads aircraft state back.

## 6. Detailed design (AC-SDD)

**AC-SDD-01 — No aircraft record** (AC-SAD-02 restated as the allocation decision): all aircraft
state is per-timeline (`aircraft_runtime_t`: flight pointer, scheduled approach/on-block ticks,
gate-held flag, thread, result) in static driver storage, per SDD-15.

**AC-SDD-02 — Taxi server.** Pops a `flight_t*`, draws the direction's duration
(`random_exp(mean, cap)`, SRS-AC-10), waits it out with `clock_set_alarm` re-checked against the
tick, writes the entry event, forwards. FIFO order is queue order; a flight pushed but not yet
served is simply waiting, which is the taxi queue.

**AC-SDD-03 — Runway server.** Pops a `flight_t*`, then waits until
`max(now, last_grant + separation)` (grant-to-grant spacing, SRS-AC-03/04) under the stage mutex,
stamps `last_grant`, draws occupancy, waits it out, writes the grant event at grant time (not at
occupancy end — the event marks runway entry), forwards. Separation is enforced on grants, so a
backlog delays grants instead of bunching them; occupancy and separation are separate parameters
because a runway can be empty while the separation clock still runs.

**AC-SDD-04 — Timeline waits.** Every wait is `clock_set_alarm_until(tick)` in a re-check loop
(the `simulation_wait_until` pattern), so a spurious wake-up is harmless and a passed tick
returns at once. Alarm failure surfaces as the timeline's `CLOCK_ERROR`, mapped by the driver
exactly like a flight-runtime clock error. Each timeline holds at most one alarm slot at a time:
8 aircraft threads against the pool of 64 (SAD-06), alongside the existing workers.

**AC-SDD-05 — Generation.** `flight_generator` gains turnaround fields in
`flight_generator_config_t` (`turnaround_min_minutes`, `turnaround_max_minutes`, defaulted by
`flight_generator_config_default`) and a new entry point that also fills a parallel
`aircraft_schedule_t { tick_t approach_tick; tick_t on_block_tick; }` array; the existing
`flight_generator_generate` keeps its signature and behaviour (iteration-1 tests unaffected) by
discarding the aircraft output, and aircraft scheduling is disabled when
`turnaround_max_minutes == 0`. Validation: `turnaround_min <= turnaround_max <= 180` minutes —
the 180 bound is what makes the existing group assignment carry over unchanged: a group is
reusable once the previous flight's gate close (T-15) is at or before the next flight's check-in
opening (T-180), and with turnaround ≤ 180 min the scheduled on-block (T − turnaround) is never
earlier than T-180, so the existing `slot_free_at` test already implies scheduled gate windows
[T − turnaround, T-15) do not overlap within a group. Per flight, in the existing assignment
loop: draw turnaround, compute on-block, derive approach = on-block − nominal allowance (§4);
redraw (bounded attempts, then the minimum turnaround — always feasible since the earliest
departure is T-180 ticks from 0) while approach would be negative. Status mapping is unchanged:
bad configuration `INVALID` (including turnaround above 180 min), unschedulable horizon
`CAPACITY_EXCEEDED`. Deployment times, the departure grid and coincidence (SDD-12) are untouched;
`departure_time` remains the scheduled-departure anchor (decision D5).

**AC-SDD-06 — Results and failures.** `aircraft_runtime_status_e` mirrors
`flight_runtime_status_e` (`OK / INVALID / CLOCK_ERROR / THREAD_ERROR`). The driver reports the
first failure it meets, joins every started aircraft timeline before returning, and treats an
aircraft thread-creation failure as `SIMULATION_STATUS_THREAD_ERROR`, as today.

**AC-SDD-07 — On-block publish.** Taxi-in forwards to a publish function in `aircraft.c` that
acquires the gate token (AC-SAD-06), pushes the event (AC-SAD-07), writes `EVENT_LOG_ON_BLOCK`
and signals the owning timeline. The timeline's arrival leg therefore ends exactly where the
diagram's sequential arrow leaves Taxi.

**AC-SDD-08 — Departure leg.** At the gate-close tick the timeline releases the gate token, pushes
onto taxi-out and waits; the taxi-out entry event is written when service starts. It then waits
for the takeoff grant and finishes. Nothing here writes to passenger accounting (SRS-AC-07).

**AC-SDD-09** is the reporting split of AC-SAD-09, restated as the event-log decision.

**AC-SDD-10 — Builds and tests.** New sources join `SIM_BACKEND_SOURCES`; tests follow the
`add_cmock_test` pattern with the fake clock of `test_simulation.c` (its
`clock_set_alarm_until` jumps the fake tick, which is what timeline and stage tests need). All
waits in the new code go through `clock_set_alarm_until`/`clock_set_alarm` only, so the fake
clock substitutes for the whole mechanism, as it does for the driver today.

## 7. Work breakdown

Smallest first; each step ends warning-free with its tests passing. Steps 1–3 are usable before
the arrival-passenger track exists (its stub pushes against AC-SAD-07's header).

1. **Contract and events.** `aircraft.[ch]` on-block FIFO (AC-SAD-07) + the five event-log types.
   Tests: push/pop order, empty pop, full-queue behaviour. Exit: header frozen for the other track.
2. **Taxi and runway modules** with server threads (AC-SDD-02/03). Tests (`test_aircraft_stages`,
   fake clock): FIFO order preserved under interleaved pushes; successive runway grants spaced
   at least the separation; taxi durations within caps; clean stop with flights queued.
3. **Generation extension** (AC-SDD-05). Tests (extend `test_flight_generator`): many-seed
   property checks — departures still sorted and grid-bound, approach non-negative, scheduled
   on-block at or after the same group's previous gate close, turnaround within bounds;
   `INVALID` above 180 min; dense-horizon capacity behaviour unchanged.
4. **Arrival leg.** `aircraft_runtime` timeline through on-block, gate token (AC-SAD-06/07).
   Tests (`test_aircraft_runtime`, fake clock): one flight produces landing → taxi-in → on-block
   in order with matching ticks; a second same-group flight's on-block waits for the first
   flight's taxi-out entry; alarm failure reports `CLOCK_ERROR` and the thread still joins.
5. **Departure leg and driver wiring** (AC-SAD-03/08, AC-SDD-08). Tests (extend
   `test_simulation`): a full run's CSV shows, per flight, on-block before its passenger events'
   end and taxi-out/takeoff after gate close; passenger deadline assertions from iteration 1
   pass unchanged; injected aircraft failures join all started timelines.
6. **App run and full verification.** `main.c` ordering, fast-clock end-to-end run (the
   `-DREALTIME_TO_SIMULATION_MULTIPLIER=8000` build): exit 0, CSV carries all five aircraft
   events, `tools/metrics.py --csv` accepts the log. Full preset suite (debug, asan, tsan,
   valgrind, helgrind). Log entry in `.agents/LOG_ITERATION_2.md`; handoff note to the
   arrival-passenger track (contract header, stub push).

## 8. Open decisions

- **D1 — Pairing (proposal: paired visit, SRS-AC-01).** §1.3 gives the reasons. The alternative —
  independent arrival and departure legs as drawn, with separate flight records — would need a
  second identifier namespace against telemetry's caps and the arrival-passenger contract, and
  the arrival aircraft would have no departure. Confirm or reverse before step 3.
- **D2 — Gate enforcement (proposal: runtime gate token, AC-SAD-06, on top of generation).**
  Generation alone guarantees scheduled windows; only the token guarantees actual ones under
  queueing drift. Cost is one mutex/cond per group inside the runtime. Confirm.
- **D3 — Parameter values (§4).** Turnaround range, separations, occupancy and taxi means/caps
  are proposals in the §5.2 spirit; the ≤180 min turnaround bound is structural (AC-SDD-05), the
  rest is tuning. Confirm or amend the numbers.
- **D4 — GUI aircraft state (proposal: defer).** CSV only this iteration (AC-SAD-09). The diagram's
  "notifies on change" arrows can later carry aircraft elements without changing module
  boundaries, but the wire protocol and frontend are the GUI work already merged into the base;
  adding element types is that work's coordination, not this track's.
- **D5 — Meaning of T (proposal: unchanged).** `departure_time` stays the scheduled anchor for
  all passenger windows; gate close T-15 is the earliest taxi-out tick; actual takeoff exists
  only as a CSV event. Confirm.
- **D6 — Taxi capacity (proposal: one server per direction, as drawn).** Eight flights per
  six-hour run cannot saturate it; a taxiway-segment model belongs with the deferred taxiway
  graph. Note as a known simplification, revisit only if flight counts grow.

Known limitation to state in the log when step 5 lands: actual on-block/takeoff ticks drift from
scheduled ones under runway/taxi queueing (that drift is the simulation working), and flights
pushed at the same tick enter a FIFO in thread-scheduling order, as with the global generator's
draws (SDD-10).
