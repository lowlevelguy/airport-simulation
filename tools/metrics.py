#!/usr/bin/env python3
"""Summarise per-queue metrics (SRS-F-06) from the simulation outputs.

Inputs are the CSV event log written by event_log.c and, optionally, the
debug log that now carries service times ("... in N ticks"). A passenger's
wait in a lane queue is (stage_exit - stage_entry) - service_time; the gate
waiting area has no lane service, so its time in queue is the wait itself.
Without the service log, lane waits are reported as unmeasured.

Queue occupancy and its maximum are derived from stage_entry/stage_exit rows.
Rows written after a flight closed are dropped by telemetry, so a queue whose
occupancy does not return to zero is reported as unbalanced.

Usage:
    tools/metrics.py --csv events.csv [--log simulation.log]
"""

import argparse
import csv
import re
import sys
from collections import defaultdict

# One tick is SIMULATION_MS_PER_TICK (500 ms) of simulated time.
TICK_MS = 500

# Service log lines, mapped to the queue-name prefix of the stage.
SERVICE_PATTERNS = [
    (re.compile(r"check-in served passenger (\d+) \(flight \d+\) in (\d+) ticks"), "check_in"),
    (re.compile(r"passport served passenger (\d+) \(flight \d+\) in (\d+) ticks"), "passport"),
    (re.compile(r"security served passenger (\d+) in (\d+) ticks"), "security"),
    (re.compile(r"passenger (\d+) boarded flight \d+ after (\d+) ticks of service"), "boarding"),
]
# Queues served by a lane: their time in queue includes the service time.
LANE_STAGES = {"check_in", "passport", "security", "boarding"}


def queue_stage(queue):
    """Return the stage prefix of a CSV queue name ("check_in_2" -> "check_in")."""
    stage, _, _ = queue.rpartition("_")
    return stage if stage else queue


def parse_service_log(path):
    """Map (stage, passenger id) to the service time in ticks."""
    services = {}
    with open(path, encoding="utf-8", errors="replace") as stream:
        for line in stream:
            for pattern, stage in SERVICE_PATTERNS:
                match = pattern.search(line)
                if match:
                    services[(stage, int(match.group(1)))] = int(match.group(2))
                    break
    return services


def parse_event_log(path):
    """Return the CSV rows as (tick, event, passenger, queue) tuples."""
    rows = []
    with open(path, newline="", encoding="utf-8") as stream:
        for row in csv.DictReader(stream):
            passenger = row["passenger_id"].strip()
            rows.append((int(row["timestamp"]), row["event_type"], passenger,
                         row["queue"]))
    return rows


def queue_metrics(rows, services):
    """Compute occupancy and waits per queue."""
    occupancy = defaultdict(int)
    max_length = defaultdict(int)
    entered = {}
    exited = {}
    waits = defaultdict(list)
    unmeasured = defaultdict(int)

    for tick, event, passenger, queue in rows:
        if event == "stage_entry":
            occupancy[queue] += 1
            max_length[queue] = max(max_length[queue], occupancy[queue])
            if passenger:
                entered[(passenger, queue)] = tick
        elif event == "stage_exit":
            occupancy[queue] = max(0, occupancy[queue] - 1)
            if passenger:
                exited[(passenger, queue)] = tick

    # Pair each entry with the matching exit; wait excludes the lane service.
    for (passenger, queue), entry_tick in entered.items():
        exit_tick = exited.get((passenger, queue))
        if exit_tick is None:
            continue
        total = exit_tick - entry_tick
        stage = queue_stage(queue)
        if stage in LANE_STAGES:
            service = services.get((stage, int(passenger)))
            if service is None:
                unmeasured[queue] += 1
                continue
            total -= service
        waits[queue].append(total)

    return occupancy, max_length, waits, unmeasured


def print_table(occupancy, max_length, waits, unmeasured):
    """Print one row per queue."""
    print(f"{'queue':<18}{'waited':>7}{'avg_wait':>10}{'max_wait':>10}"
          f"{'max_len':>9}{'left':>7}{'unmeasured':>12}")
    for queue in sorted(occupancy):
        samples = waits.get(queue, [])
        average = (sum(samples) / len(samples)) if samples else 0.0
        maximum = max(samples) if samples else 0
        print(f"{queue:<18}{len(samples):>7}{average:>10.1f}{maximum:>10}"
              f"{max_length[queue]:>9}{occupancy[queue]:>7}{unmeasured.get(queue, 0):>12}")


def main(argv):
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--csv", required=True, help="CSV event log")
    parser.add_argument("--log", help="debug log with service times")
    args = parser.parse_args(argv)

    services = parse_service_log(args.log) if args.log else {}
    rows = parse_event_log(args.csv)
    occupancy, max_length, waits, unmeasured = queue_metrics(rows, services)

    print_table(occupancy, max_length, waits, unmeasured)
    print(f"\nticks: one tick = {TICK_MS} ms of simulated time; "
          f"service times {'loaded' if services else 'not loaded (--log)'}")

    unbalanced = sorted(queue for queue, left in occupancy.items() if left > 0)
    if unbalanced:
        print(f"unbalanced queues (late events dropped after flight close): "
              f"{', '.join(unbalanced)}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
