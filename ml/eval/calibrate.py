"""Calibration of the surrogate against event logs of the C simulator (plan section 6).

  python -m ml.eval.calibrate RUN.csv [RUN2.csv ...] [--runs 200] [--out report.md]
  python -m ml.eval.calibrate --self-test [--service-factor 1.3]

Each log is an SDD-14 event log in the format of docs/ml/event-log.md. From every log the script
takes the flight schedule (departure times from CHECKIN_OPEN, N from the ARRIVE events), runs the
surrogate on that schedule for --runs seeds with the current behaviour (all lanes open, gates
close on time), and compares distributions, never trajectories (the random streams differ):

  per stage    mean wait before service, time-averaged queue length, longest lane queue
  overall      fraction of passengers missing at check-in, and at the gate

The statistics are computed by the same function from the C log and from the surrogate's own
event log, so both sides use one definition. Agreement (plan section 6): mean waits within 5 %,
miss fractions within one percentage point. Because a few C runs are themselves a sample, a
difference also passes when it is within two standard errors of the C runs' mean (estimated
from the surrogate's spread). Queue lengths are reported, not judged.

--self-test plays the C side with the surrogate itself (logs written on other seeds), so it
must pass; with --service-factor 1.3 those logs come from 30 % slower service, and it must fail.
Exit code: 0 when everything agrees, 1 otherwise.
"""

import argparse
import csv
import os
import sys
import tempfile

import numpy as np

from ..sim import core
from ..sim.airport import LOG_NAMES, Airport, run_episode
from ..sim.params import (LANE_BOARDING0, LANE_CHECKIN0, LANE_PASSPORT0, LANE_SECURITY0,
                          STAGE_NAMES, ModelParams)
from ..sim.scenario import make

WAIT_TOL = 0.05                 # relative
MISS_TOL = 0.01                 # absolute (fraction of passengers)
CHECKIN_OPEN_MIN = 180          # SRS-T-01

_EVENT = {name: i for i, name in enumerate(LOG_NAMES)}
_STAGE = {name: i for i, name in enumerate(STAGE_NAMES)}
_STAGE_FIRST = np.array([LANE_CHECKIN0, LANE_PASSPORT0, LANE_SECURITY0, LANE_BOARDING0])


def read_log(path: str) -> dict:
    """Reads an SDD-14 log into arrays: t (s), event code, passenger, flight, stage, lane."""
    t, ev, pax, flight, stage, lane = [], [], [], [], [], []
    with open(path, newline="", encoding="utf-8") as fh:
        for row in csv.reader(fh):
            if not row or row[0] == "t_ms":
                continue
            if row[1] not in _EVENT:
                continue                # other events are allowed and ignored
            t.append(int(row[0]) / 1000.0)
            ev.append(_EVENT[row[1]])
            pax.append(int(row[2]) if row[2] != "" else -1)
            flight.append(int(row[3]))
            if len(row) > 4 and row[4]:
                name, _, idx = row[4].partition(":")
                stage.append(_STAGE[name])
                lane.append(int(idx) if idx else 0)
            else:
                stage.append(-1)
                lane.append(-1)
    return {k: np.asarray(v) for k, v in
            (("t", t), ("ev", ev), ("pax", pax), ("flight", flight), ("stage", stage),
             ("lane", lane))}


def surrogate_log(a: Airport) -> dict:
    """The surrogate's in-memory event log, as read_log() returns a file."""
    s = a.s
    n = int(s.si[core.SI_LOG_N])
    lanes = s.lg_lane[:n]
    stage = np.where(lanes >= 0, s.l_stage[np.maximum(lanes, 0)], -1)
    lane = np.where(lanes >= 0, lanes - _STAGE_FIRST[np.maximum(stage, 0)], -1)
    return {"t": s.lg_t[:n].copy(), "ev": s.lg_type[:n].copy(), "pax": s.lg_pax[:n].copy(),
            "flight": s.lg_flight[:n].copy(), "stage": stage, "lane": lane}


def schedule(log: dict) -> tuple:
    """Departure minutes and N of the flights of a log."""
    opens = log["ev"] == _EVENT["CHECKIN_OPEN"]
    flights = log["flight"][opens]
    order = np.argsort(flights)
    dep = np.rint(log["t"][opens][order] / 60.0).astype(np.int64) + CHECKIN_OPEN_MIN
    arrive = log["ev"] == _EVENT["ARRIVE"]
    n = np.array([len(np.unique(log["pax"][arrive & (log["flight"] == f)]))
                  for f in flights[order]], dtype=np.int64)
    return dep, n


