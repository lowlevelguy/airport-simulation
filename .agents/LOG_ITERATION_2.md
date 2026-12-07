# Iteration 2 work log

Entries that happened on `iteration-2` only. Newest first.

---

## 2026-12-07 — arriving flow unified into the run; GUI views 6/7 enabled

The arriving-passenger consumer now runs inside `simulation_run`: it pops the aircraft
on-block FIFO, looks each flight up in the generated arrival schedule (the §9 lookup, passed
in rather than via a new accessor), and runs its passengers through release → passport →
bags-ready exit (his passport/passenger engines, anchored to scheduled touchdowns). The
standalone `--arrivals` mode remains as the synthetic path. The consumer is state-driven
(dynamic release insertion initially skipped passengers behind its index — the bug that
stalled the realtime test). The clock now shuts the process down at `UINT16_MAX` ticks
instead of wrapping silently, and the default CTest timeout dropped to 30 s (240 s override
kept for the realtime test, which still crosses the tick limit during its post-run receive
wait — deferred). Arriving passengers are on the wire (DEPLANE stage, shared passport lanes,
`ARRIVALS` capability); the frontend enables tabs 6/7 by capability and draws the airfield
and arrivals views. Merged `origin/gui`'s shared-constants work in first (single stage enum
with frontend aliases).

## 2026-12-07 — aircraft planned durations on the wire (draw-before-wait split)

`lane_serve_capped` split into `lane_draw_duration` + `lane_wait_service` (passenger servers
keep the fused form through `lane_serve`), so taxi/runway servers draw first, report the phase
with its planned duration, then wait it. The duration rides in the aircraft element's spare
fourth byte as a code of 16 ticks each (0 = unknown): service phases (`LANDING`, `TAXI_IN`
service, `PUSHBACK`, `TAXI_OUT`, `TAKEOFF`) are timed; queueing phases (`APPROACH`, `HOLD`)
and dwells stay stepped because their waits are not knowable at phase entry — note `TAXI_IN`
now starts at taxi service start, the queue wait remaining clamped at the runway exit.
Telemetry quantizes and remembers codes for snapshots; the frontend store keeps code + phase
start tick per aircraft record. Nothing in the backend needs the early draw — it exists only
for honest frontend interpolation. App run and presets re-verified after the split (below).

## 2026-12-07 — arrival aircraft are removed at gate entry

Correction on review: an arrival aircraft no longer stays `AT_STAND` after on-block. Like a
boarded passenger leaving the terminal, it leaves the system the moment it enters the gate
(the taxi-in server reports `REMOVED` right after publishing on-block, and telemetry forgets
the arrival entry so snapshots omit it). The draw-before-wait restructure stays deferred:
nothing in the backend needs durations drawn before phase entry; that ordering would exist
only for the frontend's interpolated motion, whose designed fallback is stepped mode.

## 2026-12-07 — aircraft wire protocol tier 1 (phases, capability, pushback split)

D2's deferral is superseded: aircraft phases now go on the wire (`docs/iteration-2/aircraft.md`
§10 has the backend-state → phase → frontend mapping). One new element
`GUI_ELEMENT_AIRCRAFT_MOVED` plus a snapshot-first `GUI_ELEMENT_CAPABILITY` bit; telemetry
remembers phases (flight slots + an 8-entry arrival table) so snapshots reconstruct them, and
the snapshot cap/packet buffer grew 248 → 261 elements. Taxi-out gained a real pushback
segment (mean 2 min; taxi segment renormalised to 8 min so the total stays at the sourced
10 min mean), which also made `lane_serve_capped` take an explicit mean. The frontend store
keeps separate aircraft records (16) and the capability flag; no rendering yet, and no planned
durations — stepped mode is the frontend's designed fallback, since durations are drawn after
phase entry and a 4-byte element cannot carry id + phase + duration honestly. Verification:
34/34 debug, affected telemetry/protocol/store/simulation/aircraft tests clean on asan, tsan,
valgrind and helgrind, and the 8000× app run still exits 0 with 8/8/8/8/8 aircraft CSV events
and no log errors.

## 2026-12-07 — aircraft track step 6: app run and full preset verification

Fast-clock (8000×) app run exits 0; the CSV carries all five aircraft event types at the
expected counts (8 each at the defaults), landing→taxi-in→on-block tick order per arrival and
taxi-out→takeoff per departure, taxi-out at T (off-block) after gate close, and
`tools/metrics.py --csv` exits 0. One observation: with coincident late departures the
single taxi-out server backlogged past the 16-bit tick wrap (65536) during drain — CSV row
order stays correct, timestamps wrap, the pre-existing SAD-06 window limitation. Full preset
suite passes 34/34 on debug, asan, tsan and valgrind (memcheck); helgrind initially flagged a
race in `test_simulation`'s own flag resets (now under the fake-clock mutex) and
`test_realtime_gui` sat at 59 s against its 60 s timeout under Helgrind (now 240 s for that
target) — after both fixes helgrind is 34/34 clean too. Handoff to the arrival-passenger
track is §9 of `docs/iteration-2/aircraft.md`; the one integration-time gap flagged there is
a flight-id → arrival-record lookup for the generated passenger count.

## 2026-12-07 — aircraft implementation steps 1–4 landed

