# ML work log

One entry per session, newest first, for the `ml` branch (model training only). It is
separate from `LOG.md` and `LOG_GUI.md` so that branches do not conflict on one file.

---

## 2026-12-08 — Staffing corrected to check-in allocation; aircraft model set up

The staffing decision as first implemented was the wrong problem (plan sections 4.1, 10.8): the
airport's 12 check-in lanes are a fixed pool allocated dynamically among the active flights
(SDD-04), a flight may hold more than 3 lanes, and holding lanes back was never the decision.
Passport-control and security staffing are dropped as decisions (all lanes always open), and the
lane-minute cost term is removed from the cost unit. The earlier Kaggle staffing sweep (and the
M1 staffing report) are superseded; gate hold is unaffected and its numbers reproduce exactly.

- **Surrogate:** check-in lanes are pool lanes with a flight assignment (`l_flight` in core.py);
  `set_allocation` closes surplus lanes (they drain, then return to the pool) and assigns free
  ones, minimum 1 per flight in its window. A flight opening check-in still gets the default 3
  lanes, so a no-policy episode is unchanged. No `W_LANE` anywhere; lane-minutes still reported.
- **Decision surface:** one whole-scenario allocation env (action = per-slot priority levels
  0..2, one shared `allocate()` mapping levels/weights to counts for every method), allocation
  baselines (StaticThree = current behaviour, EarliestClose, LongestQueue, RequiredRate), CEM
  over a per-flight scoring rule, DQN/PPO unchanged in shape. `StageStaffingEnv`, Threshold and
  Erlang-C are deleted, with their tests. Training/launcher now run checkin allocation only
  (15 runs) plus gate hold (15).
- **First numbers under the corrected model** (validation, nominal): StaticThree 2712,
  RequiredRate 1125, LongestQueue 1528, EarliestClose 1995 passenger-minutes/scenario; heavy:
  RequiredRate 4285 vs static 7051 (quick 20-seed run). The static split wastes the pool whenever
  fewer than four flights are active. Full report regenerated: `docs/ml/results/m1-baselines.*`.
- **Aircraft setup** (`ml/sim/aircraft.py`): the finalised iteration-2 parameters (separations
  100/120 s, ROT means 55/90 s, taxi-in 6.2 min, pushback 2 min + taxi-out 8 min, exponential
  caps as in aircraft.md section 4) and arrival schedule generation (8 per 6 h, separation-
  respecting, gate groups rotated), with tests. Plan section 8 rewritten: the runway-ordering
  env still needs a bank/contention scenario before it can learn anything.

Verification: 73 unit tests pass locally (`~/.venvs/airport-ml`, Python 3.12); baselines and
speed reports regenerated; one short CEM allocation run completes and writes result.json.
SB3 training paths are not re-run locally (no torch here); they keep the previous structure on
the new env. The allocation rerun on Kaggle is still to do.

## 2026-12-07 — M1: surrogate, environments, baselines, speed, calibration; training launched

Milestone M1 implemented under `ml/` (layout of plan section 9); 46 unit tests pass. Results in
`docs/ml/results/` (baselines, speed, calibration self-test). Then the M2/M3 training runs were
launched (`python -m ml.train.launch`: 60 runs, default hyperparameters, one trial each).

**The surrogate follows the C stage code where it is more specific than the plan:**
- Routing: the lane with the fewest passengers *queued* (the one in service is not counted),
  ties to the lowest lane (`router_policy_least_populated_lane()`). A second passenger therefore
  joins a busy lane 0 while lane 1 is idle. Kept, because calibration needs the C behaviour; it is
  worth fixing on the back end (counting the passenger in service).
- Service times: exponential, capped at 5 means (`random_exp()`), rounded up to 500 ms ticks,
  at least one tick (`SIMULATION_MS_TO_TICKS`).
- Check-in: a passenger still queued at T-60 is sent away when its server next takes it (it
  waits until then); one in service finishes. The boarding lane is the same at the gate close.
- Gate feeder (SDD-05/07): the waiting area is shuffled at T-50; pulls are a Poisson process at
  4 N/h before T-40 and 0.8 N/h after, the rate chosen when the gap is drawn; at the gate close
  the feeder makes one last pull (its wake-up is clamped to the close). Pulled passengers queue
  in the boarding lane until T-40.
