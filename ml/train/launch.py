"""Runs the training runs of milestones M2 and M3, several at a time.

  python -m ml.train.launch [--what all|staffing|gate] [--workers 8] [--seeds 5]

Every method of every decision, with learner seeds 0..seeds-1 (plan section 5: five per method),
at the plan's budgets: 2 million environment steps for staffing, 200 thousand for gate hold. A run
whose result.json exists is skipped, so the command resumes after an interruption. Each run's
output goes to train.log in its folder; a summary line is printed as runs finish.
"""

import argparse
import os
import subprocess
import sys
import time

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))


def runs(what: str, seeds: int, out: str, staffing_steps: int, gate_steps: int) -> list:
    out_list = []
    if what in ("all", "gate"):
        for seed in range(seeds):
            for method in ("dp", "qlearning", "search"):
                folder = os.path.join(out, "gate", "hold", method, "default", f"seed{seed}")
                out_list.append((folder, ["-m", "ml.train.gate", "--method", method,
                                          "--seed", str(seed), "--steps", str(gate_steps),
                                          "--out", out]))
    if what in ("all", "staffing"):
        for seed in range(seeds):
            # The slowest method first, so the queue ends with short runs
            for method in ("dqn", "ppo", "cem"):
                for stage in ("passport", "checkin", "security"):
                    folder = os.path.join(out, "staffing", stage, method, "default", f"seed{seed}")
                    out_list.append((folder, ["-m", "ml.train.staffing", "--stage", stage,
                                              "--method", method, "--seed", str(seed),
                                              "--steps", str(staffing_steps), "--out", out]))
    return out_list


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--what", choices=("all", "staffing", "gate"), default="all")
    ap.add_argument("--workers", type=int, default=8)
    ap.add_argument("--seeds", type=int, default=5)
    ap.add_argument("--staffing-steps", type=int, default=2_000_000)
    ap.add_argument("--gate-steps", type=int, default=200_000)
    ap.add_argument("--out", default=os.path.join("ml", "runs"))
    args = ap.parse_args(argv)

    todo = [r for r in runs(args.what, args.seeds, args.out, args.staffing_steps,
                            args.gate_steps)
            if not os.path.exists(os.path.join(r[0], "result.json"))]
    print(f"{len(todo)} runs to do, {args.workers} at a time", flush=True)
    env = dict(os.environ, PYTHONPATH=ROOT, OMP_NUM_THREADS="1", MKL_NUM_THREADS="1")
    running = []
    failed = 0
    started = time.time()
    while todo or running:
        while todo and len(running) < args.workers:
            folder, cmd = todo.pop(0)
            os.makedirs(folder, exist_ok=True)
            log = open(os.path.join(folder, "train.log"), "w", encoding="utf-8")
            proc = subprocess.Popen([sys.executable] + cmd, cwd=ROOT, env=env, stdout=log,
                                    stderr=subprocess.STDOUT)
            running.append((proc, folder, log, time.time()))
        time.sleep(5)
        for item in list(running):
            proc, folder, log, t0 = item
            if proc.poll() is None:
                continue
            running.remove(item)
            log.close()
            status = "ok" if proc.returncode == 0 else f"FAILED ({proc.returncode})"
            failed += proc.returncode != 0
            rel = os.path.relpath(folder, args.out)
            print(f"{time.strftime('%H:%M:%S')} {status:>12} {rel} ({time.time() - t0:.0f} s); "
                  f"{len(todo)} queued, {len(running)} running", flush=True)
    print(f"all done in {time.time() - started:.0f} s, {failed} failed", flush=True)
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
