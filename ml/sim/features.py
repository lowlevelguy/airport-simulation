"""Decision features: names, units and the scales the learned policies divide them by.

The raw features are in passengers, lanes and minutes, the units the back end has. Baselines read
them raw; learned policies read them divided by SCALE (the model file records both, plan
section 7).
"""

import numpy as np

CHECKIN_FEATURES = (
    ("queue", "passengers queued in the group's lanes"),
    ("busy", "servers serving"),
    ("open", "lanes taking passengers"),
    ("staffed", "lanes open or draining"),
    ("to_close", "minutes until check-in closes (T-60)"),
    ("to_arrive", "passengers of the flight not arrived yet"),
    ("expected_10", "expected arrivals in the next 10 minutes (generation profile)"),
    ("expected_30", "expected arrivals in the next 30 minutes (generation profile)"),
    ("n", "registered passengers N"),
)
CHECKIN_SCALE = np.array([10.0, 3.0, 3.0, 3.0, 120.0, 60.0, 20.0, 40.0, 60.0])

STAGE_FEATURES = (
    ("queue", "passengers queued in the stage"),
    ("busy", "servers serving"),
    ("open", "lanes taking passengers"),
    ("staffed", "lanes open or draining"),
    ("upstream_busy", "servers serving in the previous stage (the arrival rate ahead)"),
    ("upstream_queue", "passengers queued in the previous stage"),
    ("urgent", "passengers in the stage whose gate closes within 30 minutes"),
    ("nearest_close", "minutes to the nearest gate close of a passenger in the stage (240 if none)"),
    ("expected_15", "expected check-in arrivals of all flights in the next 15 minutes"),
)
PASSPORT_SCALE = np.array([30.0, 6.0, 6.0, 6.0, 12.0, 60.0, 30.0, 240.0, 60.0])
SECURITY_SCALE = np.array([30.0, 4.0, 4.0, 4.0, 6.0, 30.0, 30.0, 240.0, 60.0])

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
GATE_SCALE = np.array([10.0, 20.0, 20.0, 60.0, 60.0, 60.0, 60.0, 60.0, 60.0, 30.0])

SCALES = {"checkin": CHECKIN_SCALE, "passport": PASSPORT_SCALE, "security": SECURITY_SCALE,
          "gate": GATE_SCALE}
NAMES = {"checkin": CHECKIN_FEATURES, "passport": STAGE_FEATURES, "security": STAGE_FEATURES,
         "gate": GATE_FEATURES}