Step 1: on-block FIFO contract in `src/backend/aircraft.[ch]` plus the five aircraft event-log
types. Step 2: `taxi.[ch]`/`runway.[ch]` under `src/backend/stages/`, on an adapted shared
`stage.[ch]` (generalised `stage_init_lanes`, flight-token lane API sharing the take core,
`lane_serve_capped`); per-direction init/deinit because drain order crosses the two modules.
Step 3: independent arrival generation in `flight_generator` (IDs from offset 128, landing
ticks at least the 100 s separation apart). Step 4: both feeder threads in `simulation.c`
(arrivals at landing ticks, departures at T off-block), joined on every return path via
`simulation_fail`; `main.c` and `test_realtime_gui` initialise/drain the aircraft stages.
`test_simulation` harness adaptations: feeders pass through the pthread-create wrapper
uncounted (per-flight create pattern and failure indices unchanged), a frozen tick view for
the tracked feeder and for the armed driver-alarm failure, and the driver-deadline tick
comparison dropped (feeder deadline jumps make the shared fake tick meaningless at timeline
creation; finished-before-created row ordering still asserted). The fake clock wraps during a
full run, so tick-order assertions use CSV row order; taxi-out-at-T timing is for the real
clock (step 6). Verification so far: warning-free debug 34/34, `test_simulation` 50/50 repeat
runs, TSan clean on simulation/aircraft/realtime tests. Step 6 app run, full preset suite and
handoff note completed afterwards (see the entry above).

## 2026-12-07 — aircraft plan decisions D2–D5 resolved

Review confirmed D2 (GUI aircraft state deferred; CSV only). For D3, "registered departure
time" was checked against aviation usage: the scheduled departure time is the scheduled
off-block time — when the flight is scheduled to depart from its stand, i.e. pushback start,
not takeoff (EU performance-scheme definition of scheduled time of departure (off-block);
AOBT likewise). So T is the off-block tick: taxi-out starts at T, gate close (T-15) precedes
it, passenger anchors are unchanged, and EUROCONTROL's AOBT-based taxi-out mean aligns with
the stage. Departure pacing therefore moved from the flight timeline (which would have pushed
at gate close and had to change group-reuse joins) to a second feeder thread in the driver;
`flight_runtime` stays untouched. D4 and D5 were delegated: §4 values stand (exponential
shapes/caps, unimpeded taxi-out, one Medium wake category, arrivals mirroring 8-per-6h) and
taxi stays one server per direction at the default load. No open decisions remain in
`docs/iteration-2/aircraft.md`.

## 2026-12-07 — aircraft plan revised: independent paths, sourced parameters

Review reversed the pairing proposal (former D1): arrival and departure aircraft are independent
paths as drawn, so turnaround, gate occupancy and the gate token are gone. The revised plan
paces arrivals with one feeder thread in the driver, hands departures to taxi-out from the
existing flight timeline at gate close, and needs no aircraft runtime module. Parameter values
were researched instead of guessed: landing separation 100 s (~36 landings/h), takeoff
separation 120 s (ICAO Doc 4444 departure wake floor), landing ROT mean 55 s and takeoff ROT
mean 90 s (published AIP standards; measured means 52.4 s / 95.4 s), taxi-in mean 6.2 min and
taxi-out mean 10 min unimpeded (EUROCONTROL CODA 2019 ECAC means 6.2 / 13.4 min, the latter
including ~4.2 min of runway queueing that this simulation models separately). Arrival flights
are separate `flight_t` records (IDs from offset 128, gate groups rotated) with scheduled
landing ticks at least the landing separation apart. `docs/iteration-2/aircraft.md` rewritten.

## 2026-12-07 — aircraft track plan elaborated from the global architecture diagram

Read the global architecture diagram (Backend page) visually and rewrote
`docs/iteration-2/aircraft.md` from the 45-line draft into a full plan in the iteration-1 format
(SRS-AC-01..10, AC-SAD/AC-SDD decisions, parameter proposals, six-step work breakdown, open
decisions D1–D6). The diagram draws no aircraft entity, pairing, turnaround or gate box: each
aircraft path is Flight generator → Taxi/Runway (departure) or → Runway/Taxi (arrival), coupled
to the passenger side only by two sequential-order arrows (Boarding Gates → departure Taxi;
arrival Taxi → passenger generator). The plan therefore proposes: `flight_t` itself is the token
through new single-server `taxi`/`runway` modules (the passenger stage lanes are passenger-typed
and not reusable); one aircraft timeline thread per flight started by the driver; turnaround
capped at 180 min so the existing lane-group assignment already proves scheduled gate windows
clash-free; a per-group gate token making that a runtime guarantee; on-block published through a
static FIFO (`aircraft.h`) frozen here for the arrival-passenger track; aircraft events to the
CSV log only, GUI wire deferred. Decisions D1–D6 await confirmation; no code written yet.

## 2026-12-07 — iteration opened, split into two tracks on a gui-updated base

Opened `iteration-2-integration` from `master` (`79e5e46`, iteration 1 merged) and merged the
`gui` branch into it (`fbbd84f`), so the base carries the front end, its tests and assets.
Conflicts were
resolved in favour of the back-end side: the wire protocol and the random module stay the
iteration-1 versions (the gui front end's stage names are aliased onto `gui_protocol.h`'s
stages, and its duplicate protocol test target was renamed `test_frontend_protocol`).

Iteration 2 is two parallel tracks, not one sequential slice:

- `iteration-2/arrival-passengers` — inbound passengers (deplaning, passport, baggage, exit).
- `iteration-2/aircraft` — departure and arrival aircraft (generation, gates, taxiing, runways).

The tracks meet at the aircraft track's on-block event, which the passenger track consumes.
Integrating ML models (RM/DM/EDF scheduling and AI allocation) is iteration 3 and out of scope
here. Plans: `docs/iteration-2/plan.md`, `arrival-passengers.md`, `aircraft.md`.

Verification of the merged base: warning-free debug build, 32/32 tests (22 back-end + 10
front-end) passing.
