"""Decision features: names, units and the scales the learned policies divide them by.

The raw features are in passengers, lanes and minutes, the units the back end has. Baselines read
them raw; learned policies read them divided by SCALE (the model file records both, plan
section 7).
"""

import numpy as np

CHECKIN_FEATURES = (
    ("queue", "passengers queued in the flight's lanes"),
    ("busy", "servers serving"),
    ("open", "lanes taking passengers"),
    ("staffed", "lanes open or draining"),
    ("to_close", "minutes until check-in closes (T-60)"),
    ("to_arrive", "passengers of the flight not arrived yet"),
    ("expected_10", "expected arrivals in the next 10 minutes (generation profile)"),
    ("expected_30", "expected arrivals in the next 30 minutes (generation profile)"),
    ("n", "registered passengers N"),
    ("active", "1 while the flight's check-in window is open (the slot takes part in the allocation)"),
)
CHECKIN_SCALE = np.array([10.0, 12.0, 12.0, 12.0, 120.0, 60.0, 20.0, 40.0, 60.0, 1.0])

GATE_FEATURES = (
    ("held", "minutes held so far"),
    ("passport", "passengers of the flight in passport control"),
    ("security", "passengers of the flight in security"),
    ("area", "passengers of the flight in the gate waiting area"),
    ("boarding", "passengers of the flight in the boarding lane"),
    ("boarded", "passengers aboard"),
    ("n", "registered passengers N"),
    ("checked_in", "passengers checked in"),
    ("passport_queue", "passengers queued in passport control (all flights)"),
    ("security_queue", "passengers queued in security (all flights)"),
)
GATE_SCALE = np.array([10.0, 20.0, 20.0, 60.0, 60.0, 60.0, 60.0, 60.0, 30.0, 30.0])

SCALES = {"checkin": CHECKIN_SCALE, "gate": GATE_SCALE}
NAMES = {"checkin": CHECKIN_FEATURES, "gate": GATE_FEATURES}
