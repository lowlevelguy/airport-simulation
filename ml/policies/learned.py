"""Policy forms of the learned methods, all with act(raw features) like the baselines.

  LinearAllocation   policy search (check-in allocation): a per-flight score exp(b + w . x) is
                       quantised to a priority level 0..2 and turned into lane counts by
                       baselines.allocate, the same mapping the SB3 environment gives its
                       actions, so every method decides through one allocator
  LinearGate         policy search (gate hold): hold when b + w . x > 0
  NetworkPolicy      DQN or PPO: the check-in env's action (priority levels) or the gate's
                       hold/close, from a small network (wraps a stable-baselines3 model;
                       exported later as its weights)
  TableGate          Q-learning and dynamic programming: hold when Q(s, hold) > Q(s, close) on
                       the coarse state s of gate_state()

x is the feature vector divided by its scale (ml.sim.features).
"""

import numpy as np

from ..sim.features import SCALES
from .baselines import ACTIVE, allocate, decode_levels


class LinearAllocation:
    def __init__(self, params):
        self.scale = SCALES["checkin"]
        self.params = np.asarray(params, dtype=np.float64)

    def levels(self, x) -> np.ndarray:
        """Priority level 0..2 per slot from raw features [slot, feature]: the slot's score
        relative to the best active slot's, scaled to 2 and rounded."""
        x = np.asarray(x, dtype=np.float64)
        z = self.params[0] + (x / self.scale) @ self.params[1:]
        score = np.exp(np.clip(z, -6.0, 6.0))
        active = x[:, ACTIVE] > 0.5
        levels = np.zeros(x.shape[0], dtype=np.int64)
        if active.any() and score[active].max() > 0.0:
            levels[active] = np.round(2.0 * score[active] / score[active].max()).astype(np.int64)
        return levels

    def act(self, x) -> np.ndarray:
        x = np.asarray(x)
        return allocate(self.levels(x).astype(np.float64), x[:, ACTIVE] > 0.5)

    def __repr__(self):
        return "LinearAllocation()"


class LinearGate:
    def __init__(self, params):
        self.scale = SCALES["gate"]
        self.params = np.asarray(params, dtype=np.float64)

    def act(self, x) -> bool:
        return bool(self.params[0] + float(np.dot(self.params[1:], np.asarray(x) / self.scale))
                    > 0.0)

    def __repr__(self):
        return "LinearGate()"


class NetworkPolicy:
    """A stable-baselines3 model as a policy on raw features."""

    def __init__(self, kind: str, model):
        self.kind = kind
        self.scale = SCALES[kind]
        self.model = model

    def act(self, x):
        if self.kind == "checkin":
            raw = np.asarray(x, dtype=np.float64)
            obs = (raw.reshape(-1) / np.tile(self.scale, raw.shape[0])).astype(np.float32)
            a, _ = self.model.predict(obs, deterministic=True)
            return allocate(decode_levels(int(a)).astype(np.float64), raw[:, ACTIVE] > 0.5)
        obs = (np.asarray(x) / self.scale).astype(np.float32)
        a, _ = self.model.predict(obs, deterministic=True)
        return bool(int(a))

    def __repr__(self):
        return f"NetworkPolicy({self.kind})"


# Coarse gate state (plan section 4.2): passengers still before the gate (passport control and
# security), passengers at the gate (waiting area and boarding queue), both in buckets, and the
# minutes held. The second count is an addition to the plan: in this model the gate feeder
# strands passengers in the waiting area, so they matter as much as those still on their way.
BUCKETS = np.array([0, 1, 2, 3, 5, 8])          # lower edges: 0, 1, 2, 3-4, 5-7, 8+
HELD = 10
GATE_STATES = len(BUCKETS) * len(BUCKETS) * HELD


def _bucket(count: float) -> int:
    return int(np.searchsorted(BUCKETS, count, side="right") - 1)


def gate_state(x) -> int:
    """Coarse state of raw gate features x (ml.sim.features.GATE_FEATURES)."""
    before = x[1] + x[2]
    at_gate = x[3] + x[4]
    held = int(min(x[0], HELD - 1))
    return (_bucket(before) * len(BUCKETS) + _bucket(at_gate)) * HELD + held


class TableGate:
    def __init__(self, q):
        self.q = np.asarray(q, dtype=np.float64)       # [state, action]: 0 close, 1 hold

    def act(self, x) -> bool:
        row = self.q[gate_state(x)]
        return bool(row[1] > row[0])

    def __repr__(self):
        return "TableGate()"
