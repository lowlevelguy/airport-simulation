# AI Smart Airport: Iteration 2 Plan

## 1. Shape

Iteration 2 is the parallel expansion of what iteration 1 deferred (arriving passengers and the
aircraft side). The work splits into two tracks on parallel branches off one integration base:

| Track | Branch | Scope |
| --- | --- | --- |
| Arrival passengers | `iteration-2/arriving-passengers` | Inbound passengers: deplaning, passport control, baggage reclaim, exit. See `arriving-passengers-plan.md` (the track's own plan, preserved from its branch). |
| Aircraft handling | `iteration-2/aircraft` (merged, PR #6) | Departure and arrival aircraft: generation, gate assignment, taxiing, landing and takeoff runways. See `aircraft.md`. |

`iteration-2-integration` branches from `master` (`79e5e46`, iteration 1 merged) with the `gui`
branch merged in (`fbbd84f`): the front end, its tests and assets, with the wire protocol kept at
the back-end version and the front end's stage names aliased onto it. (The integration branch
cannot itself be called `iteration-2` because git refs cannot hold both `iteration-2` and
`iteration-2/aircraft`.) Both tracks branch from it and merge back into it, and it merges to
`master` when both land.

## 2. Contract between the tracks

The tracks meet at one interface, so neither blocks the other:

- The aircraft track publishes, per arriving flight, an **on-block event** (aircraft parked at
  its gate) with the flight identifier and tick, in the CSV event log and through an internal
  queue/callback the passenger track consumes.
- The arrival-passenger track consumes that event to start deplaning; it does not model the
  aircraft's arrival itself.
- Shared resources are declared upfront: the four gates are owned by the aircraft track (the
  passenger track only reads on-block state), passport lanes are shared between inbound and
  outbound passengers unless a track plan says otherwise, and the runways are owned by the
  aircraft track.

Status at this merge: the arriving-passenger track lands as a standalone `--arrivals` mode
with its own arrival flight/passport models (its branch was based on iteration 1, so it was
cherry-picked onto this base and its 32-bit `tick_t` widening reverted to the shared 16-bit
tick). Unifying it onto the on-block FIFO above and the shared passport lanes is the remaining
integration work before the two flows run in one simulation.

## 3. Out of scope

Integrating ML models is iteration 3 (including the real-time scheduling algorithms RM/DM/EDF
and AI-based allocation from the project context). Also out: turnaround servicing detail
(fuelling, cleaning, catering), the taxiway graph, and more than the runways each track plan
declares.

## 4. Verification

Each track carries its own unit tests and an integration test against the contract above (the
passenger track tests against a stub on-block source until the aircraft track publishes real
ones). `iteration-2-integration` runs the full preset suite (debug, asan, tsan, valgrind, helgrind) at
integration points.
