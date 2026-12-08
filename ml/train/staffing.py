"""Training of a check-in allocation policy (milestone M2): policy search, DQN or PPO.

  python -m ml.train.staffing --method ppo --seed 0 [--steps 2000000]

The decision (plan section 4.1) is the split of the 12-lane check-in pool among the flights in
their check-in windows, every minute. Every method decides through the same allocator
(ml.policies.baselines.allocate): policy search scores each flight exp(b + w . x), quantised to a
priority level 0..2 like the SB3 actions. Every method gets the same budget of environment steps
(plan section 5); the learning curve (cost on 20 validation scenarios against steps) is recorded
along the way, and the final policy is evaluated on the 200 validation scenarios as a
whole-scenario policy, like the baselines (ml.eval.baselines). Writes result.json (and model.zip
for DQN and PPO) to ml/runs/staffing/checkin/<method>/<tag>/seed<k>.

Methods and their default hyperparameters (one trial; tuning trials get other --tag values):
  cem   cross-entropy policy search over LinearAllocation (11 parameters): population 24, elite
        6, 2 episodes per candidate on common seeds, start at equal priorities
  dqn   stable-baselines3 DQN, network 64-64, replay 200k, learning starts 20k, batch 128,
        gamma 0.995, target update 2000, exploration 30 % of the budget down to 2 %
  ppo   stable-baselines3 PPO, network 64-64, 8 environments x 1024 steps, batch 256, 10
        epochs, gamma 0.995, GAE 0.95, entropy 0.01
Rewards are scaled by 0.1 for the networks (costs per minute are of order 1 to 60).
"""

import argparse
import time

import numpy as np

from ..policies.baselines import encode_levels
from ..policies.learned import LinearAllocation, NetworkPolicy
from ..sim.envs import CheckinAllocationEnv
from ..sim.features import SCALES
from ..sim.params import GROUPS
from ..sim.seeds import TRAIN
from .common import Curve, final_eval, run_dir, write_result

DECISION = "checkin"
REWARD_SCALE = 0.1
CURVE_POINTS = 20


def make_env():
    return CheckinAllocationEnv(seeds=TRAIN)


def _raw(obs):
    """Scaled flat env observation -> raw features [slot, feature]."""
    scale = np.tile(SCALES[DECISION], GROUPS)
    return (np.asarray(obs, dtype=np.float64) * scale).reshape(GROUPS, -1)


