"""Scenario seed sets (docs/ml/plan.md, section 5). The test seeds are touched only for the final
report of a milestone that adopts a policy (M2 to M4); tuning uses the validation seeds."""

TRAIN = range(0, 1000)
VALIDATION = range(1000, 1200)
TEST = range(1200, 1700)
