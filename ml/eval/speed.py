"""Speed of the surrogate (milestone M1: the measured speed is recorded).

  python -m ml.eval.speed [--episodes 500] [--out docs/ml/results/m1-speed.md]

Measures, in one process after compilation: building a scenario; a whole episode with the
current behaviour (all lanes open, gates on time); an episode with a staffing policy deciding
every minute (the Erlang-C baseline on check-in and passport control) and with a gate policy;
and the step rate of each environment with random actions.
"""

import argparse
import os
import platform
import time

import numpy as np

from ..policies.baselines import ErlangC, RemainingHold
from ..sim.airport import run_episode
from ..sim.envs import CheckinStaffingEnv, GateHoldEnv, StageStaffingEnv
from ..sim.scenario import make


def timed(fn, count):
    fn(0)                                   # compile and warm up
    start = time.perf_counter()
    for i in range(count):
        fn(i)
    return (time.perf_counter() - start) / count


def env_rate(env, seconds=5.0):
    rng = np.random.default_rng(0)
    env.reset(seed=0)
    steps = 0
    start = time.perf_counter()
    while time.perf_counter() - start < seconds:
        env.reset(seed=int(rng.integers(1 << 30)))
        done = False
        while not done:
            _, _, done, _, _ = env.step(int(rng.integers(env.action_space.n)))
            steps += 1
    return steps / (time.perf_counter() - start)


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--episodes", type=int, default=500)
    ap.add_argument("--out", default=os.path.join("docs", "ml", "results", "m1-speed.md"))
    args = ap.parse_args(argv)
    n = args.episodes

    t0 = time.perf_counter()
    run_episode(make(0))
    compile_s = time.perf_counter() - t0

    staffing = {"checkin": ErlangC("checkin", 3, 0.2, 15),
                "passport": ErlangC("passport", 3, 0.2, 15)}
    rows = [
        ("Build a scenario (nominal)", timed(lambda i: make(i), n)),
        ("Episode, current behaviour", timed(lambda i: run_episode(make(i)), n)),
        ("Episode, current behaviour, heavy", timed(lambda i: run_episode(make(i, "heavy")), n)),
        ("Episode, Erlang-C on check-in and passport every minute",
         timed(lambda i: run_episode(make(i), staffing=staffing), n // 5)),
        ("Episode, gate policy on every flight",
         timed(lambda i: run_episode(make(i), gate=RemainingHold(3)), n)),
    ]
    rates = [
        ("CheckinStaffingEnv", env_rate(CheckinStaffingEnv())),
        ("StageStaffingEnv(passport)", env_rate(StageStaffingEnv("passport"))),
        ("StageStaffingEnv(security)", env_rate(StageStaffingEnv("security"))),
        ("GateHoldEnv", env_rate(GateHoldEnv())),
    ]
    lines = ["# M1 surrogate speed", "",
             f"Machine: {platform.processor() or platform.machine()}, {os.cpu_count()} logical "
             f"CPUs, {platform.system()} {platform.release()}, Python "
             f"{platform.python_version()}. One process, one core. Regenerate with "
             "`python -m ml.eval.speed`.", "",
             f"Compiling the numba core takes {compile_s:.0f} s once per process (the state is a "
             "jitclass, which numba cannot cache on disk).", "",
             "| Measure | Time per call |", "| --- | ---: |"]
    lines += [f"| {name} | {t * 1000:.2f} ms |" for name, t in rows]
    lines += ["", "| Environment (random actions) | Steps per second |", "| --- | ---: |"]
    lines += [f"| {name} | {r:,.0f} |" for name, r in rates]
    lines += ["", "The plan's estimate was well under 10 ms per episode (section 6)."]
    text = "\n".join(lines) + "\n"
    os.makedirs(os.path.dirname(args.out), exist_ok=True)
    with open(args.out, "w", encoding="utf-8") as fh:
        fh.write(text)
    print(text)


if __name__ == "__main__":
    main()
