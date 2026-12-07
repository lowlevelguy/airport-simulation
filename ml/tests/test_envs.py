"""The gymnasium environments: API conformance, returns equal to the decision costs, seeding."""

import numpy as np
import pytest
from gymnasium.utils.env_checker import check_env

from ml.policies.baselines import AllOpen
from ml.sim import core
from ml.sim.airport import run_episode
from ml.sim.envs import CheckinStaffingEnv, GateHoldEnv, StageStaffingEnv
from ml.sim.scenario import make

ENVS = [CheckinStaffingEnv, lambda: StageStaffingEnv("passport"),
        lambda: StageStaffingEnv("security"), GateHoldEnv]


@pytest.mark.parametrize("make_env", ENVS)
def test_gymnasium_api(make_env):
    check_env(make_env(), skip_render_check=True)


def rollout(env, seed, actions=None):
    obs, info = env.reset(seed=seed)
    total = 0.0
    steps = 0
    done = False
    rng = np.random.default_rng(seed)
    while not done:
        assert env.observation_space.contains(obs)
        a = env.action_space.n - 1 if actions == "max" else int(rng.integers(env.action_space.n))
        obs, r, done, truncated, _ = env.step(a)
        assert not truncated
        total += r
        steps += 1
    return total, steps, info


def test_checkin_return_is_minus_its_cost():
    env = CheckinStaffingEnv()
    for seed in range(3):
        ret, steps, _ = rollout(env, seed)
        assert steps == 120                          # T-180 .. T-61, one a minute
        assert ret == pytest.approx(-env.airport.decision_cost("checkin"))


class _OneLane:
    def act(self, x):
        return 1


def test_checkin_episode_drains_the_slower_robust_services():
    # One lane in the robust kind: services up to 1.2 x 5 x 300 s, longer than the nominal drain.
    # The return must match a plain run of the same one-flight scenario to its end
    env = CheckinStaffingEnv(kind="robust")
    for seed in range(40):
        env.reset(seed=seed)
        ret = 0.0
        done = False
        while not done:
            _, r, done, _, _ = env.step(0)
            ret += r
        plain = run_episode(env.airport.scenario, staffing={"checkin": _OneLane()})
        assert -ret == pytest.approx(plain.decision_cost("checkin"))


@pytest.mark.parametrize("stage", ["passport", "security"])
def test_stage_return_is_minus_its_cost_and_all_open_matches_the_runner(stage):
    env = StageStaffingEnv(stage)
    ret, _, info = rollout(env, 0)
    assert ret == pytest.approx(-env.airport.decision_cost(stage))
    # Always the top action is the current behaviour: the same cost as a plain run
    ret, _, info = rollout(env, 1, actions="max")
    plain = run_episode(make(info["scenario_seed"]), staffing={stage: AllOpen(stage)})
    assert -ret == pytest.approx(plain.decision_cost(stage))


def test_gate_return_is_minus_the_flight_cost():
    env = GateHoldEnv()
    for seed in range(10):
        ret, steps, _ = rollout(env, seed)
        cnt = env.airport.s.f_cnt[env.target]
        cost = 60 * cnt[core.FC_MISSED_FINAL] + cnt[core.FC_HOLD] * cnt[core.FC_ABOARD]
        assert ret == pytest.approx(-cost)
        assert steps == min(cnt[core.FC_HOLD] + 1, 10)


def test_gate_closing_at_once_matches_the_plain_run():
    env = GateHoldEnv()
    env.reset(options={"scenario_seed": 1001, "flight": 2})
    _, r, done, _, _ = env.step(0)
    assert done
    plain = run_episode(make(1001))
    assert -r == pytest.approx(60 * plain.metrics()["flights"][2]["missed_gate"])


def test_reset_seed_reproduces_an_episode():
    for make_env in ENVS:
        a = rollout(make_env(), 7)
        b = rollout(make_env(), 7)
        assert a == b
