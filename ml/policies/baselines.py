"""Non-learned policies: the current behaviour and the principled baselines of plan section 4.

Every policy has act(features) -> action on the raw features of ml.sim.features: staffing policies
return the number of open lanes, gate policies return True to hold the gate one more minute.
"""

import math

from ..sim.params import CHECKIN, PASSPORT, SECURITY, ModelParams

LANES_OF = {"checkin": 3, "passport": 6, "security": 4}

# Feature positions (ml.sim.features)
Q, BUSY, OPEN = 0, 1, 2
CI_EXPECTED_10 = 6
ST_UPSTREAM_BUSY = 4
G_HELD, G_PASSPORT, G_SECURITY, G_AREA, G_BOARDING = 0, 1, 2, 3, 4


# -- staffing ---------------------------------------------------------------------------------

class AllOpen:
    """Current behaviour: every lane always open."""

    def __init__(self, kind: str):
        self.lanes = LANES_OF[kind]

    def act(self, x) -> int:
        return self.lanes

    def __repr__(self):
        return "AllOpen()"


class Threshold:
    """Queue-length threshold with hysteresis: one more lane when the queue per open lane is above
    @p high, one fewer when it is below @p low."""

    def __init__(self, kind: str, high: float, low: float):
        if low >= high:
            raise ValueError("low must be below high")
        self.lanes = LANES_OF[kind]
        self.high = high
        self.low = low

    def act(self, x) -> int:
        k = max(int(x[OPEN]), 1)
        per_lane = x[Q] / k
        if per_lane > self.high and k < self.lanes:
            return k + 1
        if per_lane < self.low and k > 1:
            return k - 1
        return k

    def __repr__(self):
        return f"Threshold(high={self.high:g}, low={self.low:g})"


def erlang_c(k: int, offered: float) -> float:
    """Probability that an arrival waits in an M/M/k queue with offered load @p offered (= λ/μ),
    or 1 when k servers cannot carry it."""
    if offered <= 0.0:
        return 0.0
    if offered >= k:
        return 1.0
    term = 1.0
    total = 1.0                 # sum of a^i / i! for i < k
    for i in range(1, k):
        term *= offered / i
        total += term
    top = term * offered / k * (k / (k - offered))
    return top / (total + top)


class ErlangC:
    """Erlang-C staffing: the fewest lanes such that the predicted probability of waiting more than
    @p target_min minutes stays under @p max_prob, for the forecast arrival rate plus the rate
    needed to clear the present queue within @p clear_min minutes.

    Forecasts (per minute): check-in, the generation profile's expected arrivals over the next 10
    minutes; passport control, the check-in servers now serving, each finishing at the check-in
    service rate; security, the same from passport control.
    """

    def __init__(self, kind: str, target_min: float, max_prob: float, clear_min: float,
                 model: ModelParams = ModelParams()):
        self.kind = kind
        self.lanes = LANES_OF[kind]
        self.target_min = target_min
        self.max_prob = max_prob
        self.clear_min = clear_min
        stage = {"checkin": CHECKIN, "passport": PASSPORT, "security": SECURITY}[kind]
        self.mu = 60.0 / model.mean_service[stage]
        if kind == "passport":
            self.mu_up = 60.0 / model.mean_service[CHECKIN]
        elif kind == "security":
            self.mu_up = 60.0 / model.mean_service[PASSPORT]

    def rate(self, x) -> float:
        if self.kind == "checkin":
            forecast = x[CI_EXPECTED_10] / 10.0
        else:
            forecast = x[ST_UPSTREAM_BUSY] * self.mu_up
        return forecast + x[Q] / self.clear_min

    def act(self, x) -> int:
        lam = self.rate(x)
        if lam <= 0.0:
            return 1
        offered = lam / self.mu
        for k in range(1, self.lanes + 1):
            if k <= offered:
                continue
            p_wait = erlang_c(k, offered) * math.exp(-(k * self.mu - lam) * self.target_min)
            if p_wait <= self.max_prob:
                return k
        return self.lanes

    def __repr__(self):
        return (f"ErlangC(target={self.target_min:g} min, p={self.max_prob:g}, "
                f"clear={self.clear_min:g} min)")


# -- gate hold --------------------------------------------------------------------------------

class NeverHold:
    """Current behaviour: the gate closes at T-15."""

    def act(self, x) -> bool:
        return False

    def __repr__(self):
        return "NeverHold()"


class FixedHold:
    """Always hold the gate @p minutes."""

    def __init__(self, minutes: int):
        self.minutes = minutes

    def act(self, x) -> bool:
        return x[G_HELD] < self.minutes

    def __repr__(self):
        return f"FixedHold({self.minutes})"


class RemainingHold:
    """Hold while at least @p m checked-in passengers have not boarded yet (in passport control,
    security, the waiting area or the boarding queue), within the maximum hold."""

    def __init__(self, m: int):
        self.m = m

    def act(self, x) -> bool:
        remaining = x[G_PASSPORT] + x[G_SECURITY] + x[G_AREA] + x[G_BOARDING]
        return remaining >= self.m

    def __repr__(self):
        return f"RemainingHold(m={self.m})"


# Grids searched on the validation seeds (ml/eval/baselines.py)
def staffing_grid(kind: str) -> list:
    out = [AllOpen(kind)]
    # Wide enough that every tuned optimum of M1 lies inside the grid, not on its edge
    for high in (0.25, 0.5, 0.75, 1.0, 1.5, 2.0, 3.0, 5.0, 8.0):
        for low in (0.0, 0.1, 0.25, 0.5, 1.0, 2.0):
            if low < high:
                out.append(Threshold(kind, high, low))
    for target in (1.0, 3.0, 5.0, 10.0, 20.0, 30.0, 60.0, 120.0):
        for p in (0.05, 0.1, 0.2, 0.4, 0.6, 0.8, 0.9, 0.95):
            for clear in (2.0, 5.0, 15.0, 30.0, 60.0):
                out.append(ErlangC(kind, target, p, clear))
    return out


def gate_grid(max_hold: int = 10) -> list:
    return ([NeverHold()] + [FixedHold(h) for h in range(1, max_hold + 1)]
            + [RemainingHold(m) for m in (1, 2, 3, 4, 5, 6, 8, 10, 12, 15, 20, 30)])
