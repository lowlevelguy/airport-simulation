"""Evaluation of policies on seed sets: costs per seed, in parallel, and paired comparisons.

A check-in allocation policy is evaluated on whole scenarios, splitting the lane pool among the
flights in their check-in windows while passport control and security keep all lanes open and
gates close on time; a gate policy decides every flight's gate while the check-in allocation
stays at the default. The cost a decision is judged on is Airport.decision_cost(); the full
breakdown is kept as well.
"""

import os
from concurrent.futures import ProcessPoolExecutor

import numpy as np

from ..sim.airport import run_episode
from ..sim.params import ModelParams
from ..sim.scenario import make

DECISIONS = ("checkin", "gate")


def episode(decision: str, policy, seed: int, kind: str,
            model: ModelParams = ModelParams()) -> dict:
    """Costs of one episode, with the decision's own cost under the key "decision"."""
    scen = make(seed, kind, model)
    if decision == "gate":
        a = run_episode(scen, gate=policy, model=model)
    else:
        a = run_episode(scen, staffing={decision: policy}, model=model)
    out = a.costs()
    out["decision"] = a.decision_cost(decision)
    out["seed"] = seed
    return out


def _job(args):
    decision, policy, seeds, kind, model = args
    return [episode(decision, policy, s, kind, model) for s in seeds]


def evaluate_many(jobs: list, workers: int = None, chunk: int = 25) -> list:
    """Evaluates (decision, policy, seeds, kind) jobs; returns, per job, the list of episode costs
    in seed order. Policies must be picklable."""
    workers = workers or max(1, (os.cpu_count() or 2) - 1)
    tasks = []
    owner = []
    for j, (decision, policy, seeds, kind) in enumerate(jobs):
        seeds = list(seeds)
        for i in range(0, len(seeds), chunk):
            tasks.append((decision, policy, seeds[i:i + chunk], kind, ModelParams()))
            owner.append(j)
    results = [[] for _ in jobs]
    if workers == 1:
        for j, task in zip(owner, tasks):
            results[j].extend(_job(task))
        return results
    with ProcessPoolExecutor(max_workers=workers) as pool:
        for j, out in zip(owner, pool.map(_job, tasks)):
            results[j].extend(out)
    return results


def column(rows: list, key: str) -> np.ndarray:
    return np.array([r[key] for r in rows], dtype=np.float64)


def paired_ci(a: np.ndarray, b: np.ndarray, resamples: int = 10000, level: float = 0.95,
              seed: int = 0) -> tuple:
    """Mean of a - b over paired seeds and its bootstrap confidence interval."""
    d = np.asarray(a, dtype=np.float64) - np.asarray(b, dtype=np.float64)
    rng = np.random.default_rng(seed)
    idx = rng.integers(0, len(d), size=(resamples, len(d)))
    means = d[idx].mean(axis=1)
    lo, hi = np.quantile(means, [(1 - level) / 2, 1 - (1 - level) / 2])
    return float(d.mean()), float(lo), float(hi)
