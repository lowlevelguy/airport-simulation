"""Baseline policies, paired comparisons, the event log and the calibration script."""

import numpy as np
import pytest

from ml.eval import calibrate
from ml.eval.evaluate import evaluate_many, paired_ci
from ml.policies import baselines as B
from ml.sim.airport import run_episode
from ml.sim.scenario import make


def checkin_features(queue=(0.0,) * 4, to_close=(60.0,) * 4, to_arrive=(0.0,) * 4, active=(1, 1, 0, 0)):
    x = np.zeros((4, 10))
    x[:, B.Q] = queue
    x[:, B.TO_CLOSE] = to_close
    x[:, B.TO_ARRIVE] = to_arrive
    x[:, B.ACTIVE] = active
    return x


def test_allocate_splits_the_pool_with_a_minimum_for_every_active_flight():
    counts = B.allocate([1.0, 1.0, 0.0, 0.0], [True, True, False, False])
    assert counts.sum() == 12 and (counts[2:] == 0).all() and (counts[:2] >= 1).all()
    counts = B.allocate([0.0, 0.0, 0.0, 0.0], [True, True, True, True])
    assert counts.tolist() == [3, 3, 3, 3]                  # all-zero weights: equal split
    assert B.allocate([1.0] * 4, [False] * 4).sum() == 0   # nobody active: pool untouched


def test_allocate_follows_the_weights():
    counts = B.allocate([3.0, 1.0, 0.0, 0.0], [True, True, False, False])
    assert counts[0] > counts[1] >= 1
    counts = B.allocate([100.0, 1.0, 0.0, 0.0], [True, True, False, False])
    assert counts[0] > 3 and counts[1] == 1                 # one flight may take most of the pool


def test_static_three_is_the_current_behaviour():
    assert B.StaticThree().act(checkin_features()).tolist() == [3, 3, 0, 0]


def test_required_rate_prefers_the_flight_that_is_falling_behind_its_deadline():
    pol = B.RequiredRate()
    even = pol.act(checkin_features(queue=(10, 10, 0, 0), to_close=(60, 60, 60, 60)))
    urgent = pol.act(checkin_features(queue=(10, 10, 0, 0), to_close=(10, 60, 60, 60)))
    assert even[0] == even[1]
    assert urgent[0] > urgent[1]
    assert B.LongestQueue().act(checkin_features(queue=(20, 5, 0, 0)))[0] > B.LongestQueue().act(
        checkin_features(queue=(20, 5, 0, 0)))[1]
    assert B.EarliestClose().act(checkin_features(to_close=(5, 50, 60, 60)))[0] > 3


def test_levels_round_trip():
    for action in range(81):
        assert B.encode_levels(B.decode_levels(action)) == action


def test_gate_baselines():
    x = np.zeros(10)
    assert not B.NeverHold().act(x)
    assert B.FixedHold(2).act(x)
    x[0] = 2
    assert not B.FixedHold(2).act(x)
    x[1:5] = (1, 1, 1, 0)
    assert B.RemainingHold(3).act(x) and not B.RemainingHold(4).act(x)


def test_paired_ci_brackets_the_mean_difference():
    rng = np.random.default_rng(0)
    a = rng.normal(10, 1, 400)
    b = a + 1 + rng.normal(0, 0.1, 400)
    mean, lo, hi = paired_ci(a, b)
    assert lo < mean < hi
    assert hi < 0 and mean == pytest.approx(-1, abs=0.05)


def test_parallel_and_serial_evaluation_agree():
    jobs = [("checkin", B.StaticThree(), range(1000, 1004), "nominal"),
            ("gate", B.RemainingHold(3), range(1000, 1004), "heavy")]
    serial = evaluate_many(jobs, workers=1)
    parallel = evaluate_many(jobs, workers=2, chunk=1)
    assert serial == parallel


def test_event_log_round_trip(tmp_path):
    a = run_episode(make(2), log=True)
    path = tmp_path / "run.csv"
    rows = a.write_log(str(path))
    log = calibrate.read_log(str(path))
    assert len(log["t"]) == rows
    mem = calibrate.surrogate_log(a)
    for key in ("ev", "pax", "flight", "stage", "lane"):
        assert np.array_equal(log[key], mem[key])
    assert np.allclose(log["t"], mem["t"], atol=1e-3)
    dep, n = calibrate.schedule(log)
    assert np.array_equal(dep, (a.scenario.f_T / 60).astype(int))
    assert np.array_equal(n, a.scenario.f_N)
    st = calibrate.stats(log)
    m = a.metrics()["stages"]
    for name in ("CHECKIN", "PASSPORT", "SECURITY", "BOARDING"):
        assert st[f"wait_{name}"] == pytest.approx(m[name]["mean_wait_min"], rel=1e-4)   # ms rounding
        assert st[f"longest_{name}"] == m[name]["max_lane_length"]
        assert st[f"length_{name}"] == pytest.approx(m[name]["mean_length"], rel=1e-4)


def test_statistics_name_passengers_by_flight_and_number():
    # C numbers passengers per flight (passenger_t.id is a uint8_t): renumbering the surrogate's
    # run-unique ids within each flight must not change the statistics
    a = run_episode(make(2), log=True)
    log = calibrate.surrogate_log(a)
    renumbered = dict(log)
    pax = log["pax"].copy()
    for f in np.unique(log["flight"]):
        rows = (log["flight"] == f) & (pax >= 0)
        ids = np.unique(pax[rows])
        pax[rows] = np.searchsorted(ids, pax[rows])
    renumbered["pax"] = pax
    assert calibrate.stats(renumbered) == calibrate.stats(log)


def test_calibration_accepts_the_surrogate_and_rejects_slower_service():
    assert calibrate.main(["--self-test", "--self-test-logs", "8", "--runs", "25"]) == 0
    assert calibrate.main(["--self-test", "--self-test-logs", "8", "--runs", "25",
                           "--service-factor", "1.3"]) == 1
