"""Python side of the surrogate: one episode's simulation, its costs, metrics and event log, and
the episode runner that applies staffing and gate-hold policies.
"""

import csv
import math

import numpy as np

from . import core
from .params import (BOARDING, CHECKIN, GROUPS, LANE_BOARDING0, LANE_CHECKIN0, LANE_PASSPORT0,
                     LANE_SECURITY0, LANES, PASSPORT, SECURITY, STAGE_NAMES, W_DELAY, W_MISS,
                     W_WAIT, ModelParams)
from .scenario import Scenario

LOG_NAMES = ("CHECKIN_OPEN", "CHECKIN_CLOSE", "LINEUP", "BOARDING_OPEN", "GATE_CLOSE",
             "GATE_HOLD", "ARRIVE", "ENQUEUE", "SERVICE_START", "SERVICE_END", "GATE_AREA",
             "BOARDED", "MISSED_CHECKIN", "MISSED_GATE")

_LANE_STAGE = np.array([CHECKIN] * (LANE_PASSPORT0 - LANE_CHECKIN0)
                       + [PASSPORT] * (LANE_SECURITY0 - LANE_PASSPORT0)
                       + [SECURITY] * (LANE_BOARDING0 - LANE_SECURITY0)
                       + [BOARDING] * (LANES - LANE_BOARDING0))
_STAGE_FIRST = (LANE_CHECKIN0, LANE_PASSPORT0, LANE_SECURITY0, LANE_BOARDING0)


def lane_name(lane: int) -> str:
    """Queue column of the event log: stage and lane index within the stage, e.g. PASSPORT:3."""
    if lane < 0:
        return ""
    stage = int(_LANE_STAGE[lane])
    return f"{STAGE_NAMES[stage]}:{lane - _STAGE_FIRST[stage]}"


