"""The gymnasium environments: API conformance, returns equal to the decision costs, seeding."""

import numpy as np
import pytest
from gymnasium.utils.env_checker import check_env

from ml.policies.baselines import ACTIVE, allocate
from ml.sim import core
from ml.sim.airport import run_episode
from ml.sim.envs import CheckinAllocationEnv, GateHoldEnv
from ml.sim.scenario import make

ENVS = [CheckinAllocationEnv, GateHoldEnv]


@pytest.mark.parametrize("make_env", ENVS)
def test_gymnasium_api(make_env):
    check_env(make_env(), skip_render_check=True)


def rollout(env, seed, actions=None):
    obs, info = env.reset(seed=seed)
    total = 0.0
    done = False
    rng = np.random.default_rng(seed)
    while not done:
        assert env.observation_space.contains(obs)
        a = env.action_space.n - 1 if actions == "max" else int(rng.integers(env.action_space.n))
        obs, r, done, truncated, _ = env.step(a)
        assert not truncated
        total += r
    return total, info


def test_checkin_return_is_minus_its_cost():
    env = CheckinAllocationEnv()
    for seed in range(3):
        ret, _ = rollout(env, seed)
        assert ret == pytest.approx(-env.airport.decision_cost("checkin"))


class _EqualSplit:
    """The all-zero-levels action: every active flight gets an equal share of the pool."""

    def act(self, x):
        x = np.asarray(x)
        return allocate(np.zeros(x.shape[0]), x[:, ACTIVE] > 0.5)


@pytest.mark.parametrize("kind", ["nominal", "robust"])
def test_checkin_zero_levels_match_the_runner(kind):
    # Level 0 everywhere still allocates (equal split, min 1), so the env's return must match a
    # plain run of the same scenario under the equal-split policy, drain included
    env = CheckinAllocationEnv(kind=kind)
    for seed in range(3):
        env.reset(seed=seed)
        ret = 0.0
        done = False
        while not done:
            _, r, done, _, _ = env.step(0)
            ret += r
        plain = run_episode(env.airport.scenario, staffing={"checkin": _EqualSplit()})
        assert -ret == pytest.approx(plain.decision_cost("checkin"))


def test_gate_return_is_minus_the_flight_cost():
    env = GateHoldEnv()
    for seed in range(10):
        ret, _ = rollout(env, seed)
        cnt = env.airport.s.f_cnt[env.target]
        cost = 60 * cnt[core.FC_MISSED_FINAL] + cnt[core.FC_HOLD] * cnt[core.FC_ABOARD]
        assert ret == pytest.approx(-cost)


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
