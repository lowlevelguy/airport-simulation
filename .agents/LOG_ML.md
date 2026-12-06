# ML work log

One entry per session, newest first, for the `ml` branch (model training only). It is
separate from `LOG.md` and `LOG_GUI.md` so that branches do not conflict on one file.

---

## 2026-12-07 — Plan revised: compare methods, runway parked

Plan rewritten after the user's answers.

- **Runway ordering parked.** It needs an aircraft model and, at iteration 1 volumes (at most four
  active flights over hours), the runway rarely has a queue, so there is nothing to learn without a
  contention scenario. Kept as section 8 of the plan.
- **RL is the right framing**, so the plan compares methods per decision on the same MDP, budget
  and seeds: staffing = policy search vs DQN vs PPO; gate hold = policy search vs tabular
  Q-learning vs dynamic programming (value iteration on a transition table estimated from surrogate
  rollouts; it is the reference for the model-free methods). Five learner seeds per method, equal
  environment-step budget, learning curves reported, simplest model wins a statistical tie.
- **Staffing stages:** check-in group and passport control are the real problems; security is a
  sanity check (capacity 720/h against at most about 144/h, so very few lanes should stay open).
- **Cost unit: the passenger-minute** (proposed, to confirm): waiting 1, open lane 1 per lane-minute,
  missed passenger 60, departure delay 1 per passenger aboard per minute. A hold minute is then
  worth it when about one passenger is expected to arrive during it. The user said the weights
  "seem good" but no numbers had been proposed before, so these are new.
- **Answers recorded:** Python yes; back-end extensions yes, probably iteration 3; surrogate with
  numba (or a fast C version), judged by training time, measured in M1; floating point allowed at
  inference.
- **Confirmed later the same day:** the cost weights above, a maximum gate hold of 10 minutes,
  no cap on training time, and no fast C fallback (numba only; speed measured in M1 and reported).
  Nothing is left open for M1.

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
