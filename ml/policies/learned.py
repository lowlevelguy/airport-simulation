"""Policy forms of the learned methods, all with act(raw features) like the baselines.

  LinearStaffing   policy search (staffing): open lanes = round(b + w . x), clipped to 1..c
  LinearGate       policy search (gate hold): hold when b + w . x > 0
  NetworkPolicy    DQN or PPO: the arg max of a small network on x (wraps a stable-baselines3
                   model; exported later as its weights)
  TableGate        Q-learning and dynamic programming: hold when Q(s, hold) > Q(s, close) on the
                   coarse state s of gate_state()

x is the feature vector divided by its scale (ml.sim.features).
"""

import numpy as np

from ..sim.features import SCALES
from .baselines import LANES_OF


class LinearStaffing:
    def __init__(self, kind: str, params):
        self.kind = kind
        self.lanes = LANES_OF[kind]
        self.scale = SCALES[kind]
        self.params = np.asarray(params, dtype=np.float64)

    def act(self, x) -> int:
        z = self.params[0] + float(np.dot(self.params[1:], np.asarray(x) / self.scale))
        return int(min(max(round(z), 1), self.lanes))

    def __repr__(self):
        return f"LinearStaffing({self.kind})"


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
    """A stable-baselines3 model (DQN or PPO) as a policy on raw features."""

    def __init__(self, kind: str, model, offset: int = 1):
        self.kind = kind
        self.scale = SCALES[kind]
        self.model = model
        self.offset = offset            # staffing: action a opens a + 1 lanes; gate: 0

    def act(self, x):
        obs = (np.asarray(x) / self.scale).astype(np.float32)
        a, _ = self.model.predict(obs, deterministic=True)
        a = int(a) + self.offset
        return bool(a) if self.kind == "gate" else a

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
