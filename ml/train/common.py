"""Shared pieces of the training scripts: run folders, learning-curve evaluation, results."""

import json
import os
import time

import numpy as np

from ..eval.evaluate import episode
from ..sim.seeds import VALIDATION

# Learning curves are measured on the first 20 validation seeds; the final number of a run on all
# 200 (plan section 5: hyperparameters and curves on validation seeds, test seeds for reports)
CURVE_SEEDS = list(VALIDATION)[:20]
FINAL_SEEDS = list(VALIDATION)


def run_dir(root: str, decision: str, method: str, seed: int, tag: str = "default") -> str:
    path = os.path.join(root, decision, method, tag, f"seed{seed}")
    os.makedirs(path, exist_ok=True)
    return path


def mean_cost(decision: str, policy, seeds, kind: str = "nominal") -> float:
    return float(np.mean([episode(decision, policy, s, kind)["decision"] for s in seeds]))


def final_eval(decision: str, policy, seeds=FINAL_SEEDS, kind: str = "nominal") -> dict:
    rows = [episode(decision, policy, s, kind) for s in seeds]
    keys = [k for k in rows[0] if k != "seed"]
    return {"seeds": [int(seeds[0]), int(seeds[-1])], "count": len(seeds),
            "decision": float(np.mean([r["decision"] for r in rows])),
            "decision_std": float(np.std([r["decision"] for r in rows], ddof=1)),
            "per_seed": [float(r["decision"]) for r in rows],
            "components": {k: float(np.mean([r[k] for r in rows])) for k in keys}}


class Curve:
    """Cost on CURVE_SEEDS against environment steps, and the wall time of each point."""

    def __init__(self, decision: str):
        self.decision = decision
        self.points = []
        self.start = time.time()
        self.eval_time = 0.0

    def add(self, steps: int, policy) -> float:
        t = time.time()
        cost = mean_cost(self.decision, policy, CURVE_SEEDS)
        self.eval_time += time.time() - t
        self.points.append((int(steps), cost, round(time.time() - self.start, 1)))
        print(f"[{self.decision}] steps {steps:>9}  cost {cost:9.1f}  "
              f"t {time.time() - self.start:7.0f} s", flush=True)
        return cost


def write_result(path: str, result: dict) -> None:
    with open(os.path.join(path, "result.json"), "w", encoding="utf-8") as fh:
        json.dump(result, fh, indent=1)
