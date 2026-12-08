"""The surrogate's core: hand-checked timelines, the C stage rules, staffing, gate holds,
conservation, determinism and a queueing-theory check."""

import math

import numpy as np
import pytest

from ml.policies.baselines import ACTIVE, FixedHold, allocate
from ml.sim import core
from ml.sim.airport import LOG_NAMES, Airport, run_episode
from ml.sim.params import (CHECKIN_LANES, LANE_BOARDING0, LANE_PASSPORT0, LANE_SECURITY0,
                           UNIT_PASSPORT, ModelParams)
from ml.sim.scenario import KINDS, PULLS_MAX, Scenario, make

MIN = 60.0
T = 180 * MIN                   # the one flight's departure: check-in opens at t = 0
FAST = (300.0, 180.0, 20.0, 10.0)


def scenario(arrivals, services, keys=None, pulls=(), params=ModelParams()):
    k = len(arrivals)
    f_pulls = np.full((1, PULLS_MAX), np.inf)
    f_pulls[0, :len(pulls)] = pulls
    return Scenario(seed=0, kind="custom", params=params, f_T=np.array([T]),
                    f_N=np.array([k]), f_pulls=f_pulls, p_flight=np.zeros(k, np.int64),
                    p_arrival=np.array(arrivals, float), p_service=np.array(services, float),
                    p_key=np.array(keys if keys is not None else np.arange(k), float))


def starts(a, first_lane, lanes):
    """{passenger: (time, lane within the stage)} of SERVICE_START events in a stage."""
    s = a.s
    out = {}
    for i in range(int(s.si[core.SI_LOG_N])):
        lane = s.lg_lane[i]
        if LOG_NAMES[s.lg_type[i]] == "SERVICE_START" and first_lane <= lane < first_lane + lanes:
            out[int(s.lg_pax[i])] = (float(s.lg_t[i]), int(lane - first_lane))
    return out


def test_hand_checked_timeline_and_the_c_router():
    # The C router counts only queued passengers, not the one in service, and breaks ties to the
    # lowest lane: the second passenger joins the busy lane 0 behind the first
    a = run_episode(scenario([100, 110, 120], [FAST] * 3, keys=[2, 0, 1],
                             pulls=[8000, 8100, 8200]), log=True)
    assert starts(a, 0, 12) == {0: (100.0, 0), 1: (400.0, 0), 2: (120.0, 1)}
    assert starts(a, LANE_PASSPORT0, 6) == {0: (400.0, 0), 2: (580.0, 0), 1: (760.0, 0)}
    # Shuffled at T-50 by key (p1, p2, p0), pulled at 8000/8100/8200, served from T-40 = 8400
    assert starts(a, LANE_BOARDING0, 4) == {1: (8400.0, 0), 2: (8410.0, 0), 0: (8420.0, 0)}
    c = a.costs()
    assert (c["boarded"], c["missed"]) == (3, 0)
    assert c["wait_checkin"] == pytest.approx(290.0 / MIN)
    assert c["wait_passport"] == pytest.approx((160.0 + 60.0) / MIN)


def test_a_passenger_still_queued_at_check_in_close_misses():
    # Both join lane 0; the second is taken after T-60 and sent away (SDD-08)
    a = run_episode(scenario([T - 3660, T - 3630], [FAST] * 2))
    assert a.s.p_state.tolist() == [core.PS_BOARDED, core.PS_MISSED_CI]
    c = a.costs()
    assert (c["missed_checkin"], c["missed_gate"], c["boarded"]) == (1, 0, 1)


def test_the_feeder_leftovers_miss_and_a_hold_does_not_create_pulls():
    sc = scenario([100, 200, 300], [FAST] * 3, pulls=[8000])
    a = run_episode(sc)
    # One pull at 8000, one last pull at the close (T-15), the third passenger misses
    c = a.costs()
    assert (c["boarded"], c["missed_gate"], c["delay"]) == (2, 1, 0.0)

    a = Airport(sc, gate_external=True)
    for due in (T - 15 * MIN, T - 14 * MIN, T - 13 * MIN):
        assert a.run_until(math.inf) == core.RUN_GATE_DECISION
        assert a.now == due
        if due < T - 13 * MIN:
            a.hold(0)
    a.close(0)
    cnt = a.s.f_cnt[0]
    assert (cnt[core.FC_HOLD], cnt[core.FC_ABOARD], cnt[core.FC_MISSED_FINAL]) == (2, 2, 1)
    assert a.run_until(math.inf) == core.RUN_DONE
    assert a.costs()["delay"] == 4.0          # 2 minutes times 2 aboard


