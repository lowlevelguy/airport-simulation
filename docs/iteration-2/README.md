# Running the arrivals simulation

Running the application without `--arrivals` runs the combined Iteration 2 simulation: the
departure flow, aircraft flows, then arrival passengers driven by queued on-block records. It
writes `airport-events.csv` and takes longer because the aircraft paths use the simulated clock.

The arrivals scenario uses synthetic schedules and service times. The default run writes
`arrival-events.csv` in the working directory:

```sh
./build/debug/Airport_Simu --arrivals
python3 tools/arrival_metrics.py arrival-events.csv
```

For a short, seeded international example:

```sh
./build/debug/Airport_Simu --arrivals --seed 7 --flights 2 \
  --horizon-minutes 1 --min-passengers 3 --max-passengers 3 \
  --international-percent 100 --disembark-delay-minutes 1 \
  --disembark-window-minutes 1 --bags-delay-minutes 1 \
  --passport-lanes 1 --passport-capacity 2 --passport-mean-seconds 1 \
  --events arrivals.csv
python3 tools/arrival_metrics.py arrivals.csv
```

The application accepts `--help` after `--arrivals` for the complete option list. The metrics
report gives per-flight generated/exited/unfinished totals, per-lane entries/completions/mean
and maximum wait/maximum waiting occupancy, mean and maximum service and terminal time, mean
baggage wait, and an unbalanced-event list. Times are simulated seconds; one tick is 500 ms. A
nonzero report exit status indicates unbalanced counts or event pairs, or an exit before bags or
passport processing completed.

The generated schedules, passenger-specific draws, routing, event timestamps, and sorted CSV rows
are reproducible for a fixed configuration and seed. Passport lanes still use worker threads, but
their wake order does not determine the logical service schedule.
