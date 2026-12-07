"""Gymnasium environments of the two decisions (plan section 4), on the surrogate.

The reward of a step is minus the cost the decision is judged on, incurred since the previous
step, in passenger-minutes (plan section 3), so an episode's return is minus its decision cost:

  CheckinStaffingEnv    one flight's check-in group, a decision a minute from T-180 to T-61:
                        open lanes 1..3. Cost: waiting in its queues, its staffed lane-minutes,
                        60 per passenger missing check-in. Check-in groups do not interact
                        (one flight's lanes and passengers), so an episode is one flight alone.
  StageStaffingEnv      passport control or security in a whole scenario, a decision a minute:
                        open lanes 1..c. Cost: waiting in the stage, its staffed lane-minutes, 60
                        per passenger still before the gate (passport or security) when its gate
                        closes. The other stages keep all lanes open; gates close on time.
  GateHoldEnv           one flight's gate in a whole scenario, from T-15: hold one more minute
                        (1) or close (0), up to the maximum hold. Cost: 60 per checked-in
                        passenger who misses the flight, plus the minutes held times the
                        passengers aboard. The other flights close on time (gates do not
                        interact: holding one never changes another's passengers).

Observations are the features of ml.sim.features divided by their scales. reset() draws the
scenario seed from the given seed list with the environment's generator; options={"scenario_seed":
s} fixes it (evaluation).
"""

import math

import gymnasium as gym
import numpy as np
from gymnasium import spaces

from . import core
from .airport import Airport
from .features import SCALES
from .params import (LANE_BOARDING0, PASSPORT_LANES, SECURITY_LANES, UNIT_PASSPORT, UNIT_SECURITY,
                     W_DELAY, W_LANE, W_MISS, W_WAIT, ModelParams)
from .scenario import departures, make
from .seeds import TRAIN


class _Env(gym.Env):
    metadata = {"render_modes": []}

    def __init__(self, decision: str, kind: str, seeds, model: ModelParams, n_actions: int,
                 n_features: int):
        super().__init__()
        self.decision = decision
        self.kind = kind
        self.seeds = np.asarray(list(seeds), dtype=np.int64)
        self.model = model
        self.scale = SCALES[decision]
        self.action_space = spaces.Discrete(n_actions)
        self.observation_space = spaces.Box(low=0.0, high=1.0e4, shape=(n_features,),
                                            dtype=np.float32)
        self.airport = None

    def _scenario_seed(self, options) -> int:
        if options and "scenario_seed" in options:
            return int(options["scenario_seed"])
        return int(self.seeds[self.np_random.integers(len(self.seeds))])

    def _obs(self, raw: np.ndarray) -> np.ndarray:
        return (raw / self.scale).astype(np.float32)


class CheckinStaffingEnv(_Env):
    def __init__(self, kind: str = "nominal", seeds=TRAIN, model: ModelParams = ModelParams()):
        super().__init__("checkin", kind, seeds, model, 3, 9)

    def reset(self, *, seed=None, options=None):
        super().reset(seed=seed)
        s = self._scenario_seed(options)
        _, n = departures(s, self.kind, self.model)
        j = int(self.np_random.integers(len(n)))
        scen = make(s, self.kind, self.model, flights=([180], [int(n[j])]))
        self.airport = Airport(scen, model=self.model)
        self.close_t = float(scen.f_T[0] - self.model.checkin_close)
        self.t = 0.0
        self.airport.run_until(self.t)
        self.prev = self._cost()
        return self._obs(self.airport.obs_checkin(0)), {"scenario_seed": s}

    def _cost(self) -> float:
        wait, lanes = self.airport.unit_minutes(0)
        missed = int(self.airport.s.si[core.SI_MISS_CI])
        return W_WAIT * wait + W_LANE * lanes + W_MISS * missed

    def step(self, action):
        self.airport.set_open(0, int(action) + 1)
        self.t += self.model.decision_s
        terminated = self.t >= self.close_t
        if terminated:
            # Drain: a service in progress at the close lasts at most cap_mult mean services
            # of the model the scenario was drawn from (slower in the robust kind)
            drawn = self.airport.scenario.params
            self.airport.run_until(self.close_t + drawn.cap_mult * drawn.mean_service[0]
                                   + 60.0)
        else:
            self.airport.run_until(self.t)
        cost = self._cost()
        reward = -(cost - self.prev)
        self.prev = cost
        return self._obs(self.airport.obs_checkin(0)), reward, terminated, False, {}


