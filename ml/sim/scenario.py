"""Scenarios: the random draws of one episode, made up front from a seed.

Everything random is drawn here, before the simulation runs, and attached to the passenger or the
flight it belongs to: arrival times, the service time of each passenger at each stage, a shuffle
key for the gate waiting area, and each flight's boarding pull times. The policies being compared
therefore see the same random numbers on the same seed (common random numbers), so paired
comparisons are tight, and a policy can never change the draws of a later passenger. The C
simulator draws from one global stream in thread order (SDD-10) instead; the distributions are the
same, the trajectories are not, which is why calibration compares distributions (plan section 6).

Scenario kinds (docs/ml/plan.md, section 5):
  nominal   N uniform in 30..60, a departure every 20 to 70 minutes over a 6-hour horizon
  heavy     N = 60, departures as close as the four-active limit allows (four active nearly always)
  light     N uniform in 30..45, a departure every 60 to 120 minutes
  robust    nominal, with every service time 20 % longer than the model the policies assume
"""

from dataclasses import dataclass

import numpy as np

from .params import GROUPS, ModelParams

HORIZON_MIN = 360               # departures fall within this many minutes after the first one
FIRST_DEPARTURE_MIN = 180       # the first flight's check-in opens at t = 0
PULLS_MAX = 256                 # boarding pull times kept per flight (about 1.2 N are used)

KINDS = ("nominal", "heavy", "light", "robust")
_KIND_CODE = {kind: i for i, kind in enumerate(KINDS)}
ROBUST_SERVICE_FACTOR = 1.2


@dataclass
class Scenario:
    """One episode's draws. Passengers are sorted by arrival time."""

    seed: int
    kind: str
    params: ModelParams             # the model the draws come from (robust: slower service)
    f_T: np.ndarray                 # departure time of each flight, seconds
    f_N: np.ndarray                 # registered passengers
    f_pulls: np.ndarray             # [flight, PULLS_MAX] boarding pull times (inf when unused)
    p_flight: np.ndarray
    p_arrival: np.ndarray
    p_service: np.ndarray           # [passenger, stage]
    p_key: np.ndarray               # waiting-area shuffle key

    @property
    def flights(self) -> int:
        return len(self.f_T)

    @property
    def passengers(self) -> int:
        return len(self.p_flight)


def _rng(seed: int, kind: str, stream: int) -> np.random.Generator:
    # Robust shares the nominal streams: seed s of robust is seed s of nominal, slowed down
    code = _KIND_CODE["nominal" if kind == "robust" else kind]
    return np.random.default_rng([seed, code, stream])


def departures(seed: int, kind: str, params: ModelParams) -> tuple:
    """Departure times (minutes) and N of the flights of a scenario.

    A flight occupies a check-in group and a gate from check-in opening (T-180) until its gate
    closes (T-15, or T-5 at the longest hold), and there are four of each (SDD-04). A departure is
    pushed back until the flight four places earlier has released its group.
    """
    rng = _rng(seed, kind, 0)
    if kind in ("nominal", "robust"):
        gap_lo, gap_hi, n_lo, n_hi = 20, 70, 30, 60
    elif kind == "heavy":
        gap_lo, gap_hi, n_lo, n_hi = 10, 30, 60, 60
    elif kind == "light":
        gap_lo, gap_hi, n_lo, n_hi = 60, 120, 30, 45
    else:
        raise ValueError(f"unknown scenario kind {kind!r}")

    occupied = int((params.checkin_open - params.gate_close) / 60.0) + params.max_hold_min
    times = []
    t = FIRST_DEPARTURE_MIN
    while t <= FIRST_DEPARTURE_MIN + HORIZON_MIN:
        if len(times) >= GROUPS:
            t = max(t, times[-GROUPS] + occupied)
            if t > FIRST_DEPARTURE_MIN + HORIZON_MIN:
                break
        times.append(t)
        t += int(rng.integers(gap_lo, gap_hi + 1))
    n = rng.integers(n_lo, n_hi + 1, size=len(times))
    return np.array(times, dtype=np.int64), n.astype(np.int64)


def _service(rng: np.random.Generator, count: int, params: ModelParams) -> np.ndarray:
    """Service times as the C lane_serve() draws them: exponential, capped at cap_mult times the
    mean, rounded up to whole clock ticks and at least one tick."""
    mean = np.asarray(params.mean_service, dtype=np.float64)
    draw = rng.standard_exponential(size=(count, 4)) * mean
    draw = np.minimum(draw, params.cap_mult * mean)
    ticks = np.maximum(np.ceil(draw / params.tick), 1.0)
    return ticks * params.tick


def _pulls(rng: np.random.Generator, T: float, n: int, params: ModelParams) -> np.ndarray:
    """Boarding pull times of one flight, as the C gate feeder draws them: from the line-up
    (T-50) on, a gap drawn at the rate in force when it is drawn (4 N per hour before boarding
    opens, 0.8 N per hour after), capped and rounded like a service time. Drawn up to the latest
    possible gate close (T-15 plus the maximum hold); the simulation stops at the real close."""
    out = np.full(PULLS_MAX, np.inf)
    now = T - params.lineup
    opens = T - params.boarding_open
    last = T - params.gate_close + 60.0 * params.max_hold_min
    exp = rng.standard_exponential(size=PULLS_MAX)
    i = 0
    while now < last and i < PULLS_MAX:
        rate = (params.early_rate if now < opens else params.trickle_rate) * n   # per hour
        mean = 3600.0 / rate
        gap = min(exp[i] * mean, params.cap_mult * mean)
        gap = max(np.ceil(gap / params.tick), 1.0) * params.tick
        now += gap
        out[i] = now
        i += 1
    return out


def make(seed: int, kind: str = "nominal", params: ModelParams = ModelParams(),
         flights: tuple = None) -> Scenario:
    """Builds the scenario of @p seed.

    @param flights: optional (departure minutes, N) arrays replacing the drawn schedule, for
        single-flight environments and for calibration against a C run's schedule
    """
    if kind == "robust":
        draw_params = params.scaled_service(ROBUST_SERVICE_FACTOR)
    else:
        draw_params = params
    if flights is None:
        t_min, n = departures(seed, kind, params)
    else:
        t_min = np.asarray(flights[0], dtype=np.int64)
        n = np.asarray(flights[1], dtype=np.int64)
    f_T = t_min.astype(np.float64) * 60.0

    rng = _rng(seed, kind, 1)
    total = int(n.sum())
    p_flight = np.repeat(np.arange(len(n), dtype=np.int64), n)

    # Arrival times (SDD-06): a phase by its expected share, then a uniform time inside it
    prof = np.asarray(params.checkin_profile, dtype=np.float64)
    shares = prof[:, 2] / prof[:, 2].sum()
    phase = rng.choice(len(prof), size=total, p=shares)
    u = rng.random(total)
    start = prof[phase, 0]
    end = prof[phase, 1]
    p_arrival = f_T[p_flight] - (start - u * (start - end))

    p_service = _service(rng, total, draw_params)
    p_key = rng.random(total)

    f_pulls = np.empty((len(n), PULLS_MAX))
    for f in range(len(n)):
        f_pulls[f] = _pulls(_rng(seed, kind, 100 + f), f_T[f], int(n[f]), draw_params)

    order = np.argsort(p_arrival, kind="stable")
    return Scenario(seed=seed, kind=kind, params=draw_params, f_T=f_T, f_N=n, f_pulls=f_pulls,
                    p_flight=p_flight[order], p_arrival=p_arrival[order],
                    p_service=p_service[order], p_key=p_key[order])
