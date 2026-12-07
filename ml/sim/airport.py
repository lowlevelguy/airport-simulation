"""Python side of the surrogate: one episode's simulation, its costs, metrics and event log, and
the episode runner that applies staffing and gate-hold policies.
"""

import csv
import math

import numpy as np

from . import core
from .params import (BOARDING, CHECKIN, GROUPS, LANE_BOARDING0, LANE_CHECKIN0, LANE_PASSPORT0,
                     LANE_SECURITY0, LANES, PASSPORT, SECURITY, STAGE_NAMES, UNIT_PASSPORT,
                     UNIT_SECURITY, W_DELAY, W_LANE, W_MISS, W_WAIT, ModelParams)
from .scenario import Scenario

STAFFING_KINDS = ("checkin", "passport", "security")
UNIT_OF_KIND = {"passport": UNIT_PASSPORT, "security": UNIT_SECURITY}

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
        out = np.zeros(9)
        core.obs_checkin(self.s, self.prof, g, out)
        return out

    def obs_stage(self, unit: int) -> np.ndarray:
        out = np.zeros(9)
        core.obs_stage(self.s, self.prof, unit, out)
        return out

    def obs_gate(self, f: int) -> np.ndarray:
        out = np.zeros(10)
        core.obs_gate(self.s, f, out)
        return out

    # -- costs -----------------------------------------------------------------------------
    def unit_minutes(self, unit: int) -> tuple:
        """(waiting passenger-minutes, staffed lane-minutes) of a staffing unit so far."""
        core.touch_all(self.s)
        lanes = np.nonzero(self.s.l_unit == unit)[0]
        return (float(self.s.l_wait[lanes].sum()) / 60.0,
                float(self.s.l_staffed[lanes].sum()) / 60.0)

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
        lane_cost = lane[CHECKIN] + lane[PASSPORT] + lane[SECURITY]   # boarding is not staffed
        total = (W_WAIT * wait.sum() + W_LANE * lane_cost
                 + W_MISS * (miss_ci + miss_gate) + W_DELAY * delay)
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
            return c["wait_checkin"] + W_LANE * c["lanes_checkin"] + W_MISS * c["missed_checkin"]
        if kind in ("passport", "security"):
            return (c[f"wait_{kind}"] + W_LANE * c[f"lanes_{kind}"]
                    + W_MISS * c["missed_upstream"])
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

    @param staffing: policies by kind ("checkin", "passport", "security"), each with
        act(features) -> open lanes; a kind left out keeps all its lanes open (current behaviour)
    @param gate: a policy with act(features) -> hold (bool); None closes every gate on time
    """
    staffing = staffing or {}
    a = Airport(scenario, gate_external=gate is not None, log=log, model=model)
    step = model.decision_s
    t = 0.0 if staffing else math.inf
    ci = staffing.get("checkin")
    stage_pols = [(UNIT_OF_KIND[k], staffing[k]) for k in ("passport", "security") if k in staffing]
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
            for g in a.checkin_groups():
                a.set_open(g, ci.act(a.obs_checkin(g)))
        for unit, pol in stage_pols:
            a.set_open(unit, pol.act(a.obs_stage(unit)))
        t += step
