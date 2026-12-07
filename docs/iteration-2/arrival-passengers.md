# Iteration 2 track: arrival passengers (`iteration-2/arrival-passengers`)

Inbound passenger flow, from the aircraft door to the landside exit. This track consumes the
aircraft track's on-block event; it does not model aircraft movements.

## Scope

- **Inbound generation:** per arriving flight, the aircraft's on-block record supplies the
  flight ID, gate group, passenger count, and release-time origin. The integrated application
  uses the aircraft's actual on-block tick; unit tests may inject records directly.
- **Deplaning:** passengers leave the aircraft at its gate into the terminal; modelled as a
  per-flight release rate from the gate (the gate waiting area in reverse).
- **Passport control (inbound):** separate, configurable bounded lanes for this iteration. The
  departure passport queues are a distinct resource.
- **Baggage reclaim:** a flight-level bags-ready event gates exit after terminal processing; a
  staffed belt/carousel is deferred.
- **Exit:** passengers leaving the system at landside; counted per flight.

## Draft requirements

| ID | Requirement |
| --- | --- |
| SRS-AP-01 | An arriving flight's passengers shall be created from its on-block event and routed through deplaning, inbound passport control when international, and bags-ready gating. |
| SRS-AP-02 | Inbound passport control shall use its own bounded lanes, independently configurable from departure passport control. |
| SRS-AP-03 | A passenger shall exit only after required passport processing and the flight's bags-ready event; generated, exited, and unfinished counts shall balance per flight. |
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
