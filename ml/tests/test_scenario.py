"""Scenario draws: the schedule rules, the generation profile, service and pull times."""

import numpy as np
import pytest

from ml.sim.params import ModelParams
from ml.sim.scenario import (FIRST_DEPARTURE_MIN, HORIZON_MIN, KINDS, ROBUST_SERVICE_FACTOR,
                             departures, make)

P = ModelParams()


@pytest.mark.parametrize("kind", KINDS)
def test_schedule_keeps_four_groups_and_the_horizon(kind):
    occupied = (P.checkin_open - P.gate_close) / 60 + P.max_hold_min
    for seed in range(200):
        t, n = departures(seed, kind, P)
        assert t[0] == FIRST_DEPARTURE_MIN
        assert (np.diff(t) > 0).all()
        assert t[-1] <= FIRST_DEPARTURE_MIN + HORIZON_MIN
        # The flight four places earlier has released its group before this one opens check-in
        assert (t[4:] - t[:-4] >= occupied).all()
        lo, hi = {"nominal": (30, 60), "robust": (30, 60), "heavy": (60, 60),
                  "light": (30, 45)}[kind]
        assert ((n >= lo) & (n <= hi)).all()


def test_arrivals_follow_the_generation_profile():
    early = rush = late = total = 0
    for seed in range(100):
        s = make(seed)
        t_minus = s.f_T[s.p_flight] - s.p_arrival
        assert (t_minus <= P.checkin_open).all() and (t_minus >= P.checkin_close).all()
        early += np.sum(t_minus > 150 * 60)
        late += np.sum(t_minus < 90 * 60)
        rush += np.sum((t_minus <= 150 * 60) & (t_minus >= 90 * 60))
        total += s.passengers
        assert (np.diff(s.p_arrival) >= 0).all()
        assert (np.bincount(s.p_flight, minlength=s.flights) == s.f_N).all()
    assert early / total == pytest.approx(0.125, abs=0.01)
    assert rush / total == pytest.approx(0.75, abs=0.015)
    assert late / total == pytest.approx(0.125, abs=0.01)


def test_service_times_are_capped_whole_ticks():
    s = make(3)
    mean = np.array(P.mean_service)
    assert (s.p_service >= P.tick).all()
    assert (s.p_service <= P.cap_mult * mean + P.tick).all()
    assert np.allclose(s.p_service / P.tick, np.round(s.p_service / P.tick))
    big = np.concatenate([make(k).p_service for k in range(40)])
    assert big.mean(axis=0) == pytest.approx(mean * (1 - np.exp(-5)), rel=0.05)


def test_pulls_start_at_the_line_up_at_the_feeder_rates():
    s = make(4)
    for f in range(s.flights):
        pulls = s.f_pulls[f][np.isfinite(s.f_pulls[f])]
        T = s.f_T[f]
        assert (np.diff(pulls) > 0).all()
        assert pulls[0] > T - P.lineup
        assert pulls[-2] < T - P.gate_close + 60 * P.max_hold_min <= pulls[-1]
    # On average about 4N/h over T-50..T-40 and 0.8N/h after
    counts_early = []
    counts_trickle = []
    for seed in range(60):
        s = make(seed)
        for f in range(s.flights):
            p = s.f_pulls[f]
            T = s.f_T[f]
            n = s.f_N[f]
            counts_early.append(np.sum(p <= T - P.boarding_open) / n)
            counts_trickle.append(np.sum((p > T - P.boarding_open) & (p <= T - P.gate_close)) / n)
    assert np.mean(counts_early) == pytest.approx(4 / 6, rel=0.08)
    assert np.mean(counts_trickle) == pytest.approx(0.8 * 25 / 60, rel=0.08)


def test_same_seed_same_scenario_and_kinds_differ():
    a, b = make(9), make(9)
    for field in ("f_T", "f_N", "f_pulls", "p_flight", "p_arrival", "p_service", "p_key"):
        assert np.array_equal(getattr(a, field), getattr(b, field))
    heavy = make(9, "heavy")
    assert not (np.array_equal(heavy.f_N, a.f_N) and np.array_equal(heavy.f_T, a.f_T))


def test_robust_is_nominal_with_slower_service():
    a, b = make(5, "nominal"), make(5, "robust")
    assert np.array_equal(a.f_T, b.f_T) and np.array_equal(a.p_arrival, b.p_arrival)
    ratio = b.p_service.sum(axis=0) / a.p_service.sum(axis=0)
    assert ratio == pytest.approx(np.full(4, ROBUST_SERVICE_FACTOR), rel=0.01)
