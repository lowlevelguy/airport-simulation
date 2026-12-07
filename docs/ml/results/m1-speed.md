# M1 surrogate speed

Machine: Intel64 Family 6 Model 154 Stepping 3, GenuineIntel, 12 logical CPUs, Windows 11, Python 3.13.3. One process, one core. Regenerate with `python -m ml.eval.speed`.

Compiling the numba core takes 19 s once per process (the state is a jitclass, which numba cannot cache on disk).

| Measure | Time per call |
| --- | ---: |
| Build a scenario (nominal) | 0.97 ms |
| Episode, current behaviour | 1.53 ms |
| Episode, current behaviour, heavy | 2.09 ms |
| Episode, Erlang-C on check-in and passport every minute | 12.24 ms |
| Episode, gate policy on every flight | 2.09 ms |

| Environment (random actions) | Steps per second |
| --- | ---: |
| CheckinStaffingEnv | 49,551 |
| StageStaffingEnv(passport) | 83,804 |
| StageStaffingEnv(security) | 87,843 |
| GateHoldEnv | 2,253 |

The plan's estimate was well under 10 ms per episode (section 6).
