# ML: training the decision policies

Offline training of the airport's decision policies (lane staffing, gate hold), per [docs/ml/plan.md](../docs/ml/plan.md). Nothing here is built or linked by the C project.

## Set up

```sh
python -m venv ~/.venvs/airport-ml
~/.venvs/airport-ml/Scripts/python -m pip install -r ml/requirements.txt \
    --extra-index-url https://download.pytorch.org/whl/cpu      # bin/python on Linux
```

Run every command from the repository root with the root on `PYTHONPATH` (`PYTHONPATH=. python -m ...`). The numba core compiles in about 20 s at the start of each process.

## Commands

| Command | What it does |
| --- | --- |
| `python -m pytest ml/tests -q` | Unit tests of the surrogate, environments, baselines and calibration (about a minute) |
| `python -m ml.eval.baselines` | M1 baseline numbers on the validation seeds: `docs/ml/results/m1-baselines.md` |
| `python -m ml.eval.speed` | Surrogate speed: `docs/ml/results/m1-speed.md` |
| `python -m ml.eval.calibrate RUN.csv ...` | Calibration against C event logs ([event-log.md](../docs/ml/event-log.md)); `--self-test` checks the script on surrogate logs |
| `python -m ml.train.launch` | All M2/M3 training runs (5 learner seeds per method), resumable; results in `ml/runs/` (not committed) |
| `python -m ml.train.staffing --method ppo --seed 0` | One check-in allocation run (`cem`, `dqn`, `ppo`) |
| `python -m ml.train.gate --method dp --seed 0` | One gate-hold run (`search`, `qlearning`, `dp`) |

## Layout

```
sim/        the surrogate: params, scenario (all random draws, per seed), core (numba
            discrete-event simulation), airport (costs, metrics, event log, episode runner),
            features, envs (gymnasium), aircraft (finalised iteration-2 parameters and the
            arrival schedule generation), seeds
policies/   baselines (current behaviour, the allocation baselines and allocator, gate
            baselines) and the policy forms of the learned methods
eval/       evaluation and paired comparison, baselines report, speed, calibration
train/      training scripts and the launcher
tests/      unit tests
```

## The surrogate in one paragraph

A discrete-event simulation of the passenger side of the iteration 1 model, following the C stage code where the two differ in detail: a passenger joins the lane with the fewest passengers queued (the one in service is not counted, ties go to the lowest lane), service times are exponential capped at five means and rounded up to 500 ms ticks, check-in serves until T-60, and at T-50 the gate waiting area is shuffled and a feeder moves passengers to the boarding lane at random times (4 N per hour, then 0.8 N per hour from T-40), with one last move at the gate close. All random draws are made per seed before the run and attached to passengers and flights, so policies compared on a seed see the same passengers and service times. Scenario kinds: nominal, heavy, light, robust (service 20 % slower). Seeds: training 0-999, validation 1000-1199, test 1200-1699 (reports only).
