# M1 baselines

Validation seeds 1000 to 1199 (200 scenarios per kind); the test seeds are not used. Costs are in passenger-minutes per scenario (plan section 3): the cost the decision is judged on, its mean and standard deviation, and the paired difference to the current behaviour with its bootstrap 95 % interval (negative is better). Baselines were tuned on the nominal validation seeds, so their nominal numbers are optimistic; M2 and M3 report on the test seeds.

Regenerate with `python -m ml.eval.baselines` (took 662 s here).

## Check-in staffing (per flight group, 3 lanes)

Tuning (nominal, best of each family):

- `AllOpen()`: 5679.3
- `Threshold(high=0.75, low=0.5)`: 5055.3
- `ErlangC(target=20 min, p=0.95, clear=5 min)`: 5243.8

| Policy | Scenario | Cost | Std | vs current [95 % CI] | wait_checkin | lanes_checkin | missed_checkin |
| --- | --- | ---: | ---: | --- | ---: | ---: | ---: |
| `AllOpen()` | nominal | 5679.3 | 1013.0 | — | 2229.7 | 2967.2 | 8.0 |
| `AllOpen()` | heavy | 10596.7 | 1387.6 | — | 5461.7 | 3334.7 | 30.0 |
| `AllOpen()` | light | 2362.0 | 322.5 | — | 639.7 | 1622.1 | 1.7 |
| `AllOpen()` | robust | 7900.2 | 1707.5 | — | 3562.5 | 3002.1 | 22.3 |
| `Threshold(high=0.75, low=0.5)` | nominal | 5055.3 | 1032.6 | -624.1 [-650.5, -596.9] | 2370.9 | 2174.9 | 8.5 |
| `Threshold(high=0.75, low=0.5)` | heavy | 10395.6 | 1412.9 | -201.0 [-245.1, -155.9] | 5694.1 | 2803.5 | 31.6 |
| `Threshold(high=0.75, low=0.5)` | light | 1896.8 | 324.4 | -465.3 [-480.2, -449.8] | 704.6 | 1085.9 | 1.8 |
| `Threshold(high=0.75, low=0.5)` | robust | 7462.0 | 1739.0 | -438.2 [-474.6, -401.6] | 3697.4 | 2368.6 | 23.3 |
| `ErlangC(target=20 min, p=0.95, clear=5 min)` | nominal | 5243.8 | 1053.9 | -435.5 [-449.6, -421.5] | 2238.2 | 2509.4 | 8.3 |
| `ErlangC(target=20 min, p=0.95, clear=5 min)` | heavy | 10434.7 | 1391.0 | -162.0 [-167.1, -156.7] | 5463.3 | 3157.4 | 30.2 |
| `ErlangC(target=20 min, p=0.95, clear=5 min)` | light | 2019.2 | 316.3 | -342.8 [-353.0, -332.2] | 647.7 | 1262.3 | 1.8 |
| `ErlangC(target=20 min, p=0.95, clear=5 min)` | robust | 7552.1 | 1743.1 | -348.1 [-360.3, -335.7] | 3570.2 | 2634.3 | 22.5 |

## Passport control staffing (6 lanes)

Tuning (nominal, best of each family):

- `AllOpen()`: 3664.6
- `Threshold(high=0.75, low=0.5)`: 2242.7
- `ErlangC(target=1 min, p=0.9, clear=15 min)`: 2363.5

