# M1 baselines

Validation seeds 1000 to 1199 (200 scenarios per kind); the test seeds are not used. Costs are in passenger-minutes per scenario (plan section 3): the cost the decision is judged on, its mean and standard deviation, and the paired difference to the current behaviour with its bootstrap 95 % interval (negative is better). Baselines were tuned on the nominal validation seeds, so their nominal numbers are optimistic; M2 and M3 report on the test seeds.

Regenerate with `python -m ml.eval.baselines` (took 60 s here).

## Check-in allocation (12-lane pool split among the active flights)

Tuning (nominal, best of each family):

- `StaticThree()`: 2712.1
- `EarliestClose()`: 1995.3
- `LongestQueue()`: 1528.2
- `RequiredRate()`: 1125.4

| Policy | Scenario | Cost | Std | vs current [95 % CI] | wait_checkin | lanes_checkin | missed_checkin |
| --- | --- | ---: | ---: | --- | ---: | ---: | ---: |
| `StaticThree()` | nominal | 2712.1 | 908.8 | — | 2229.7 | 2967.2 | 8.0 |
| `StaticThree()` | heavy | 7262.0 | 1377.9 | — | 5461.7 | 3334.7 | 30.0 |
| `StaticThree()` | light | 739.9 | 213.3 | — | 639.7 | 1622.1 | 1.7 |
| `StaticThree()` | robust | 4898.1 | 1607.7 | — | 3562.5 | 3002.1 | 22.3 |
| `EarliestClose()` | nominal | 1995.3 | 740.9 | -716.8 [-818.7, -618.7] | 1736.1 | 5478.0 | 4.3 |
| `EarliestClose()` | heavy | 8970.3 | 1499.0 | +1708.3 [+1543.3, +1870.8] | 6123.0 | 5600.5 | 47.5 |
| `EarliestClose()` | light | 513.6 | 114.7 | -226.3 [-248.7, -205.0] | 437.1 | 5177.7 | 1.3 |
| `EarliestClose()` | robust | 3199.3 | 1326.5 | -1698.8 [-1873.3, -1530.0] | 2647.6 | 5480.2 | 9.2 |
| `LongestQueue()` | nominal | 1528.2 | 875.5 | -1183.9 [-1327.4, -1034.9] | 1278.6 | 5449.1 | 4.2 |
| `LongestQueue()` | heavy | 5875.7 | 2737.9 | -1386.3 [-1760.3, -990.0] | 4710.5 | 5582.4 | 19.4 |
| `LongestQueue()` | light | 514.0 | 161.5 | -225.9 [-251.3, -200.4] | 445.9 | 5175.4 | 1.1 |
| `LongestQueue()` | robust | 2249.0 | 1307.1 | -2649.1 [-2891.6, -2403.6] | 1838.0 | 5456.1 | 6.8 |
| `RequiredRate()` | nominal | 1125.4 | 225.8 | -1586.7 [-1694.0, -1481.4] | 960.1 | 5468.8 | 2.8 |
| `RequiredRate()` | heavy | 4141.5 | 1240.9 | -3120.5 [-3278.1, -2966.1] | 3497.4 | 5595.9 | 10.7 |
| `RequiredRate()` | light | 462.3 | 94.2 | -277.6 [-301.0, -255.5] | 402.6 | 5174.6 | 1.0 |
| `RequiredRate()` | robust | 1483.6 | 339.0 | -3414.5 [-3609.3, -3223.1] | 1266.1 | 5470.5 | 3.6 |

## Gate hold (maximum 10 minutes)

Tuning (nominal, best of each family):

- `NeverHold()`: 766.8
- `FixedHold(1)`: 1014.6
- `RemainingHold(m=12)`: 764.5

| Policy | Scenario | Cost | Std | vs current [95 % CI] | missed_gate | delay | boarded |
| --- | --- | ---: | ---: | --- | ---: | ---: | ---: |
| `NeverHold()` | nominal | 766.8 | 491.9 | — | 12.8 | 0.0 | 344.0 |
| `NeverHold()` | heavy | 711.6 | 512.1 | — | 11.9 | 0.0 | 498.1 |
| `NeverHold()` | light | 437.1 | 343.6 | — | 7.3 | 0.0 | 157.8 |
| `NeverHold()` | robust | 579.3 | 433.9 | — | 9.7 | 0.0 | 332.9 |
| `FixedHold(1)` | nominal | 1014.6 | 460.6 | +247.8 [+234.5, +260.5] | 11.2 | 345.6 | 345.6 |
| `FixedHold(1)` | heavy | 1102.7 | 460.7 | +391.1 [+377.1, +404.5] | 10.0 | 499.9 | 499.9 |
| `FixedHold(1)` | light | 548.0 | 317.0 | +110.9 [+102.1, +119.4] | 6.5 | 158.6 | 158.6 |
| `FixedHold(1)` | robust | 835.5 | 399.0 | +256.2 [+244.9, +267.3] | 8.4 | 334.2 | 334.2 |
| `RemainingHold(m=12)` | nominal | 764.5 | 487.7 | -2.4 [-6.4, +1.5] | 12.3 | 24.6 | 344.4 |
| `RemainingHold(m=12)` | heavy | 711.1 | 509.9 | -0.5 [-6.1, +5.2] | 11.2 | 41.8 | 498.8 |
| `RemainingHold(m=12)` | light | 437.5 | 343.3 | +0.4 [-1.7, +2.6] | 7.1 | 9.4 | 157.9 |
| `RemainingHold(m=12)` | robust | 575.3 | 430.5 | -4.0 [-8.3, -0.3] | 9.4 | 13.4 | 333.2 |
