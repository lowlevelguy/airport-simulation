# Iteration 2 work log

Entries that happened on `iteration-2` only. Newest first.

---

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
