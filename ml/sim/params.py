"""Model parameters of the surrogate, from the iteration 1 plan (docs/iteration-1/plan.md).

Times are in simulated seconds. The surrogate reads them from one float64 array (PARAMS layout
below) so that the numba core needs no Python objects.
"""

from dataclasses import dataclass, field

import numpy as np

# Stages, in pipeline order (SRS-F-02). The gate waiting area is not a stage.
CHECKIN, PASSPORT, SECURITY, BOARDING = 0, 1, 2, 3
STAGE_NAMES = ("CHECKIN", "PASSPORT", "SECURITY", "BOARDING")

GROUPS = 4                      # concurrent flights: check-in slots, gates (SDD-04)
CHECKIN_LANES = 12              # the airport's check-in lanes: one pool, allocated dynamically to
                                # the active flights (SDD-04), any split summing to at most 12
DEFAULT_LANES_PER_FLIGHT = 3    # the pre-policy assignment of a flight whose check-in opens
PASSPORT_LANES = 6
SECURITY_LANES = 4

# Lane index layout: the 12 pooled check-in lanes, then passport, security, and one boarding lane
# per gate slot. The same order as the C stage arrays.
LANE_CHECKIN0 = 0
LANE_PASSPORT0 = LANE_CHECKIN0 + CHECKIN_LANES
LANE_SECURITY0 = LANE_PASSPORT0 + PASSPORT_LANES
LANE_BOARDING0 = LANE_SECURITY0 + SECURITY_LANES
LANES = LANE_BOARDING0 + GROUPS

# Staffing units: one per check-in group, then passport, then security. A unit is the set of
# lanes whose open count one staffing decision sets.
UNIT_PASSPORT = GROUPS
UNIT_SECURITY = GROUPS + 1
UNITS = GROUPS + 2

# Indices into the PARAMS array
P_MEAN0 = 0                     # mean service time of stage s at P_MEAN0 + s
P_CAP_MULT = 4                  # a service time is capped at this multiple of its mean
P_TICK = 5                      # clock resolution: durations are rounded up to it, at least one
P_CI_OPEN = 6                   # T minus: check-in opens
P_CI_CLOSE = 7                  # T minus: check-in closes
P_LINEUP = 8                    # T minus: gate feeder starts (waiting area shuffled)
P_BRD_OPEN = 9                  # T minus: boarding service opens
P_GATE_CLOSE = 10               # T minus: the gate closes
P_EARLY_RATE = 11               # boarding pull rate before boarding opens, share of N per hour
P_TRICKLE_RATE = 12             # ... after it opens
P_MAX_HOLD = 13                 # maximum gate hold, in whole minutes
P_DECISION = 14                 # decision period, seconds
PARAMS_LEN = 15


@dataclass(frozen=True)
class ModelParams:
    """The stochastic model. Defaults are the iteration 1 plan's values (sections 5.2 to 5.4)."""

    mean_service: tuple = (300.0, 180.0, 20.0, 10.0)   # check-in, passport, security, boarding
    cap_mult: float = 5.0           # random_exp() caps a draw at 5 times its mean
    tick: float = 0.5               # SIMULATION_MS_PER_TICK = 500 ms
    checkin_open: float = 180 * 60.0
    checkin_close: float = 60 * 60.0
    lineup: float = 50 * 60.0
    boarding_open: float = 40 * 60.0
    gate_close: float = 15 * 60.0
    early_rate: float = 4.0
    trickle_rate: float = 0.8
    max_hold_min: int = 10
    decision_s: float = 60.0
    # Generation profile of check-in arrivals: (start, end) in T minus seconds, and share of N
    checkin_profile: tuple = field(default=(
        (180 * 60.0, 150 * 60.0, 0.125),
        (150 * 60.0, 90 * 60.0, 0.75),
        (90 * 60.0, 60 * 60.0, 0.125),
    ))

    def array(self) -> np.ndarray:
        p = np.zeros(PARAMS_LEN, dtype=np.float64)
        p[P_MEAN0:P_MEAN0 + 4] = self.mean_service
        p[P_CAP_MULT] = self.cap_mult
        p[P_TICK] = self.tick
        p[P_CI_OPEN] = self.checkin_open
        p[P_CI_CLOSE] = self.checkin_close
        p[P_LINEUP] = self.lineup
        p[P_BRD_OPEN] = self.boarding_open
        p[P_GATE_CLOSE] = self.gate_close
        p[P_EARLY_RATE] = self.early_rate
        p[P_TRICKLE_RATE] = self.trickle_rate
        p[P_MAX_HOLD] = self.max_hold_min
        p[P_DECISION] = self.decision_s
        return p

    def scaled_service(self, factor: float) -> "ModelParams":
        """The same model with every mean service time multiplied by @p factor."""
        return ModelParams(**{**self.__dict__,
            "mean_service": tuple(m * factor for m in self.mean_service)})


# Cost weights, in passenger-minutes (docs/ml/plan.md, section 3: confirmed values)
W_WAIT = 1.0                    # per passenger-minute in a queue, excluding service
W_MISS = 60.0                   # per missed passenger
W_DELAY = 1.0                   # per passenger-minute aboard a held flight