def test_the_gate_closes_by_itself_at_the_maximum_hold():
    a = Airport(scenario([100], [FAST], pulls=[8000]), gate_external=True)
    holds = 0
    while a.run_until(math.inf) == core.RUN_GATE_DECISION:
        a.hold(0)
        holds += 1
    assert holds == ModelParams().max_hold_min
    assert a.s.f_cnt[0, core.FC_HOLD] == 10
    assert a.s.f_phase[0] == core.FP_CLOSED


def test_a_passenger_clearing_security_after_the_close_misses_at_the_gate():
    slow = (300.0, 4000.0, 20.0, 10.0)      # in passport control when the gate closes
    a = run_episode(scenario([T - 3700], [slow]))
    c = a.costs()
    assert (c["missed_gate"], c["missed_upstream"], c["boarded"]) == (1, 1, 0)
    assert a.s.p_state[0] == core.PS_MISSED_GATE


def test_one_open_lane_takes_every_passenger_and_is_the_only_one_staffed():
    a = Airport(make(3))
    a.set_open(UNIT_PASSPORT, 1)
    a.run_until(math.inf)
    served = a.s.l_served[LANE_PASSPORT0:LANE_SECURITY0]
    assert served[0] == a.scenario.passengers - a.costs()["missed_checkin"]
    assert served[1:].sum() == 0
    assert a.costs()["lanes_passport"] == pytest.approx(a.now / MIN)


def test_a_closed_lane_takes_no_one_and_drains_what_it_holds():
    a = Airport(make(5, "heavy"), log=True)
    a.run_until(140 * MIN)
    s = a.s
    held = np.array([s.l_len[LANE_PASSPORT0 + i] + (s.l_busy[LANE_PASSPORT0 + i] >= 0)
                     for i in range(6)])
    assert held[1:].sum() > 0, "the scenario should have passport lanes 1..5 in use"
    t_close = a.now
    a.set_open(UNIT_PASSPORT, 1)
    a.run_until(math.inf)
    for i in range(int(s.si[core.SI_LOG_N])):
        if s.lg_t[i] > t_close and LOG_NAMES[s.lg_type[i]] == "ENQUEUE":
            assert not (LANE_PASSPORT0 + 1 <= s.lg_lane[i] < LANE_SECURITY0)
    # A closed lane costs until it has served what it held (a service is at most 5 x 3 min)
    for i in range(1, 6):
        assert s.l_open[LANE_PASSPORT0 + i] == 0
        assert s.l_staffed[LANE_PASSPORT0 + i] <= t_close + held[i] * 5 * 180.0


def test_all_open_shared_lanes_cost_their_count_times_the_run():
    a = run_episode(make(7))
    c = a.costs()
    assert c["lanes_security"] == pytest.approx(4 * a.now / MIN)
    assert c["lanes_passport"] == pytest.approx(6 * a.now / MIN)


class RandomAllocation:
    def __init__(self, seed):
        self.rng = np.random.default_rng(seed)

    def act(self, x):
        x = np.asarray(x)
        return allocate(self.rng.random(x.shape[0]), x[:, ACTIVE] > 0.5)


class _OneLane:
    """Every active flight gets exactly one pool lane."""

    def act(self, x):
        x = np.asarray(x)
        return np.where(x[:, ACTIVE] > 0.5, 1, 0)


class RandomHold:
    def __init__(self, seed):
        self.rng = np.random.default_rng(seed)

    def act(self, x):
        return bool(self.rng.random() < 0.5)


@pytest.mark.parametrize("kind", KINDS)
@pytest.mark.parametrize("seed", [0, 1])
def test_every_passenger_is_accounted_for(kind, seed):
    a = run_episode(make(seed, kind),
                    staffing={"checkin": RandomAllocation(seed)},
                    gate=RandomHold(seed))
    s = a.s
    assert a.done
    terminal = (core.PS_BOARDED, core.PS_MISSED_CI, core.PS_MISSED_GATE)
    assert np.isin(s.p_state, terminal).all()
    cnt = s.f_cnt
    assert (cnt[:, core.FC_ARRIVED] == s.f_N).all()
    assert (cnt[:, core.FC_ARRIVED] == cnt[:, core.FC_CHECKED_IN] + cnt[:, core.FC_MISSED_CI]).all()
    assert (cnt[:, core.FC_CHECKED_IN]
            == cnt[:, core.FC_BOARDED] + cnt[:, core.FC_MISSED_GATE]).all()
    # The outcome known at the close is the outcome
    assert (cnt[:, core.FC_ABOARD] == cnt[:, core.FC_BOARDED]).all()
    assert (cnt[:, core.FC_MISSED_FINAL] == cnt[:, core.FC_MISSED_GATE]).all()
    assert (s.f_loc[:, :5] == 0).all()
    assert (s.l_len == 0).all() and (s.l_busy == -1).all()
    assert (cnt[:, core.FC_HOLD] <= 10).all()


