"""The aircraft model setup: sourced parameters (aircraft.md section 4) and schedule generation."""

import numpy as np
import pytest

from ml.sim.aircraft import AircraftParams, departure_ready_times, generate_arrivals


def test_parameters_are_the_finalised_aircraft_values():
    p = AircraftParams()
    assert (p.landing_separation_s, p.takeoff_separation_s) == (100.0, 120.0)
    assert (p.landing_rot_mean_s, p.landing_rot_cap_s) == (55.0, 120.0)
    assert (p.takeoff_rot_mean_s, p.takeoff_rot_cap_s) == (90.0, 180.0)
    assert (p.taxi_in_mean_s, p.taxi_in_cap_s) == (6.2 * 60, 20 * 60)
    assert (p.pushback_mean_s, p.pushback_cap_s) == (120.0, 600.0)
    assert (p.taxi_out_mean_s, p.taxi_out_cap_s) == (480.0, 1800.0)
    # Pushback plus taxi keeps the CODA-derived 10-minute unimpeded taxi-out
    assert p.pushback_mean_s + p.taxi_out_mean_s == 600.0
    assert (p.flights_per_horizon, p.horizon_min, p.n_lo, p.n_hi) == (8, 360.0, 30, 60)
    assert p.array().shape == (18,) and np.isfinite(p.array()).all()


@pytest.mark.parametrize("seed", range(20))
def test_arrival_schedule_obeys_separation_capacity_and_ranges(seed):
    p = AircraftParams()
    s = generate_arrivals(seed, p)
    assert s.flights == p.flights_per_horizon <= p.stage_capacity
    assert np.all(np.diff(s.t_min) * 60.0 >= p.landing_separation_s - 1e-9)   # SRS-AC-02
    assert s.t_min.min() >= 0.0 and s.t_min.max() <= p.horizon_min
    assert ((s.n >= p.n_lo) & (s.n <= p.n_hi)).all()
    # Gate groups rotate: consecutive arrivals park at successive groups
    steps = np.diff(s.gate_group) % p.gate_groups
    assert (steps == 1).all()


def test_arrival_schedule_is_deterministic_and_seed_dependent():
    a = generate_arrivals(7)
    b = generate_arrivals(7)
    assert np.array_equal(a.t_min, b.t_min) and np.array_equal(a.n, b.n)
    assert not np.array_equal(a.t_min, generate_arrivals(8).t_min)


def test_departure_ready_at_the_scheduled_off_block_tick():
    f_T = np.array([180.0, 240.0]) * 60
    assert np.array_equal(departure_ready_times(f_T), f_T)   # T itself (aircraft.md D3)