| Policy | Scenario | Cost | Std | vs current [95 % CI] | wait_passport | lanes_passport | missed_upstream |
| --- | --- | ---: | ---: | --- | ---: | ---: | ---: |
| `AllOpen()` | nominal | 3664.6 | 173.3 | — | 648.8 | 3015.8 | 0.0 |
| `AllOpen()` | heavy | 5067.4 | 670.7 | — | 1975.5 | 3090.4 | 0.0 |
| `AllOpen()` | light | 3097.6 | 187.9 | — | 236.8 | 2860.8 | 0.0 |
| `AllOpen()` | robust | 3806.8 | 195.3 | — | 791.1 | 3015.7 | 0.0 |
| `Threshold(high=0.75, low=0.5)` | nominal | 2242.7 | 265.5 | -1421.9 [-1441.6, -1401.8] | 779.3 | 1463.4 | 0.0 |
| `Threshold(high=0.75, low=0.5)` | heavy | 3963.2 | 713.0 | -1104.2 [-1122.9, -1084.7] | 2121.5 | 1841.1 | 0.0 |
| `Threshold(high=0.75, low=0.5)` | light | 1123.1 | 145.6 | -1974.6 [-1992.5, -1956.6] | 291.7 | 831.4 | 0.0 |
| `Threshold(high=0.75, low=0.5)` | robust | 2555.2 | 293.3 | -1251.6 [-1272.4, -1230.4] | 925.7 | 1629.6 | 0.0 |
| `ErlangC(target=1 min, p=0.9, clear=15 min)` | nominal | 2363.5 | 255.9 | -1301.2 [-1319.6, -1282.1] | 775.1 | 1588.4 | 0.0 |
| `ErlangC(target=1 min, p=0.9, clear=15 min)` | heavy | 4002.5 | 684.8 | -1064.9 [-1078.7, -1051.2] | 2055.5 | 1945.4 | 0.0 |
| `ErlangC(target=1 min, p=0.9, clear=15 min)` | light | 1207.8 | 148.7 | -1889.8 [-1906.7, -1872.7] | 313.9 | 893.9 | 0.0 |
| `ErlangC(target=1 min, p=0.9, clear=15 min)` | robust | 2689.9 | 283.1 | -1116.9 [-1135.4, -1097.2] | 921.0 | 1768.8 | 0.0 |

## Security staffing (4 lanes, sanity check)

Tuning (nominal, best of each family):

- `AllOpen()`: 2036.9
- `Threshold(high=2, low=1)`: 557.8
- `ErlangC(target=1 min, p=0.6, clear=2 min)`: 554.1

| Policy | Scenario | Cost | Std | vs current [95 % CI] | wait_security | lanes_security | missed_upstream |
| --- | --- | ---: | ---: | --- | ---: | ---: | ---: |
| `AllOpen()` | nominal | 2036.9 | 68.8 | — | 26.3 | 2010.5 | 0.0 |
| `AllOpen()` | heavy | 2111.4 | 11.7 | — | 49.6 | 2060.3 | 0.0 |
| `AllOpen()` | light | 1913.8 | 108.5 | — | 6.7 | 1907.2 | 0.0 |
| `AllOpen()` | robust | 2044.0 | 69.2 | — | 33.5 | 2010.5 | 0.0 |
| `Threshold(high=2, low=1)` | nominal | 557.8 | 25.7 | -1479.1 [-1486.0, -1472.0] | 48.6 | 509.2 | 0.0 |
| `Threshold(high=2, low=1)` | heavy | 656.3 | 25.2 | -1455.0 [-1457.5, -1452.5] | 120.0 | 534.8 | 0.0 |
| `Threshold(high=2, low=1)` | light | 489.0 | 28.0 | -1424.8 [-1435.8, -1413.7] | 9.0 | 480.0 | 0.0 |
| `Threshold(high=2, low=1)` | robust | 577.5 | 28.4 | -1466.5 [-1473.4, -1459.5] | 65.7 | 511.8 | 0.0 |
| `ErlangC(target=1 min, p=0.6, clear=2 min)` | nominal | 554.1 | 25.7 | -1482.8 [-1489.7, -1475.7] | 48.6 | 505.5 | 0.0 |
| `ErlangC(target=1 min, p=0.6, clear=2 min)` | heavy | 647.0 | 23.3 | -1464.3 [-1466.5, -1462.1] | 107.9 | 537.6 | 0.0 |
| `ErlangC(target=1 min, p=0.6, clear=2 min)` | light | 485.9 | 28.0 | -1427.9 [-1438.9, -1416.9] | 9.1 | 476.8 | 0.0 |
| `ErlangC(target=1 min, p=0.6, clear=2 min)` | robust | 572.8 | 27.9 | -1471.2 [-1478.1, -1464.2] | 64.5 | 508.2 | 0.0 |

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
