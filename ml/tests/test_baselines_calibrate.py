"""Baseline policies, paired comparisons, the event log and the calibration script."""

import numpy as np
import pytest

from ml.eval import calibrate
from ml.eval.evaluate import evaluate_many, paired_ci
from ml.policies import baselines as B
from ml.sim.airport import run_episode
from ml.sim.scenario import make


def test_erlang_c_known_values():
    assert B.erlang_c(1, 0.5) == pytest.approx(0.5)            # M/M/1: P(wait) = rho
    assert B.erlang_c(2, 1.0) == pytest.approx(1.0 / 3.0)
    assert B.erlang_c(3, 3.0) == 1.0                            # overloaded
    assert B.erlang_c(4, 0.0) == 0.0


def stage_features(queue=0.0, open_=6, upstream_busy=0.0):
    x = np.zeros(9)
    x[0] = queue
    x[2] = open_
    x[4] = upstream_busy
    return x


def test_erlang_c_staffing_grows_with_load_and_backlog():
    pol = B.ErlangC("passport", target_min=3.0, max_prob=0.1, clear_min=15.0)
    ks = [pol.act(stage_features(upstream_busy=b)) for b in range(0, 13)]
    assert ks == sorted(ks) and ks[0] == 1 and ks[-1] == 6
    assert pol.act(stage_features(queue=60, upstream_busy=2)) > pol.act(stage_features(
        upstream_busy=2))


def test_threshold_has_hysteresis():
    pol = B.Threshold("checkin", high=3.0, low=1.0)
    x = np.zeros(9)
    x[2] = 2
    x[0] = 7                    # 3.5 per lane: open one more
    assert pol.act(x) == 3
    x[0] = 4                    # 2 per lane: keep
    assert pol.act(x) == 2
    x[0] = 1                    # 0.5 per lane: close one
    assert pol.act(x) == 1
    with pytest.raises(ValueError):
        B.Threshold("checkin", 1.0, 1.0)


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
    jobs = [("passport", B.AllOpen("passport"), range(1000, 1004), "nominal"),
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