def stats(log: dict) -> dict:
    """The compared statistics of one run."""
    t, ev, stage, lane = log["t"], log["ev"], log["stage"], log["lane"]
    # A passenger is named by its flight and its number: C numbers passengers per flight
    pax = list(zip(log["flight"].tolist(), log["pax"].tolist()))
    enq = {}
    waits = [[] for _ in range(4)]
    length = {}                  # (stage, lane) -> current queue length
    area = np.zeros(4)           # integral of queue length per stage
    longest = np.zeros(4)
    last_t = 0.0
    total = np.zeros(4)          # current queue length per stage
    queued = set()               # ((flight, passenger), stage) waiting in a queue
    for i in range(len(t)):
        e = ev[i]
        now = t[i]
        area += total * (now - last_t)
        last_t = now
        st = stage[i]
        key = (st, lane[i])
        if e == _EVENT["ENQUEUE"]:
            enq[(pax[i], st)] = now
            queued.add((pax[i], st))
            length[key] = length.get(key, 0) + 1
            total[st] += 1
            longest[st] = max(longest[st], length[key])
        elif e in (_EVENT["SERVICE_START"], _EVENT["MISSED_CHECKIN"], _EVENT["MISSED_GATE"]):
            if st >= 0 and (pax[i], st) in queued:
                queued.discard((pax[i], st))
                length[key] -= 1
                total[st] -= 1
                if e == _EVENT["SERVICE_START"]:
                    waits[st].append(now - enq[(pax[i], st)])
    duration = max(last_t, 1e-9)
    arrived = int(np.sum(ev == _EVENT["ARRIVE"]))
    out = {"passengers": arrived,
           "missed_checkin": float(np.sum(ev == _EVENT["MISSED_CHECKIN"])) / max(arrived, 1),
           "missed_gate": float(np.sum(ev == _EVENT["MISSED_GATE"])) / max(arrived, 1)}
    for st, name in enumerate(STAGE_NAMES):
        out[f"wait_{name}"] = float(np.mean(waits[st]) / 60.0) if waits[st] else 0.0
        out[f"length_{name}"] = float(area[st] / duration)
        out[f"longest_{name}"] = float(longest[st])
    return out


JUDGED = [(f"wait_{n}", "rel", WAIT_TOL) for n in STAGE_NAMES] + \
         [("missed_checkin", "abs", MISS_TOL), ("missed_gate", "abs", MISS_TOL)]
REPORTED = [f"length_{n}" for n in STAGE_NAMES] + [f"longest_{n}" for n in STAGE_NAMES]


def surrogate_stats(dep, n, runs: int, first_seed: int = 0,
                    model: ModelParams = ModelParams()) -> list:
    out = []
    for seed in range(first_seed, first_seed + runs):
        a = run_episode(make(seed, "nominal", model, flights=(dep, n)), log=True, model=model)
        out.append(stats(surrogate_log(a)))
    return out


def compare(c_stats: list, s_stats: list) -> tuple:
    """Rows (statistic, C mean, surrogate mean, surrogate std, difference, verdict)."""
    rows = []
    ok = True
    n_c = len(c_stats)
    for key, mode, tol in JUDGED + [(k, None, None) for k in REPORTED]:
        c = float(np.mean([x[key] for x in c_stats]))
        sv = np.array([x[key] for x in s_stats])
        m = float(sv.mean())
        sd = float(sv.std(ddof=1)) if len(sv) > 1 else 0.0
        diff = c - m
        if mode is None:
            verdict = "reported"
        else:
            allowed = tol * abs(m) if mode == "rel" else tol
            noise = 2.0 * sd / np.sqrt(n_c)
            passed = abs(diff) <= max(allowed, noise)
            ok &= passed
            verdict = "agrees" if passed else "DIFFERS"
        rows.append((key, c, m, sd, diff, verdict))
    return rows, ok


def calibrate(logs: list, runs: int, first_seed: int = 10000) -> tuple:
    c_stats = []
    s_stats = []
    for log in logs:
        dep, n = schedule(log)
        c_stats.append(stats(log))
        s_stats.extend(surrogate_stats(dep, n, runs, first_seed))
    return compare(c_stats, s_stats)


def render(rows, ok, sources) -> str:
    lines = ["# Calibration of the surrogate", "",
             "Logs: " + ", ".join(sources), "",
             "| Statistic | C | Surrogate | Surrogate std | Difference | Verdict |",
             "| --- | ---: | ---: | ---: | ---: | --- |"]
    for key, c, m, sd, diff, verdict in rows:
        lines.append(f"| {key} | {c:.4f} | {m:.4f} | {sd:.4f} | {diff:+.4f} | {verdict} |")
    lines += ["", "Result: " + ("**agrees**" if ok else "**differs**"), ""]
    return "\n".join(lines)


def self_test_logs(count: int, factor: float, folder: str) -> list:
    """Logs written by the surrogate playing the C side (seeds 0..count-1)."""
    model = ModelParams()
    draws = model.scaled_service(factor) if factor != 1.0 else model
    paths = []
    for seed in range(count):
        scen = make(seed, "nominal", draws)
        a = run_episode(scen, log=True, model=model)
        path = os.path.join(folder, f"selftest_{seed}.csv")
        a.write_log(path)
        paths.append(path)
    return paths


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("logs", nargs="*", help="SDD-14 event logs of C runs")
    ap.add_argument("--runs", type=int, default=200, help="surrogate runs per log")
    ap.add_argument("--out", help="write the report to this Markdown file")
    ap.add_argument("--self-test", action="store_true",
                    help="calibrate against logs the surrogate writes itself")
    ap.add_argument("--self-test-logs", type=int, default=20)
    ap.add_argument("--service-factor", type=float, default=1.0,
                    help="self-test: service time factor of the logs' runs")
    args = ap.parse_args(argv)

    if args.self_test:
        folder = tempfile.mkdtemp(prefix="calib_")
        paths = self_test_logs(args.self_test_logs, args.service_factor, folder)
    else:
        paths = args.logs
    if not paths:
        ap.error("give event logs, or --self-test")
    rows, ok = calibrate([read_log(p) for p in paths], args.runs)
    text = render(rows, ok, [os.path.basename(p) for p in paths][:5]
                  + (["..."] if len(paths) > 5 else []))
    if args.out:
        with open(args.out, "w", encoding="utf-8") as fh:
            fh.write(text)
    print(text)
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
