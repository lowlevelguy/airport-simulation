"""Training of a gate-hold policy (milestone M3): policy search, Q-learning or dynamic programming.

  python -m ml.train.gate --method dp --seed 0 [--steps 200000]

All three learn from GateHoldEnv with the same budget of environment steps (plan section 5) and
record a learning curve; the final policy is evaluated on the 200 validation scenarios deciding
every flight's gate, like the baselines. Writes result.json to ml/runs/gate/hold/<method>/<tag>/
seed<k>.

  search      cross-entropy search over LinearGate (11 parameters): population 24, elite 6,
              40 episodes per candidate on common seeds, start at "never hold"
  qlearning   tabular Q-learning on the coarse state of ml.policies.learned.gate_state():
              epsilon-greedy from 1 to 0.05 over half the budget, step size 0.1, no discount
  dp          value iteration on the same coarse state, with the transition table and rewards
              estimated from rollouts of the surrogate (behaviour: hold with probability 0.8,
              so long holds are visited). Holding increases the minutes held, so the coarse
              state graph has no cycles and backward induction is exact for the table.
"""

import argparse
import time

import numpy as np

from ..policies.learned import GATE_STATES, HELD, LinearGate, TableGate, gate_state
from ..sim.envs import GateHoldEnv
from ..sim.features import GATE_SCALE
from ..sim.seeds import TRAIN
from .common import Curve, final_eval, run_dir, write_result

CURVE_POINTS = 20


def _raw(obs):
    """Raw features back from an observation (counts, so rounded: float32 scaling is inexact)."""
    return np.rint(np.asarray(obs, dtype=np.float64) * GATE_SCALE)


def train_search(seed, steps, curve, pop=24, elite=6, episodes=40):
    env = GateHoldEnv(seeds=TRAIN)
    dim = 1 + env.observation_space.shape[0]
    rng = np.random.default_rng(seed)
    mean = np.zeros(dim)
    mean[0] = -1.0                      # never hold
    std = np.ones(dim)
    used = 0
    every = max(steps // CURVE_POINTS, 1)
    next_eval = 0
    while used < steps:
        if used >= next_eval:
            curve.add(used, LinearGate(mean))
            next_eval += every
        cand = mean + std * rng.standard_normal((pop, dim))
        ep_seeds = [int(x) for x in rng.integers(0, 2**31 - 1, size=episodes)]
        scores = np.zeros(pop)
        for i, c in enumerate(cand):
            total = 0.0
            for es in ep_seeds:
                obs, _ = env.reset(seed=es)
                done = False
                while not done:
                    hold = c[0] + float(np.dot(c[1:], obs)) > 0.0
                    obs, r, done, _, _ = env.step(int(hold))
                    total += r
                    used += 1
            scores[i] = total / episodes
        best = np.argsort(scores)[-elite:]
        mean = cand[best].mean(axis=0)
        std = cand[best].std(axis=0) + 0.3 * max(0.0, 1.0 - used / steps) + 0.02
    curve.add(used, LinearGate(mean))
    return LinearGate(mean), {"params": mean.tolist(), "steps_used": used}


def train_qlearning(seed, steps, curve, alpha=0.1, eps_end=0.05):
    env = GateHoldEnv(seeds=TRAIN)
    rng = np.random.default_rng(seed)
    q = np.zeros((GATE_STATES, 2))
    used = 0
    every = max(steps // CURVE_POINTS, 1)
    next_eval = 0
    episode = 0
    while used < steps:
        if used >= next_eval:
            curve.add(used, TableGate(q.copy()))
            next_eval += every
        obs, _ = env.reset(seed=int(seed * 1_000_003 + episode))
        episode += 1
        s = gate_state(_raw(obs))
        done = False
        while not done:
            eps = max(eps_end, 1.0 - (1.0 - eps_end) * used / (0.5 * steps))
            a = int(rng.integers(2)) if rng.random() < eps else int(q[s, 1] > q[s, 0])
            obs, r, done, _, _ = env.step(a)
            used += 1
            target = r
            if not done:
                s2 = gate_state(_raw(obs))
                target += q[s2].max()
            q[s, a] += alpha * (target - q[s, a])
            if not done:
                s = s2
    curve.add(used, TableGate(q.copy()))
    return TableGate(q), {"q": q.tolist(), "steps_used": used, "episodes": episode}


def solve_table(n_sa, r_sum, n_next):
    """Backward induction over the minutes held. Unvisited actions are never chosen."""
    q = np.full((GATE_STATES, 2), -1e9)
    v = np.zeros(GATE_STATES)
    for held in range(HELD - 1, -1, -1):
        for s in range(held, GATE_STATES, HELD):
            for a in (0, 1):
                if n_sa[s, a] > 0:
                    q[s, a] = r_sum[s, a] / n_sa[s, a]
                    if a == 1:
                        q[s, a] += np.dot(n_next[s], v) / n_sa[s, a]
            if n_sa[s].sum() == 0:
                q[s, 0] = 0.0           # never seen: close (the current behaviour)
            v[s] = q[s].max()
    return q


def train_dp(seed, steps, curve, p_hold=0.8):
    env = GateHoldEnv(seeds=TRAIN)
    rng = np.random.default_rng(seed)
    n_sa = np.zeros((GATE_STATES, 2))
    r_sum = np.zeros((GATE_STATES, 2))
    n_next = np.zeros((GATE_STATES, GATE_STATES))    # hold transitions to a non-terminal state
    used = 0
    every = max(steps // CURVE_POINTS, 1)
    next_eval = 0
    episode = 0
    while used < steps:
        if used >= next_eval:
            curve.add(used, TableGate(solve_table(n_sa, r_sum, n_next)))
            next_eval += every
        obs, _ = env.reset(seed=int(seed * 1_000_003 + episode))
        episode += 1
        s = gate_state(_raw(obs))
        done = False
        while not done:
            a = int(rng.random() < p_hold)
            obs, r, done, _, _ = env.step(a)
            used += 1
            n_sa[s, a] += 1
            r_sum[s, a] += r
            if not done:
                s2 = gate_state(_raw(obs))
                n_next[s, s2] += 1
                s = s2
    q = solve_table(n_sa, r_sum, n_next)
    curve.add(used, TableGate(q))
    return TableGate(q), {"q": q.tolist(), "visits": n_sa.tolist(), "steps_used": used,
                          "episodes": episode}


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--method", choices=("search", "qlearning", "dp"), required=True)
    ap.add_argument("--seed", type=int, default=0)
    ap.add_argument("--steps", type=int, default=200_000)
    ap.add_argument("--tag", default="default")
    ap.add_argument("--out", default="ml/runs")
    args = ap.parse_args(argv)

    out = run_dir(f"{args.out}/gate", "hold", args.method, args.seed, args.tag)
    curve = Curve("gate")
    started = time.time()
    train = {"search": train_search, "qlearning": train_qlearning, "dp": train_dp}[args.method]
    policy, extra = train(args.seed, args.steps, curve)
    train_s = time.time() - started - curve.eval_time
    final = final_eval("gate", policy)
    result = {"decision": "gate", "method": args.method, "seed": args.seed, "tag": args.tag,
              "budget_steps": args.steps, "train_seconds": round(train_s, 1),
              "curve": curve.points, "final": final, **extra}
    write_result(out, result)
    print(f"done: gate {args.method} seed {args.seed}: validation cost {final['decision']:.1f}, "
          f"{train_s:.0f} s of training", flush=True)


if __name__ == "__main__":
    main()
