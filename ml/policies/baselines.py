"""Non-learned policies: the current behaviour and the principled baselines of plan section 4.

Check-in is an allocation, not a staffing level (plan section 4.1): the airport's 12 lanes are a
pool split among the flights in their check-in windows. A check-in policy has act(features) ->
open lanes per group slot, where features is Airport.obs_checkin_all() (see ml.sim.features);
every active flight keeps at least one lane and the counts sum to at most the pool. Gate policies
return True to hold the gate one more minute.
"""

import numpy as np

from ..sim.params import CHECKIN_LANES, DEFAULT_LANES_PER_FLIGHT, GROUPS

# Check-in feature positions (ml.sim.features)
Q, BUSY, OPEN, STAFFED, TO_CLOSE, TO_ARRIVE, EXP10, EXP30, N, ACTIVE = range(10)
# Gate feature positions
G_HELD, G_PASSPORT, G_SECURITY, G_AREA, G_BOARDING = 0, 1, 2, 3, 4


def allocate(weights, active) -> np.ndarray:
    """Splits the pool among the active slots in proportion to @p weights (negative counts as 0,
    all-zero counts as equal). Every active slot gets one lane first; the rest follows the
    weights, largest remainder first. Inactive slots get none."""
    weights = np.asarray(weights, dtype=np.float64)
    active = np.asarray(active, dtype=bool)
    counts = np.zeros(GROUPS, dtype=np.int64)
    idx = np.nonzero(active)[0]
    if len(idx) == 0:
        return counts
    counts[idx] = 1
    remaining = CHECKIN_LANES - len(idx)
    if remaining <= 0:
        return counts
    w = np.maximum(weights[idx], 0.0)
    if w.sum() <= 0.0:
        w = np.ones(len(idx))
    raw = remaining * w / w.sum()
    base = np.floor(raw).astype(np.int64)
    counts[idx] += base
    leftover = int(remaining - base.sum())
    if leftover > 0:
        order = idx[np.argsort(-(raw - base), kind="stable")]
        counts[order[:leftover]] += 1
    return counts


def decode_levels(action: int) -> np.ndarray:
    """SB3 check-in action -> per-slot priority levels 0..2 (base 3, slot 0 least significant).
    The environment turns levels into an allocation with allocate() over the active slots."""
    action = int(action)
    levels = np.empty(GROUPS, dtype=np.int64)
    for g in range(GROUPS):
        levels[g] = action % 3
        action //= 3
    return levels


def encode_levels(levels) -> int:
    action = 0
    for g in range(GROUPS - 1, -1, -1):
        action = action * 3 + int(levels[g])
    return action


# -- check-in allocation ------------------------------------------------------------------------

class StaticThree:
    """Current behaviour (SDD-04 as built): every flight gets the default 3 lanes of the pool."""

    def act(self, x) -> np.ndarray:
        return np.where(np.asarray(x)[:, ACTIVE] > 0.5, DEFAULT_LANES_PER_FLIGHT, 0)

    def __repr__(self):
        return "StaticThree()"


class EarliestClose:
    """Lanes in inverse proportion to the minutes until check-in closes: the flight whose
    deadline is nearest is served fastest."""

    def act(self, x) -> np.ndarray:
        x = np.asarray(x)
        return allocate(1.0 / np.maximum(x[:, TO_CLOSE], 1.0), x[:, ACTIVE] > 0.5)

    def __repr__(self):
        return "EarliestClose()"


class LongestQueue:
    """Lanes in proportion to the passengers waiting: the longest lines drain fastest."""

    def act(self, x) -> np.ndarray:
        x = np.asarray(x)
        return allocate(x[:, Q], x[:, ACTIVE] > 0.5)

    def __repr__(self):
        return "LongestQueue()"


class RequiredRate:
    """Lanes in proportion to the throughput each flight needs to finish check-in on time:
    (queued + yet to arrive) / minutes to close. The principled allocation baseline: a flight
    falls behind its deadline exactly when its share of the pool is below its required rate."""

    def act(self, x) -> np.ndarray:
        x = np.asarray(x)
        need = (x[:, Q] + x[:, TO_ARRIVE]) / np.maximum(x[:, TO_CLOSE], 1.0)
        return allocate(need, x[:, ACTIVE] > 0.5)

    def __repr__(self):
        return "RequiredRate()"


def checkin_grid() -> list:
    return [StaticThree(), EarliestClose(), LongestQueue(), RequiredRate()]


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


def gate_grid(max_hold: int = 10) -> list:
    return ([NeverHold()] + [FixedHold(h) for h in range(1, max_hold + 1)]
            + [RemainingHold(m) for m in (1, 2, 3, 4, 5, 6, 8, 10, 12, 15, 20, 30)])