def test_same_seed_same_episode():
    def pols():
        return {"checkin": RandomAllocation(4)}
    a = run_episode(make(11), staffing=pols(), gate=RandomHold(1))
    b = run_episode(make(11), staffing=pols(), gate=RandomHold(1))
    assert a.costs() == b.costs()
    assert a.metrics() == b.metrics()


def _overlapping_flights_share_a_group(a) -> list:
    """Pairs of flights whose [check-in open, gate close] intervals overlap and that were given the
    same check-in group and gate."""
    s = a.s
    p = a.model
    start = s.f_T - p.checkin_open
    close = s.f_T - p.gate_close + 60.0 * s.f_cnt[:, core.FC_HOLD]
    out = []
    for i in range(len(start)):
        for j in range(i + 1, len(start)):
            if start[j] < close[i] and start[i] < close[j] and s.f_group[i] == s.f_group[j]:
                out.append((i, j))
    return out


@pytest.mark.parametrize("kind", ["heavy", "nominal"])
def test_flights_never_share_a_group_even_at_the_longest_holds(kind):
    # A gate held to the maximum closes at the instant the flight four places later may open its
    # check-in (scenario spacing): the close must free the group first
    for seed in range(20):
        a = Airport(make(seed, kind), gate_external=True)
        while a.run_until(math.inf) == core.RUN_GATE_DECISION:
            a.hold(a.pending_flight)
        assert _overlapping_flights_share_a_group(a) == []
        assert (a.s.f_cnt[:, core.FC_HOLD] == a.model.max_hold_min).all()


def test_checkin_misses_do_not_depend_on_the_gate_policy():
    for kind in ("heavy", "nominal"):
        for seed in range(10):
            scen = make(seed, kind)
            on_time = run_episode(scen).s.f_cnt[:, core.FC_MISSED_CI].copy()
            longest = run_episode(scen, gate=FixedHold(ModelParams().max_hold_min))
            assert np.array_equal(longest.s.f_cnt[:, core.FC_MISSED_CI], on_time)


def test_one_lane_matches_the_pollaczek_khinchine_mean_wait():
    # One check-in lane, Poisson arrivals at 0.1 per minute, service exponential with mean 5
    # minutes capped at 25 (as the C random_exp() caps it): rho about 0.5
    params = ModelParams(checkin_open=40000 * MIN, checkin_close=10 * MIN, lineup=5 * MIN,
                         boarding_open=4 * MIN, gate_close=3 * MIN)
    rng = np.random.default_rng(12345)
    arrivals = np.cumsum(rng.exponential(10 * MIN, size=4200))
    arrivals = arrivals[arrivals < 39000 * MIN]
    k = len(arrivals)
    mean = 300.0
    svc = np.ones((k, 4))
    svc[:, 0] = np.maximum(np.ceil(np.minimum(rng.exponential(mean, k), 5 * mean) / 0.5), 1) * 0.5
    sc = Scenario(seed=0, kind="custom", params=params, f_T=np.array([40000 * MIN]),
                  f_N=np.array([k]), f_pulls=np.full((1, PULLS_MAX), np.inf),
                  p_flight=np.zeros(k, np.int64), p_arrival=arrivals, p_service=svc,
                  p_key=np.arange(k, dtype=float))
    a = run_episode(sc, staffing={"checkin": _OneLane()}, model=params)
    measured = a.metrics()["stages"]["CHECKIN"]["mean_wait_min"]
    lam = 0.1
    m1 = mean / MIN * (1 - math.exp(-5))                       # E[min(X, 5m)], minutes
    m2 = 2 * (mean / MIN) ** 2 * (1 - 6 * math.exp(-5))       # E[min(X, 5m)^2]
    expected = lam * m2 / (2 * (1 - lam * m1))
    assert measured == pytest.approx(expected, rel=0.10)


def test_the_pool_gives_one_flight_more_than_three_lanes_and_none_below_one():
    # The allocation the old per-group model could not express: one flight takes the whole pool
    a = Airport(scenario([100, 200, 300], [FAST] * 3))
    a.run_until(150)
    f = int(a.s.g_flight[0])
    a.set_allocation([CHECKIN_LANES, 0, 0, 0])
    opened = ((a.s.l_flight[:CHECKIN_LANES] == f) & (a.s.l_open[:CHECKIN_LANES] == 1)).sum()
    assert opened == CHECKIN_LANES > 3
    a.set_allocation([1, 0, 0, 0])
    opened = ((a.s.l_flight[:CHECKIN_LANES] == f) & (a.s.l_open[:CHECKIN_LANES] == 1)).sum()
    assert opened == 1
