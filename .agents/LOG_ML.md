# ML work log

One entry per session, newest first, for the `ml` branch (model training only). It is
separate from `LOG.md` and `LOG_GUI.md` so that branches do not conflict on one file.

---

## 2026-12-06 — Plan

Branch `ml` created from `origin/master` (65b60fb, which already carries the stage modules).
`docs/ml/plan.md` written and agreed in outline with the user.

- **Why these decisions:** passenger lane routing has little room (identical M/M/1 lanes, join
  the shortest line is near optimal). The user picked the three with deadlines, delayed
  consequences and real choice: lane staffing, gate hold, runway ordering.
- **Training environment:** a Python discrete-event surrogate, not the C simulator, because the
  C run is real-time (80x, six simulated hours is about 4.5 minutes). Calibrated against the C
  event log by distribution, not by trajectory; the adopted policies are validated in the C
  simulation later, on the back-end branch.
- **Baselines the learned policies must beat:** Erlang-C staffing, never-hold and threshold
  hold, FCFS / landings-first / earliest-scheduled / exact optimum for the runway.
- **Order:** staffing, gate hold, then runway (it needs an aircraft model that does not exist,
  so its parameters are placeholders).
- **Scope of the branch:** models, format spec, golden vectors, reports. C-side loader and the
  new requirements (lane open/close, hold hook, runway model) are for the back-end branches.
- **Open for the team:** language, cost weights, back-end extensions, surrogate vs fast C
  simulation, floating point at inference, aircraft parameters.