class StageStaffingEnv(_Env):
    def __init__(self, stage: str = "passport", kind: str = "nominal", seeds=TRAIN,
                 model: ModelParams = ModelParams()):
        lanes = {"passport": PASSPORT_LANES, "security": SECURITY_LANES}[stage]
        super().__init__(stage, kind, seeds, model, lanes, 9)
        self.unit = {"passport": UNIT_PASSPORT, "security": UNIT_SECURITY}[stage]

    def reset(self, *, seed=None, options=None):
        super().reset(seed=seed)
        s = self._scenario_seed(options)
        self.airport = Airport(make(s, self.kind, self.model), model=self.model)
        self.t = 0.0
        self.airport.run_until(self.t)
        self.prev = self._cost()
        return self._obs(self.airport.obs_stage(self.unit)), {"scenario_seed": s}

    def _cost(self) -> float:
        wait, lanes = self.airport.unit_minutes(self.unit)
        upstream = int(self.airport.s.si[core.SI_MISS_UP])
        return W_WAIT * wait + W_LANE * lanes + W_MISS * upstream

    def step(self, action):
        self.airport.set_open(self.unit, int(action) + 1)
        self.t += self.model.decision_s
        terminated = self.airport.run_until(self.t) == core.RUN_DONE
        cost = self._cost()
        reward = -(cost - self.prev)
        self.prev = cost
        return self._obs(self.airport.obs_stage(self.unit)), reward, terminated, False, {}


class GateHoldEnv(_Env):
    def __init__(self, kind: str = "nominal", seeds=TRAIN, model: ModelParams = ModelParams()):
        super().__init__("gate", kind, seeds, model, 2, 10)

    def reset(self, *, seed=None, options=None):
        super().reset(seed=seed)
        s = self._scenario_seed(options)
        scen = make(s, self.kind, self.model)
        self.airport = Airport(scen, gate_external=True, model=self.model)
        if options and "flight" in options:
            self.target = int(options["flight"])
        else:
            self.target = int(self.np_random.integers(scen.flights))
        self.accrued = 0.0
        self._advance(math.inf)
        return self._obs(self.airport.obs_gate(self.target)), {"scenario_seed": s,
                                                               "flight": self.target}

    def _advance(self, t_stop: float) -> None:
        """Runs to the target's next decision or to @p t_stop; other flights close on time."""
        a = self.airport
        while True:
            status = a.run_until(t_stop)
            if status == core.RUN_GATE_DECISION:
                if a.pending_flight == self.target:
                    return
                a.close(a.pending_flight)
                continue
            return

    def _closed(self) -> bool:
        return self.airport.s.f_phase[self.target] == core.FP_CLOSED

    def _aboard_now(self) -> int:
        s = self.airport.s
        f = self.target
        lane = LANE_BOARDING0 + s.f_group[f]
        busy = s.l_busy[lane]
        return int(s.f_cnt[f, core.FC_BOARDED]) + int(busy >= 0 and s.p_flight[busy] == f)

    def _final_cost(self) -> float:
        cnt = self.airport.s.f_cnt[self.target]
        return (W_MISS * float(cnt[core.FC_MISSED_FINAL])
                + W_DELAY * float(cnt[core.FC_HOLD] * cnt[core.FC_ABOARD]))

    def step(self, action):
        a = self.airport
        f = self.target
        if int(action) == 1:
            a.hold(f)
            self._advance(a.now + 60.0)     # its next due time; at the maximum hold it closes
        else:
            a.close(f)
        if self._closed():
            cost = self._final_cost()
            terminated = True
        else:
            cost = W_DELAY * float(a.s.f_cnt[f, core.FC_HOLD] * self._aboard_now())
            terminated = False
        reward = -(cost - self.accrued)
        self.accrued = cost
        return self._obs(a.obs_gate(f)), reward, terminated, False, {}
