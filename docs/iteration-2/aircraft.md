# Iteration 2 track: aircraft handling (`iteration-2/aircraft`)

Departure and arrival aircraft. This track owns every aircraft movement and the gates and
runways they contend for.

## Scope

- **Aircraft generation** replacing the mock departure draw: each flight gets an aircraft with
  an arrival leg, a gate, a turnaround dwell and a departure leg, generated so gate windows
  never overlap and both runways stay feasible in the horizon.
- **Arrival leg:** approach spawn → landing runway queue → taxi-in → on-block at the gate.
  Publishes the on-block event the arrival-passenger track consumes.
- **Departure leg:** in-gate dwell (turnaround) → doors close → pushback → taxi-out → takeoff
  runway queue → takeoff.
- **Resources:** four gates (the existing lane groups), one landing runway and one takeoff
  runway, each FIFO with a minimum separation interval. Taxiing is a drawn duration per leg in
  this phase; the taxiway graph is deferred.

## Draft requirements

| ID | Requirement |
| --- | --- |
| SRS-AC-01 | Each flight shall be paired with one aircraft; an aircraft may serve one arrival leg and the following departure leg at the same gate. |
| SRS-AC-02 | No two aircraft shall occupy one gate at once; gate windows are generated clash-free. |
| SRS-AC-03 | Landing and takeoff shall each use a single FIFO runway queue with a fixed minimum separation; a delayed aircraft queues rather than violating separation. |
| SRS-AC-04 | After gate close, pushback/taxi/runway delay shall not move passenger deadlines anchored to the scheduled departure. |
| SRS-AC-05 | In-gate (on-block), pushback, taxi and takeoff transitions shall be recorded in the CSV event log by flight identifier. |

## Modules (draft)

- `aircraft.[ch]` — record: identifiers, flight(s), gate, state, and the leg timeline ticks.
- `aircraft_generator.[ch]` — feasible schedule generation (gate clash-freedom, runway demand).
- `aircraft_runtime.[ch]` — one timeline thread per aircraft, mirroring `flight_runtime`.
- `runway.[ch]` — FIFO single-server queue with separation, one instance per runway direction.
- `flight_generator` keeps registrations and lane groups, now fed departures from the aircraft
  schedule instead of drawing them.

## Open decisions

1. Meaning of T: keep `departure_time` as scheduled off-block; actual takeoff recorded
   separately (proposal from the iteration-2 draft, unchanged).
2. Arrival-to-departure pairing: same tail turns around at one gate (proposal) versus
   independent legs.
3. Runway separation values for landing and takeoff (proposal: 90 simulated seconds each).
4. Whether the GUI protocol carries aircraft state in this phase (proposal: defer with the GUI).