- **Discrepancy found:** `src/backend/stages/gate.h` sets `STAGE_GATE_MEAN_SERVICE_SECONDS` to
  600 s (10 minutes per passenger); the plan says 10 s. The surrogate uses the plan's 10 s. With
  600 s almost nobody would board. For the back-end team.

**Decisions taken in M1:**
- **Common random numbers.** Every random draw is made per seed before the run and attached to a
  passenger (arrival, the four service times, a shuffle key) or a flight (pull times), so two
  policies on the same seed see the same passengers. Distributions are those of the C model; the
  C simulator's single global stream (SDD-10) makes trajectories differ, which is why
  calibration compares distributions.
- **Scenario kinds:** nominal (N 30-60, a departure every 20-70 min over 6 h), heavy (N = 60,
  every 10-30 min, so four flights are active nearly always), light (N 30-45, every 60-120 min),
  robust (nominal with service 20 % slower; same seeds, so paired with nominal). The four-active
  rule (SDD-04) includes the maximum hold: a flight opens check-in only after the flight four
  places earlier has closed its gate at T-5 at the latest.
- **Staffing semantics:** a unit (a flight's check-in group, passport, security) has an open
  count k in 1..c set every minute; lanes 0..k-1 take passengers, the others serve what they hold
  and close when empty. A lane costs while open or draining. Check-in lanes are open only in their
  flight's window. Boarding lanes are not staffed and not counted as lane cost.
- **Decision costs** (environment rewards): check-in = its waiting + lane-minutes + 60 per
  check-in miss; passport and security = the stage's waiting + lane-minutes + 60 per passenger
  still in passport control or security when its gate closes; gate = 60 per checked-in passenger
  who misses + minutes held x passengers aboard. All components are reported separately.
- **Environments:** check-in groups do not interact, so a check-in episode is one flight alone
  (120 decisions); passport and security episodes are whole scenarios (about 500 decisions); a
  gate episode is one target flight in a whole scenario, the others closing on time.
- **Performance:** the state is a numba jitclass. A named tuple of arrays was 15 times slower
  (numba counts references of every array on every call); a jitclass cannot be cached on disk, so
  each process compiles for about 20 s. An episode takes 1.5 ms (plan estimate: well under 10).
- **Baselines** are tuned on the nominal validation seeds (grids in `ml/policies/baselines.py`).
  Erlang-C forecasts the arrival rate (check-in: the generation profile over the next 10 min;
  passport and security: the busy servers of the stage before, times their service rate) and adds
  the rate that clears the present queue within a horizon. Test seeds are not used in M1.
- **Gate coarse state** for Q-learning and dynamic programming: passengers before the gate
  (passport + security) **and** passengers at the gate (waiting area + boarding queue), bucketed,
  plus the minutes held. The second count is an addition to the plan: in this model the feeder
  strands passengers in the waiting area.
- **Event log format** proposed in `docs/ml/event-log.md` (SDD-14 names columns but no event
  vocabulary); the surrogate writes it and the calibration reads it. Calibration passes a
  statistic within the plan's tolerance or within two standard errors of the C runs' mean.

**What M1 shows** (numbers in `docs/ml/results/m1-baselines.md`):
- Staffing has large room. Against every lane open, the best tuned baseline cuts check-in by
  11 % (Threshold(0.75, 0.5), -624 passenger-minutes per scenario), passport control by 39 %
  (the same threshold, -1422) and security by 73 % (Erlang-C, -1483: one or two lanes, as the
  sanity check expects).
- Gate hold has little room under the C feeder model: nominal gate misses are passengers left in
  the waiting area by the feeder (none are still in passport or security at the close), and a
  held minute costs one passenger-minute per passenger aboard while the feeder moves only
  0.8 N per hour. The best gate baseline, holding while 12 or more passengers are still to board,
  is within noise of closing on time (-2.4 passenger-minutes per scenario on nominal, 95 % interval
  -6.4 to +1.5); any fixed hold is much worse.

**Independent check of M1** (a separate agent, which reproduced the M1 numbers exactly). Fixed:
- A gate held to the maximum closed at the instant the flight four places later opened check-in,
  and the activation was processed first: two flights shared a check-in group and gate (200 of
  200 heavy scenarios under FixedHold(10)), check-in misses depended on the gate policy and gate
  evaluations favoured long holds. Activation now goes last at equal times, a fifth active flight
  raises instead of taking group 0, and two tests check the invariants (no two overlapping flights
  share a group; check-in misses do not depend on the gate policy). Staffing evaluations, with
  gates on time, are unchanged; the gate runs' curves and final numbers were affected, so all
  gate training runs are repeated.
- The old "at most four flights hold a group" test could not fail (four slots); replaced.
- The check-in environment's drain after T-60 used the nominal service cap; in the robust kind
  a service in progress could outlast it. It now uses the drawn scenario's model.
- Calibration named a passenger by its number alone; C numbers passengers per flight, so it now
  uses flight and number. The event-log page says so, and that the gate's `SERVICE_START` is
  logged when boarding service begins.
- Several tuned baselines sat on the edge of their grids (check-in Threshold(1, 0.5) and
  ErlangC(10, 0.4, 5)); just outside, check-in reached 5070 against 5371. The grids were
  widened and the baselines regenerated, so M2 is not credited with gains a baseline already has:
  the best check-in baseline went from 5371 to 5055, passport from 2320 to 2243. The best
  thresholds are now inside the grid. Erlang-C's optima still sit at an edge (waiting probability
  0.9-0.95, or a 1-minute target): with the C router a passenger may queue behind a busy lane
  while another is idle, so the M/M/k model is mis-specified and the tuned rule drifts to "the
  fewest lanes that keep up". It is not the best family on check-in or passport, and on security
  it is within 4 passenger-minutes of the threshold, so the grid was not widened further.
  With every lane open and gates on time the costs are unchanged by the fixes (5679.3, 3664.6,
  2036.9, 766.8), as expected.

