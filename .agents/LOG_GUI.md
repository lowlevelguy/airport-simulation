# GUI work log

One entry per session, newest first, for the GUI subsystem (the front end and the
back end's telemetry thread). It is separate from `LOG.md` so that the `gui` branch and
the iteration branches do not conflict on the same file. Each entry records what
changed and the reasoning behind decisions that are not obvious from the files.

---

## 2026-12-02 — GUI plan: first version, protocol decisions

Added `docs/gui/plan.md`, the first commits on the `gui` branch. Nothing but
documentation changed; there is no GUI code yet. The branch starts from `master` and
only picks up changes by merging `master` in, so unreviewed work on `iteration-1` is
not inherited. Anything the GUI needs from the back end (the observation interface)
lands on `master` first.

Scope: the plan covers two components joined by a UNIX domain socket: the front end
and the **telemetry thread**, the back-end thread that observes the simulation and
talks to the front end. The name is provisional.

Decisions taken, with the reasoning:

- **Strictly binary protocol**: fixed header (magic, type, payload length), fixed-width
  little-endian integers, explicit layouts, one shared header included by both sides so
  a mismatch fails at compile time.
- **Push, no subscriptions**: stages last a fraction of a second of real time at 80x
  (security 0.25 s, boarding 0.125 s), so polling can miss moves. The front end models
  the whole airport and every view is a projection of that model; the state is small
  enough (at most 240 passengers) that filtering would buy nothing.
- **Overwriting ring buffer** between the simulation threads and the telemetry thread,
  so the simulation never blocks on the GUI and the GUI never shows stale state after a
  stall. The consumer detects overwrites from sequence numbers.
- **One full-state message** serves as connect snapshot, resync after overflow and
  periodic drift correction. The heartbeat comes from the telemetry thread's own timer
  and carries the tick, so a hung back end (no heartbeat) can be told from a stalled
  clock (frozen tick).
- **Views**: a global map plus one interior view per stage, with a persistent HUD, using
  a building-based multi-location management game (Game Dev Tycoon) as a structural
  reference. The global view carries status indicators so that nothing important is
  hidden while another view is open.

Deliberately left open: the delay or animation for inter-stage transitions, how
passengers cross between views, the message and event list, the ring and period
values, the screen layout and the graphics library. Raylib is only the leading
candidate; the plan is written so that it does not depend on it.

Verification: documentation only. The plan was checked against the iteration 1 plan
for the numbers it quotes (4 flights, N up to 60, stage lane counts and service times,
80x speed).
