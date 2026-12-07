"""M1 baseline numbers: the current behaviour and the tuned baselines of every decision.

  python -m ml.eval.baselines [--quick] [--out docs/ml/results]

1. Every baseline of the grids in ml.policies.baselines is evaluated on the validation seeds,
   nominal scenario; the best of each family (lowest mean decision cost) is kept.
2. The current behaviour and the kept baselines are evaluated on the validation seeds of every
   scenario kind, with the paired difference to the current behaviour and its bootstrap 95 %
   interval.

The test seeds are not used (plan section 5). Writes m1-baselines.md and m1-baselines.json.
Deterministic: the same command gives the same numbers.
"""

import argparse
import json
import os
import time

from ..policies import baselines as B
from ..sim.scenario import KINDS
from ..sim.seeds import VALIDATION
from .evaluate import DECISIONS, column, evaluate_many, paired_ci

TITLES = {"checkin": "Check-in staffing (per flight group, 3 lanes)",
          "passport": "Passport control staffing (6 lanes)",
          "security": "Security staffing (4 lanes, sanity check)",
          "gate": "Gate hold (maximum 10 minutes)"}
COMPONENTS = {
    "checkin": ("wait_checkin", "lanes_checkin", "missed_checkin"),
    "passport": ("wait_passport", "lanes_passport", "missed_upstream"),
    "security": ("wait_security", "lanes_security", "missed_upstream"),
    "gate": ("missed_gate", "delay", "boarded"),
}


def family(policy) -> str:
    return type(policy).__name__


def grid(decision: str) -> list:
    return B.gate_grid() if decision == "gate" else B.staffing_grid(decision)


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--quick", action="store_true", help="20 seeds instead of 200 (smoke run)")
    ap.add_argument("--out", default=os.path.join("docs", "ml", "results"))
    ap.add_argument("--workers", type=int, default=None)
    args = ap.parse_args(argv)
    seeds = list(VALIDATION)[:20] if args.quick else list(VALIDATION)
    started = time.time()

    # 1. Tuning on nominal
    jobs = []
    for d in DECISIONS:
        for pol in grid(d):
            jobs.append((d, pol, seeds, "nominal"))
    res = evaluate_many(jobs, workers=args.workers)
    tuning = {d: [] for d in DECISIONS}
    for (d, pol, _, _), rows in zip(jobs, res):
        tuning[d].append((pol, float(column(rows, "decision").mean())))
    selected = {}
    for d in DECISIONS:
        best = {}
        for pol, cost in tuning[d]:
            fam = family(pol)
            if fam not in best or cost < best[fam][1]:
                best[fam] = (pol, cost)
        selected[d] = [pol for pol, _ in best.values()]

    # 2. Every scenario kind
    jobs = []
    for d in DECISIONS:
        for pol in selected[d]:
            for kind in KINDS:
                jobs.append((d, pol, seeds, kind))
    res = evaluate_many(jobs, workers=args.workers)
    table = {}
    for (d, pol, _, kind), rows in zip(jobs, res):
        table[(d, repr(pol), kind)] = rows

    report = {"seeds": [seeds[0], seeds[-1]], "count": len(seeds), "decisions": {}}
    lines = ["# M1 baselines", "",
             f"Validation seeds {seeds[0]} to {seeds[-1]} ({len(seeds)} scenarios per kind); the "
             "test seeds are not used. Costs are in passenger-minutes per scenario (plan "
             "section 3): the cost the decision is judged on, its mean and standard deviation, "
             "and the paired difference to the current behaviour with its bootstrap 95 % "
             "interval (negative is better). Baselines were tuned on the nominal validation "
             "seeds, so their nominal numbers are optimistic; M2 and M3 report on the test "
             "seeds.", "",
             "Regenerate with `python -m ml.eval.baselines` (took {elapsed} s here).", ""]
    for d in DECISIONS:
        current = selected[d][0]
        costs = {repr(p): c for p, c in tuning[d]}
        lines += [f"## {TITLES[d]}", "", "Tuning (nominal, best of each family):", ""]
        for pol in selected[d]:
            lines.append(f"- `{pol!r}`: {costs[repr(pol)]:.1f}")
        lines += ["", "| Policy | Scenario | Cost | Std | vs current [95 % CI] | "
                  + " | ".join(COMPONENTS[d]) + " |",
                  "| --- | --- | ---: | ---: | --- |" + " ---: |" * len(COMPONENTS[d])]
        dec = report["decisions"][d] = {"tuning": costs, "results": {}}
        for pol in selected[d]:
            for kind in KINDS:
                rows = table[(d, repr(pol), kind)]
                base = table[(d, repr(current), kind)]
                cost = column(rows, "decision")
                diff = paired_ci(cost, column(base, "decision"))
                comps = [float(column(rows, c).mean()) for c in COMPONENTS[d]]
                cmp = "—" if pol is current else f"{diff[0]:+.1f} [{diff[1]:+.1f}, {diff[2]:+.1f}]"
                lines.append(f"| `{pol!r}` | {kind} | {cost.mean():.1f} | {cost.std(ddof=1):.1f} "
                             f"| {cmp} | " + " | ".join(f"{c:.1f}" for c in comps) + " |")
                dec["results"][f"{pol!r} / {kind}"] = {
                    "mean": float(cost.mean()), "std": float(cost.std(ddof=1)),
                    "vs_current": diff, "components": dict(zip(COMPONENTS[d], comps)),
                    "total_mean": float(column(rows, "total").mean())}
        lines.append("")
    elapsed = time.time() - started
    os.makedirs(args.out, exist_ok=True)
    text = "\n".join(lines).replace("{elapsed}", f"{elapsed:.0f}")
    suffix = "-quick" if args.quick else ""
    with open(os.path.join(args.out, f"m1-baselines{suffix}.md"), "w", encoding="utf-8") as fh:
        fh.write(text)
    with open(os.path.join(args.out, f"m1-baselines{suffix}.json"), "w", encoding="utf-8") as fh:
        json.dump(report, fh, indent=1)
    print(text)


if __name__ == "__main__":
    main()