Known and kept, for later milestones:
- Lanes have no capacity in the surrogate; in C a lane holds 60 and a full lane blocks the server
  before it. Tuned policies keep queues under 10, but exploration with one passport lane queues
  near 300. To decide before M4 compares with C.
- Calibration judges per-stage mean waits and overall miss fractions, not per-flight counts or
  distributions; with few C logs its noise allowance is wide (about ±2.7 min on the check-in
  wait from one log). Report the smallest detectable difference when the C logs come.
- The total cost includes the boarding-queue wait from T-50 to T-40, which no decision changes.
- The C tick counter is a `uint16_t` (wraps after about 546 simulated minutes); the scenarios end
  near 535 minutes. A back-end concern if the day gets longer.
- Gate hold is worth little in this model: with hindsight the best fixed hold per flight saves
  about 98 passenger-minutes per scenario, and 263 of 325 flights are best closed on time. Expect
  M3 methods to differ within noise unless many seeds are used.

**First training runs** (default hyperparameters, one trial each, five learner seeds per method;
all 60 runs succeeded in about two hours on 9 workers; outputs in `ml/runs/`, not committed).
The gate runs were repeated after the gate fix above. Mean decision cost of the five learner
seeds on the 200 validation seeds (passenger-minutes per scenario), the seeds the baselines were
tuned on, so this is a progress check, not the M2/M3 result (those are on the test seeds):

| Decision | Current | Best baseline | CEM (linear) | DQN | PPO | DP | Q-learning |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Check-in | 5679.3 | 5055.3 | 5559.7 ± 245.1 | 5869.6 ± 608.9 | **5036.9 ± 12.6** | | |
| Passport | 3664.6 | 2242.7 | **2163.9 ± 13.0** | 2586.8 ± 112.8 | 2334.2 ± 43.8 | | |
| Security | 2036.9 | 554.1 | 556.0 ± 0.2 | 555.1 ± 0.4 | 555.8 ± 0.3 | | |
| Gate hold | 766.8 | 764.5 | **766.8 ± 0.0** | | | 772.0 ± 0.9 | 770.9 ± 1.4 |

(± is the standard deviation across learner seeds; the gate's CEM is the linear-gate search.)

- Passport: the linear policy found by CEM beats the tuned threshold by about 79 (3.5 %), with
  little spread across seeds, in a minute of training. PPO is behind the threshold, DQN well
  behind.
- Check-in: PPO matches the best baseline (-18, within what the test-seed comparison must
  settle); CEM and DQN are worse and DQN varies widely between seeds.
- Security: every method lands on the baseline's one-or-two-lane rule, as the sanity check
  expects.
- Gate hold: the search converges to never holding; dynamic programming and Q-learning hold a
  little and lose 4-5 passenger-minutes. Consistent with the M1 finding that holding is worth
  little in this model.
- DQN at default settings is the weakest staffing method and the slowest (40 min a run); it is
  the first candidate for the hyperparameter trials of plan section 5 before the M2 report.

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
