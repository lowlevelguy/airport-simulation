#!/usr/bin/env python3
"""Summarize an arrivals event CSV; standard-library only."""
import argparse
import csv
import json
from collections import Counter, defaultdict

TERMINAL_TICKS_PER_SECOND = 2
ARRIVAL_EVENTS = {
    "arrival_flight_created", "arrival_passenger_created", "arrival_passenger_released",
    "arrival_passport_entry", "arrival_passport_service_start", "arrival_passport_exit",
    "arrival_bags_ready", "arrival_passenger_exited", "arrival_passenger_unfinished",
    "arrival_flight_finished",
}


def analyze(path):
    events = []
    with open(path, newline="", encoding="utf-8") as stream:
        for row in csv.DictReader(stream):
            if row["event_type"].startswith("arrival_"):
                row["timestamp"] = int(row["timestamp"])
                row["flight_id"] = int(row["flight_id"])
                row["passenger_id"] = int(row["passenger_id"]) if row["passenger_id"] else None
                events.append(row)
    by_passenger = defaultdict(list)
    by_flight = defaultdict(Counter)
    queues = defaultdict(list)
    bags_ready_at = {}
    for event in events:
        kind, fid, pid = event["event_type"], event["flight_id"], event["passenger_id"]
        if kind not in ARRIVAL_EVENTS:
            continue
        if pid is not None:
            by_passenger[(fid, pid)].append(event)
        if kind == "arrival_passenger_created": by_flight[fid]["generated"] += 1
        elif kind == "arrival_passenger_exited": by_flight[fid]["exited"] += 1
        elif kind == "arrival_passenger_unfinished": by_flight[fid]["unfinished"] += 1
        elif kind == "arrival_bags_ready": bags_ready_at[fid] = event["timestamp"]
        if event["queue"] and kind.startswith("arrival_passport_"):
            queues[event["queue"]].append(event)

    waits, service, terminal, baggage_wait = [], [], [], []
    issues = []
    for (fid, pid), items in by_passenger.items():
        first = {}
        for event in items:
            first.setdefault(event["event_type"], event["timestamp"])
        pairs = [("arrival_passport_entry", "arrival_passport_service_start", waits),
                 ("arrival_passport_service_start", "arrival_passport_exit", service),
                 ("arrival_passenger_released", "arrival_passenger_exited", terminal)]
        for start, end, output in pairs:
            if start in first or end in first:
                if start not in first or end not in first or first[end] < first[start]:
                    issues.append(f"flight {fid} passenger {pid}: unbalanced {start}/{end}")
                else:
                    output.append(first[end] - first[start])
        if "arrival_passenger_released" in first and "arrival_passenger_exited" in first:
            bag_tick = bags_ready_at.get(fid)
            if bag_tick is None:
                issues.append(f"flight {fid}: missing baggage-ready event")
            else:
                if first["arrival_passenger_exited"] < bag_tick:
                    issues.append(f"flight {fid} passenger {pid}: exited before bags were ready")
                baggage_wait.append(max(0, bag_tick - first["arrival_passenger_released"]))
            passport_exit = first.get("arrival_passport_exit")
            if passport_exit is not None and first["arrival_passenger_exited"] < passport_exit:
                issues.append(f"flight {fid} passenger {pid}: exited before passport completion")
    per_flight = {}
    for fid, counts in sorted(by_flight.items()):
        gen = counts["generated"]
        done = counts["exited"] + counts["unfinished"]
        if gen != done:
            issues.append(f"flight {fid}: generated {gen}, terminal outcomes {done}")
        per_flight[fid] = {"generated": gen, "exited": counts["exited"],
                            "unfinished": counts["unfinished"]}
    def mean(values):
        return (sum(values) / len(values) / TERMINAL_TICKS_PER_SECOND) if values else None

    queue_metrics = {}
    for name, qevents in queues.items():
        occupancy = maximum = entries = completions = 0
        entry_at = {}
        start_at = {}
        for event in qevents:
            pid = event["passenger_id"]
            if event["event_type"] == "arrival_passport_entry":
                entries += 1
                entry_at[pid] = event["timestamp"]
            elif event["event_type"] == "arrival_passport_service_start":
                start_at[pid] = event["timestamp"]
            elif event["event_type"] == "arrival_passport_exit":
                completions += 1
        for timestamp in sorted(set(entry_at.values()) | set(start_at.values())):
            # Starts at this tick leave the waiting queue before new arrivals are admitted.
            for pid, start_tick in start_at.items():
                if start_tick == timestamp and entry_at.get(pid, timestamp) < timestamp:
                    occupancy = max(0, occupancy - 1)
            # A passenger served immediately at their entry tick never occupies waiting space.
            for pid, entry_tick in entry_at.items():
                if entry_tick == timestamp and start_at.get(pid) != timestamp:
                    occupancy += 1
            maximum = max(maximum, occupancy)
        lane_waits = []
        for (fid, pid), items in by_passenger.items():
            entry = next((e for e in items if e["event_type"] == "arrival_passport_entry"
                          and e["queue"] == name), None)
            start = next((e for e in items if e["event_type"] == "arrival_passport_service_start"
                          and e["queue"] == name), None)
            if entry is not None and start is not None:
                lane_waits.append(start["timestamp"] - entry["timestamp"])
        queue_metrics[name] = {"entries": entries, "completed": completions,
                               "mean_wait_seconds": mean(lane_waits),
                               "max_wait_seconds": (max(lane_waits) / TERMINAL_TICKS_PER_SECOND
                                                    if lane_waits else None),
                               "max_occupancy": maximum}

    return {"flights": per_flight, "passport_queues": queue_metrics,
            "mean_passport_wait_seconds": mean(waits),
            "mean_passport_service_seconds": mean(service),
            "mean_terminal_time_seconds": mean(terminal),
            "mean_baggage_wait_seconds": mean(baggage_wait),
            "max_passport_wait_seconds": (max(waits) / TERMINAL_TICKS_PER_SECOND if waits else None),
            "max_passport_service_seconds": (max(service) / TERMINAL_TICKS_PER_SECOND
                                              if service else None),
            "max_terminal_time_seconds": (max(terminal) / TERMINAL_TICKS_PER_SECOND
                                           if terminal else None),
            "unbalanced": issues, "valid": not issues}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("events_csv")
    args = parser.parse_args()
    report = analyze(args.events_csv)
    print(json.dumps(report, indent=2, sort_keys=True))
    return 0 if report["valid"] else 1


if __name__ == "__main__":
    raise SystemExit(main())