def train_cem(seed, steps, curve, pop=24, elite=6, episodes=2):
    env = make_env()
    dim = 1 + SCALES[DECISION].shape[0]
    rng = np.random.default_rng(seed)
    mean = np.zeros(dim)
    std = np.ones(dim)
    used = 0
    every = max(steps // CURVE_POINTS, 1)
    next_eval = 0
    iteration = 0
    while used < steps:
        if used >= next_eval:
            curve.add(used, LinearAllocation(mean))
            next_eval += every
        cand = mean + std * rng.standard_normal((pop, dim))
        ep_seeds = [int(x) for x in rng.integers(0, 2**31 - 1, size=episodes)]
        scores = np.zeros(pop)
        for i, c in enumerate(cand):
            policy = LinearAllocation(c)
            total = 0.0
            for es in ep_seeds:
                obs, _ = env.reset(seed=es)   # the same scenario for every candidate
                done = False
                while not done:
                    obs, r, done, _, _ = env.step(encode_levels(policy.levels(_raw(obs))))
                    total += r
                    used += 1
            scores[i] = total / episodes
        best = np.argsort(scores)[-elite:]
        mean = cand[best].mean(axis=0)
        floor = 0.5 * max(0.0, 1.0 - used / steps) + 0.02   # extra noise, decaying
        std = cand[best].std(axis=0) + floor
        iteration += 1
    curve.add(used, LinearAllocation(mean))
    return LinearAllocation(mean), {"params": mean.tolist(), "iterations": iteration,
                                    "steps_used": used}


# Checkpoint every ~200k timesteps (25k callback calls: 1 env for DQN, 8 for PPO): long runs
# on shared/remote machines must survive a session dying, and the launcher then resumes the
# run from its latest checkpoint instead of starting over.
CHECKPOINT_SAVE_FREQ = 25_000


def _latest_checkpoint(out):
    import glob
    import re

    best, best_steps = None, -1
    for path in glob.glob(f"{out}/checkpoints/model_*_steps.zip"):
        match = re.search(r"model_(\d+)_steps\.zip$", path)
        if match and int(match.group(1)) > best_steps:
            best, best_steps = path, int(match.group(1))
    return best, best_steps


def train_sb3(method, seed, steps, curve, out):
    import os

    import torch
    from gymnasium.wrappers import TransformReward
    from stable_baselines3 import DQN, PPO
    from stable_baselines3.common.callbacks import BaseCallback, CheckpointCallback
    from stable_baselines3.common.env_util import make_vec_env

    torch.set_num_threads(1)

    class CurveCallback(BaseCallback):
        def __init__(self, start_at=0):
            super().__init__()
            self.every = max(steps // CURVE_POINTS, 1)
            self.next = start_at

        def _on_step(self) -> bool:
            if self.num_timesteps >= self.next:
                curve.add(self.num_timesteps, NetworkPolicy(DECISION, self.model))
                self.next += self.every
            return True

    def env_fn():
        return TransformReward(make_env(), lambda r: r * REWARD_SCALE)

    net = dict(net_arch=[64, 64])
    checkpoint, checkpoint_steps = _latest_checkpoint(out)
    if method == "ppo":
        vec = make_vec_env(env_fn, n_envs=8, seed=seed)
        hp = dict(n_steps=1024, batch_size=256, n_epochs=10, learning_rate=3e-4, gamma=0.995,
                  gae_lambda=0.95, ent_coef=0.01, clip_range=0.2)
        algo = PPO
    else:
        vec = make_vec_env(env_fn, n_envs=1, seed=seed)
        hp = dict(learning_rate=5e-4, buffer_size=200_000, learning_starts=20_000, batch_size=128,
                  gamma=0.995, train_freq=4, gradient_steps=1, target_update_interval=2000,
                  exploration_fraction=0.3, exploration_final_eps=0.02)
        algo = DQN

    callbacks = []
    if checkpoint is not None and checkpoint_steps < steps:
        model = algo.load(checkpoint, env=vec)
        print(f"resuming from checkpoint at {model.num_timesteps} steps: {checkpoint}", flush=True)
        remaining = steps - int(model.num_timesteps)
        reset = False
    elif checkpoint is not None:
        model = algo.load(checkpoint, env=vec)
        print(f"checkpoint already at budget ({checkpoint_steps} steps)", flush=True)
        remaining = 0
        reset = False
    else:
        model = algo("MlpPolicy", vec, seed=seed, device="cpu", policy_kwargs=net, verbose=0, **hp)
        remaining = steps
        reset = True

    os.makedirs(f"{out}/checkpoints", exist_ok=True)
    callbacks.append(CheckpointCallback(save_freq=CHECKPOINT_SAVE_FREQ,
                                        save_path=f"{out}/checkpoints",
                                        name_prefix="model", verbose=0))
    callbacks.append(CurveCallback(start_at=int(model.num_timesteps)))
    if remaining > 0:
        model.learn(total_timesteps=remaining, callback=callbacks,
                    reset_num_timesteps=reset)
    curve.add(model.num_timesteps, NetworkPolicy(DECISION, model))
    model.save(f"{out}/model.zip")
    hp["net_arch"] = [64, 64]
    hp["reward_scale"] = REWARD_SCALE
    return NetworkPolicy(DECISION, model), {"hyperparameters": hp,
                                            "steps_used": model.num_timesteps}


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--method", choices=("cem", "dqn", "ppo"), required=True)
    ap.add_argument("--seed", type=int, default=0)
    ap.add_argument("--steps", type=int, default=2_000_000)
    ap.add_argument("--tag", default="default")
    ap.add_argument("--out", default="ml/runs")
    args = ap.parse_args(argv)

    out = run_dir(f"{args.out}/staffing", DECISION, args.method, args.seed, args.tag)
    curve = Curve(DECISION)
    started = time.time()
    if args.method == "cem":
        policy, extra = train_cem(args.seed, args.steps, curve)
    else:
        policy, extra = train_sb3(args.method, args.seed, args.steps, curve, out)
    train_s = time.time() - started - curve.eval_time
    final = final_eval(DECISION, policy)
    result = {"decision": DECISION, "method": args.method, "seed": args.seed, "tag": args.tag,
              "budget_steps": args.steps, "train_seconds": round(train_s, 1),
              "curve": curve.points, "final": final, **extra}
    write_result(out, result)
    print(f"done: {DECISION} {args.method} seed {args.seed}: validation cost "
          f"{final['decision']:.1f}, {train_s:.0f} s of training", flush=True)


if __name__ == "__main__":
    main()
