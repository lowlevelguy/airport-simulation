# M1 surrogate speed

Machine: x86_64, 20 logical CPUs, Linux 6.8.0-40-generic, Python 3.12.3. One process, one core. Regenerate with `python -m ml.eval.speed`.

Compiling the numba core takes 10 s once per process (the state is a jitclass, which numba cannot cache on disk).

| Measure | Time per call |
| --- | ---: |
| Build a scenario (nominal) | 0.43 ms |
| Episode, current behaviour | 0.81 ms |
| Episode, current behaviour, heavy | 1.24 ms |
| Episode, RequiredRate allocating the pool every minute | 10.99 ms |
| Episode, gate policy on every flight | 0.85 ms |

| Environment (random actions) | Steps per second |
| --- | ---: |
| CheckinAllocationEnv | 20,214 |
| GateHoldEnv | 2,329 |

The plan's estimate was well under 10 ms per episode (section 6).
