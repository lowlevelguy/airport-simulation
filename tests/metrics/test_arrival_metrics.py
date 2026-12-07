import csv
import os
import tempfile
import unittest

from tools.arrival_metrics import analyze


class ArrivalMetricsTest(unittest.TestCase):
    def setUp(self):
        handle, self.path = tempfile.mkstemp(text=True)
        os.close(handle)

    def tearDown(self):
        os.unlink(self.path)

    def write_events(self, rows):
        with open(self.path, "w", newline="", encoding="utf-8") as stream:
            writer = csv.writer(stream)
            writer.writerow(["timestamp", "event_type", "passenger_id", "flight_id", "queue"])
            writer.writerows(rows)

    def test_hand_calculated_wait_service_occupancy_and_terminal_time(self):
        self.write_events([
            [1, "arrival_passenger_created", 1, 0, ""],
            [1, "arrival_bags_ready", "", 0, ""],
            [2, "arrival_passenger_released", 1, 0, ""],
            [3, "arrival_passport_entry", 1, 0, "arrival_passport_0"],
            [5, "arrival_passport_service_start", 1, 0, "arrival_passport_0"],
            [9, "arrival_passport_exit", 1, 0, "arrival_passport_0"],
            [10, "arrival_passenger_exited", 1, 0, ""],
        ])
        report = analyze(self.path)
        self.assertTrue(report["valid"])
        self.assertEqual(1.0, report["mean_passport_wait_seconds"])
        self.assertEqual(2.0, report["mean_passport_service_seconds"])
        self.assertEqual(4.0, report["mean_terminal_time_seconds"])
        self.assertEqual(0.0, report["mean_baggage_wait_seconds"])
        self.assertEqual(1, report["passport_queues"]["arrival_passport_0"]["max_occupancy"])

    def test_reports_unbalanced_passenger_outcome(self):
        self.write_events([[1, "arrival_passenger_created", 1, 0, ""]])
        report = analyze(self.path)
        self.assertFalse(report["valid"])
        self.assertIn("generated 1, terminal outcomes 0", report["unbalanced"][0])

    def test_same_tick_immediate_service_does_not_count_as_waiting_occupancy(self):
        self.write_events([
            [1, "arrival_passenger_created", 1, 0, ""],
            [1, "arrival_bags_ready", "", 0, ""],
            [2, "arrival_passenger_released", 1, 0, ""],
            [2, "arrival_passport_entry", 1, 0, "arrival_passport_0"],
            [2, "arrival_passport_service_start", 1, 0, "arrival_passport_0"],
            [3, "arrival_passport_exit", 1, 0, "arrival_passport_0"],
            [3, "arrival_passenger_exited", 1, 0, ""],
        ])
        report = analyze(self.path)
        self.assertEqual(0, report["passport_queues"]["arrival_passport_0"]["max_occupancy"])


if __name__ == "__main__":
    unittest.main()
