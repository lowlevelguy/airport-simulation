# AI Smart Airport: Iteration 2 Plan

## 1. Shape

Iteration 2 is the parallel expansion of what iteration 1 deferred (arriving passengers and the
aircraft side). The work splits into two tracks on parallel branches off one integration base:

| Track | Branch | Scope |
| --- | --- | --- |
| Arrival passengers | `iteration-2/arrival-passengers` | Inbound passengers: deplaning, passport control, baggage reclaim, exit. See `arrival-passengers.md`. |
| Aircraft handling | `iteration-2/aircraft` | Departure and arrival aircraft: generation, gate assignment, taxiing, landing and takeoff runways. See `aircraft.md`. |

`iteration-2-integration` branches from `master` (`79e5e46`, iteration 1 merged) with the `gui`
branch merged in (`fbbd84f`): the front end, its tests and assets, with the wire protocol kept at
the back-end version and the front end's stage names aliased onto it. (The integration branch
cannot itself be called `iteration-2` because git refs cannot hold both `iteration-2` and
`iteration-2/aircraft`.) Both tracks branch from it and merge back into it, and it merges to
`master` when both land.

## 2. Contract between the tracks

The tracks meet at one interface, so neither blocks the other:

- The aircraft track publishes one **on-block event** after taxi-in, with flight ID, gate group,
  passenger count, and actual on-block tick. It writes the matching CSV event and queues the
  typed record for the passenger track.
- The passenger track consumes those records and starts deplaning from the actual on-block tick.
  It does not generate a second inbound flight schedule in the integrated application. The
  standalone `--arrivals` option remains available for a synthetic passenger-only scenario.
- The four gates and runways are owned by the aircraft track. Inbound passport lanes remain
  separate from the departure passport lanes in this iteration; baggage availability is modelled
  as a flight-level ready event rather than a staffed belt queue.

## 3. Out of scope

Integrating ML models is iteration 3 (including the real-time scheduling algorithms RM/DM/EDF
and AI-based allocation from the project context). Also out: turnaround servicing detail
(fuelling, cleaning, catering), the taxiway graph, and more than the runways each track plan
declares.

## 4. Verification

Each track carries its own unit tests. The combined debug suite includes a real-clock end-to-end
test that runs aircraft arrivals, consumes their on-block records, and verifies passenger exits.
The standalone arrivals tests also inject on-block records to verify passenger counts, IDs, and
timestamps at the track boundary.

## 5. Integration checklist

- [x] Merge the aircraft and arriving-passenger implementations into this integration branch.
- [x] Carry passenger count in the on-block record so the consumer needs no private schedule
  lookup.
- [x] Run the integrated arrival-passenger flow from the default application path; retain
  `--arrivals` for isolated synthetic runs.
- [x] Verify both injected on-block records and the real aircraft-to-passenger path.
- [x] Run the combined 40-test debug suite and the arrival metrics fixtures.
