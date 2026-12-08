# Iteration 2 track: arrival passengers (`iteration-2/arrival-passengers`)

Inbound passenger flow, from the aircraft door to the landside exit. This track consumes the
aircraft track's on-block event; it does not model aircraft movements.

## Scope

- **Inbound generation:** per arriving flight, N passengers created when the aircraft is
  on-block (with a stub on-block source for this track's own tests until the aircraft track
  publishes real events).
- **Deplaning:** passengers leave the aircraft at its gate into the terminal; modelled as a
  per-flight release rate from the gate (the gate waiting area in reverse).
- **Passport control (inbound):** shared with outbound lanes unless the track plan decides
  otherwise; lanes are the track's main contention point with iteration 1's outbound flow.
- **Baggage reclaim:** a new stage — a belt/carousel resource with its own capacity and
  service profile, where passengers wait for their bag before exiting.
- **Exit:** passengers leaving the system at landside; counted per flight.

## Draft requirements

| ID | Requirement |
| --- | --- |
| SRS-AP-01 | An arriving flight's passengers shall be created on its on-block event and routed through deplaning, passport control and baggage reclaim in order. |
| SRS-AP-02 | Passport control shall be shared with departing passengers unless capacity measurements in this iteration justify separate inbound lanes. |
| SRS-AP-03 | A passenger shall exit the system only after baggage reclaim; per-flight arrived/exited/missed-connection counts shall be recorded. |
| SRS-AP-04 | Arrival stage entry/exit and deadline events shall be recorded in the CSV event log by flight identifier, after the departure events of the same flight if any. |

## Modules (draft)

- `arrival_passenger_generator.[ch]` — creates inbound passengers on the on-block event with
  their deplaning schedule.
- `baggage.[ch]` — the reclaim stage: belt resource, passenger routing while waiting for bags.
- Reuse of `stage.[ch]` lane/router machinery for passport inbound; gate deplaning as a
  per-flight feeder mirroring the departure gate feeder.

## Open decisions

1. Passport: shared lanes (proposal) versus a separate inbound lane set.
2. Baggage model: belt as a single-server stage with a bag-wait draw (proposal for this
   iteration) versus a carousel capacity pool.
3. Connecting passengers (arrive, then depart on another flight) — proposal: out of scope;
   every arriving passenger exits landside.
4. Arrival GUI locations: the wire stages are departure-shaped today; new arrival stages need
   protocol additions coordinated with the gui work now in the base.
