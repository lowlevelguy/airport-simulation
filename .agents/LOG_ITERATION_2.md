# Iteration 2 work log

Entries that happened on `iteration-2` only. Newest first.

---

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
