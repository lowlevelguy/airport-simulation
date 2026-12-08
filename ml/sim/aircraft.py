"""The aircraft model setup (docs/ml/plan.md, section 8): the parameters of the finalised
aircraft paths and the arrival schedule generation the runway-ordering work will build on.

The backend aircraft track is finalised (docs/iteration-2/aircraft.md, section 4): sourced
parameters, exponential shapes and caps as everywhere in the surrogate, one Medium wake
category, arrivals and departures as independent paths (no pairing or turnaround). This module
carries exactly those values into the surrogate's units (seconds) and generates the arrival
schedules the same way scenario.py generates departures: every random draw up front from the
seed, so policies later see common random numbers on a seed. The runway-ordering environment
itself is the next step, not part of this setup.
"""

from dataclasses import dataclass

import numpy as np

# Independent stream for the arrival schedule (scenario.py streams are per kind; arrivals are
# their own stream so departure draws never move when the arrival defaults change).
_ARRIVAL_STREAM = 7919


@dataclass(frozen=True)
class AircraftParams:
    """Iteration-2 aircraft parameters (docs/iteration-2/aircraft.md, section 4)."""

    landing_separation_s: float = 100.0     # grant-to-grant minimum between landings
    takeoff_separation_s: float = 120.0     # grant-to-grant minimum between takeoffs
    landing_rot_mean_s: float = 55.0        # landing runway occupancy, exponential
    landing_rot_cap_s: float = 120.0
    takeoff_rot_mean_s: float = 90.0        # takeoff runway occupancy, exponential
    takeoff_rot_cap_s: float = 180.0
    taxi_in_mean_s: float = 6.2 * 60.0      # landing roll-off to on-block, exponential
    taxi_in_cap_s: float = 20 * 60.0
    pushback_mean_s: float = 2.0 * 60.0     # first taxi-out segment, off the stand
    pushback_cap_s: float = 10 * 60.0
    taxi_out_mean_s: float = 8.0 * 60.0     # taxi proper (pushback + taxi = the CODA-derived 10 min
    taxi_out_cap_s: float = 30 * 60.0       # unimpeded part; the runway queue is modelled apart)
    flights_per_horizon: int = 8            # arrival schedule defaults: 8 flights per 6 h
    horizon_min: float = 360.0
    n_lo: int = 30                          # passengers per arriving flight, uniform
    n_hi: int = 60
    gate_groups: int = 4                    # gate groups rotated over the arrivals
    stage_capacity: int = 8                 # aircraft per stage FIFO (SIMULATION_MAX_FLIGHTS)

    def array(self) -> np.ndarray:
        """The parameters as one float64 vector, in declaration order, for a future numba core."""
        return np.array([self.landing_separation_s, self.takeoff_separation_s,
                         self.landing_rot_mean_s, self.landing_rot_cap_s,
                         self.takeoff_rot_mean_s, self.takeoff_rot_cap_s,
                         self.taxi_in_mean_s, self.taxi_in_cap_s,
                         self.pushback_mean_s, self.pushback_cap_s,
                         self.taxi_out_mean_s, self.taxi_out_cap_s,
                         float(self.flights_per_horizon), self.horizon_min,
                         float(self.n_lo), float(self.n_hi), float(self.gate_groups),
                         float(self.stage_capacity)], dtype=np.float64)


@dataclass(frozen=True)
class ArrivalSchedule:
    """One seed's draws: scheduled landing times (minutes from the horizon start, sorted at
    least the landing separation apart, SRS-AC-02), passenger counts and gate groups."""

    seed: int
    params: AircraftParams
    t_min: np.ndarray               # scheduled landing tick of each arrival, minutes
    n: np.ndarray                   # passengers per arrival
    gate_group: np.ndarray          # gate group per arrival, rotated 0..gate_groups-1

    @property
    def flights(self) -> int:
        return len(self.t_min)


def generate_arrivals(seed: int, params: AircraftParams = AircraftParams()) -> ArrivalSchedule:
    """The arrival schedule of @p seed, with the generator's defaults.

    Landing times are sorted uniforms shifted apart by the landing separation (the spacing
    construction keeps them inside the horizon), passenger counts uniform in [n_lo, n_hi], and
    gate groups rotated so consecutive arrivals park at successive groups.
    """
    rng = np.random.default_rng([seed, _ARRIVAL_STREAM])
    count = params.flights_per_horizon
    span_s = params.horizon_min * 60.0 - (count - 1) * params.landing_separation_s
    base = np.sort(rng.uniform(0.0, span_s, size=count))
    t_s = base + np.arange(count) * params.landing_separation_s
    n = rng.integers(params.n_lo, params.n_hi + 1, size=count)
    offset = int(rng.integers(params.gate_groups))
    groups = (offset + np.arange(count)) % params.gate_groups
    return ArrivalSchedule(seed=seed, params=params, t_min=t_s / 60.0,
                           n=n.astype(np.int64), gate_group=groups.astype(np.int64))


def departure_ready_times(f_T_s) -> np.ndarray:
    """When each departure flight is ready for taxi-out: its scheduled off-block tick T, which
    is the departure time itself (gate close T-15 precedes it; aircraft.md D3)."""
    return np.asarray(f_T_s, dtype=np.float64)