class Airport:
    """One episode of the surrogate."""

    def __init__(self, scenario: Scenario, gate_external: bool = False, log: bool = False,
                 model: ModelParams = ModelParams()):
        # The policies' model (forecasts use its profile) can differ from the draws' model
        self.scenario = scenario
        self.model = model
        self.prof = np.asarray(model.checkin_profile, dtype=np.float64)
        self.s = core.new_state(scenario.params.array(), scenario.f_T, scenario.f_N,
                                scenario.f_pulls, scenario.p_flight, scenario.p_arrival,
                                scenario.p_service, scenario.p_key, gate_external, log)

    # -- running ---------------------------------------------------------------------------
    @property
    def now(self) -> float:
        return float(self.s.sf[core.SF_NOW])

    @property
    def done(self) -> bool:
        return bool(self.s.si[core.SI_DONE])

    def run_until(self, t: float) -> int:
        return core.run_until(self.s, float(t))

    @property
    def pending_flight(self) -> int:
        return int(self.s.si[core.SI_PEND_F])

    def hold(self, f: int) -> None:
        core.hold_gate(self.s, f)

    def close(self, f: int) -> None:
        core.close_gate(self.s, f)

    def set_open(self, unit: int, k: int) -> None:
        core.set_open(self.s, unit, int(k))

    def set_allocation(self, counts) -> None:
        """Open-lane counts per group slot (ml.policies.baselines.allocate): the check-in pool
        split among the flights now in their check-in windows."""
        counts = np.asarray(counts, dtype=np.int64)
        if counts.shape != (GROUPS,):
            raise ValueError(f"allocation counts must have shape ({GROUPS},), got {counts.shape}")
        core.set_allocation(self.s, counts)

    def checkin_groups(self) -> list:
        """Groups whose flight is in its check-in window, the ones a check-in policy decides."""
        out = []
        for g in range(GROUPS):
            f = self.s.g_flight[g]
            if f >= 0 and self.s.f_phase[f] == core.FP_CHECKIN:
                out.append(g)
        return out

    # -- observations ----------------------------------------------------------------------
    def obs_checkin(self, g: int) -> np.ndarray:
        out = np.zeros(10)
        core.obs_checkin(self.s, self.prof, g, out)
        return out

    def obs_checkin_all(self) -> np.ndarray:
        """Features of every group slot, [slot, feature]: what a check-in allocation policy sees."""
        return np.stack([self.obs_checkin(g) for g in range(GROUPS)])

    def obs_gate(self, f: int) -> np.ndarray:
        out = np.zeros(10)
        core.obs_gate(self.s, f, out)
        return out

    # -- costs -----------------------------------------------------------------------------
    def costs(self) -> dict:
        """Cost components so far, in passenger-minutes (plan section 3)."""
        s = self.s
        core.touch_all(s)
        wait = np.zeros(4)
        lane = np.zeros(4)
        for st in range(4):
            sel = _LANE_STAGE == st
            wait[st] = s.l_wait[sel].sum() / 60.0
            lane[st] = s.l_staffed[sel].sum() / 60.0
        miss_ci = int(s.si[core.SI_MISS_CI])
        miss_gate = int(s.si[core.SI_MISS_GATE])
        delay = float(s.sf[core.SF_DELAY])
        # Lane-minutes are reported but not charged: the lanes are a fixed pool, so using them
        # costs nothing extra (plan section 3).
        lane_cost = lane[CHECKIN] + lane[PASSPORT] + lane[SECURITY]   # boarding is not staffed
        total = W_WAIT * wait.sum() + W_MISS * (miss_ci + miss_gate) + W_DELAY * delay
        out = {
            "total": float(total),
            "wait": float(wait.sum()),
            "lanes": float(lane_cost),
            "missed": miss_ci + miss_gate,
            "missed_checkin": miss_ci,
            "missed_gate": miss_gate,
            "missed_upstream": int(s.si[core.SI_MISS_UP]),
            "delay": delay,
            "boarded": int(s.si[core.SI_BOARDED]),
        }
        for st, name in enumerate(("checkin", "passport", "security", "boarding")):
            out[f"wait_{name}"] = float(wait[st])
            if st < 3:
                out[f"lanes_{name}"] = float(lane[st])
        return out

    def decision_cost(self, kind: str) -> float:
        """The cost a decision is judged on (the environments' reward, negated)."""
        c = self.costs()
        if kind == "checkin":
            return c["wait_checkin"] + W_MISS * c["missed_checkin"]
        if kind == "gate":
            cnt = self.s.f_cnt
            closed = self.s.f_phase == core.FP_CLOSED
            missed = cnt[closed, core.FC_MISSED_FINAL].sum()
            return float(W_MISS * missed + W_DELAY * c["delay"])
        raise ValueError(kind)

    # -- metrics (SRS-F-06) ------------------------------------------------------------------
    def metrics(self) -> dict:
        s = self.s
        core.touch_all(s)
        duration = max(self.now, 1e-9)
        stages = {}
        for st, name in enumerate(STAGE_NAMES):
            sel = _LANE_STAGE == st
            served = int(s.l_served[sel].sum())
            stages[name] = {
                "served": served,
                "mean_wait_min": float(s.l_wait_sum[sel].sum() / max(served, 1) / 60.0),
                "mean_length": float(s.l_wait[sel].sum() / duration),
                "max_lane_length": int(s.l_maxlen[sel].max()),
            }
        flights = []
        for f in range(len(s.f_T)):
            cnt = s.f_cnt[f]
            flights.append({
                "departure_min": float(s.f_T[f] / 60.0),
                "n": int(s.f_N[f]),
                "checked_in": int(cnt[core.FC_CHECKED_IN]),
                "boarded": int(cnt[core.FC_BOARDED]),
                "missed_checkin": int(cnt[core.FC_MISSED_CI]),
                "missed_gate": int(cnt[core.FC_MISSED_GATE]),
                "hold_min": int(cnt[core.FC_HOLD]),
            })
        return {"stages": stages, "flights": flights, "duration_min": duration / 60.0}

    # -- event log (SDD-14, docs/ml/event-log.md) ---------------------------------------------
    def write_log(self, path: str) -> int:
        s = self.s
        n = int(s.si[core.SI_LOG_N])
        with open(path, "w", newline="", encoding="utf-8") as fh:
            w = csv.writer(fh)
            w.writerow(("t_ms", "event", "passenger", "flight", "queue"))
            for i in range(n):
                pax = int(s.lg_pax[i])
                w.writerow((int(round(s.lg_t[i] * 1000.0)), LOG_NAMES[s.lg_type[i]],
                            "" if pax < 0 else pax, int(s.lg_flight[i]),
                            lane_name(int(s.lg_lane[i]))))
        return n


def run_episode(scenario: Scenario, staffing: dict = None, gate=None, log: bool = False,
                model: ModelParams = ModelParams()) -> Airport:
    """Runs one episode to the end.

    @param staffing: the check-in allocation policy under "checkin", with
        act(features [slot, feature]) -> open lanes per slot; left out, every flight keeps the
        default 3 pool lanes it was given when its check-in opened (current behaviour).
        Passport control and security always have every lane open.
    @param gate: a policy with act(features) -> hold (bool); None closes every gate on time
    """
    staffing = staffing or {}
    unknown = set(staffing) - {"checkin"}
    if unknown:
        raise ValueError(f"unknown staffing decisions {sorted(unknown)}: only the check-in "
                         "allocation is decided (passport control and security stay all-open)")
    a = Airport(scenario, gate_external=gate is not None, log=log, model=model)
    step = model.decision_s
    t = 0.0 if staffing else math.inf
    ci = staffing.get("checkin")
    while True:
        status = a.run_until(t)
        if status == core.RUN_DONE:
            return a
        if status == core.RUN_GATE_DECISION:
            f = a.pending_flight
            if gate.act(a.obs_gate(f)):
                a.hold(f)
            else:
                a.close(f)
            continue
        if ci is not None:
            a.set_allocation(ci.act(a.obs_checkin_all()))
        t += step
