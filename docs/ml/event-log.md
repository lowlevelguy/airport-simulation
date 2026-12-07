# Event log format (SDD-14), as the calibration reads it

SDD-14 fixes the columns of the back end's event log (simulated timestamp, event type, passenger, flight, queue) but not the event names or the queue naming. This page proposes them. The surrogate writes exactly this format (`Airport.write_log()`), and `python -m ml.eval.calibrate` reads it, so a C run that logs in this format can be calibrated against the surrogate with no conversion. Until the back end has a running `main` and an event log, this is a proposal for the back-end branch.

## Columns

CSV, UTF-8, one header line then one line per event, in time order:

```
t_ms,event,passenger,flight,queue
0,CHECKIN_OPEN,,0,
412734,ARRIVE,0,0,
412734,ENQUEUE,0,0,CHECKIN:0
412734,SERVICE_START,0,0,CHECKIN:0
```

| Column | Meaning |
| --- | --- |
| `t_ms` | Simulated time in milliseconds since the start of the run (integer) |
| `event` | One of the names below |
| `passenger` | Passenger number, empty for flight events. It need only be unique within its flight (the C `passenger_t.id` is a `uint8_t`): the calibration names a passenger by flight and number |
| `flight` | Flight identifier |
| `queue` | `STAGE:lane`, the lane within its stage counted from 0 (`CHECKIN:0..11`, `PASSPORT:0..5`, `SECURITY:0..3`, `BOARDING:0..3`), or empty |

## Events

| Event | Passenger | Queue | When |
| --- | --- | --- | --- |
| `CHECKIN_OPEN` | | | The flight's check-in opens (T-180); the flight becomes active (SDD-04) |
| `CHECKIN_CLOSE` | | | T-60 (SRS-T-02) |
| `LINEUP` | | | T-50: the waiting area is shuffled and the gate feeder starts (SDD-05, SDD-07) |
| `BOARDING_OPEN` | | | T-40 (SRS-T-03) |
| `GATE_CLOSE` | | | The gate closes (T-15, SRS-T-04, or later when held) |
| `GATE_HOLD` | | | The gate is held one more minute (gate-hold decision, future) |
| `ARRIVE` | yes | | The passenger is created at the airport (SRS-F-03) |
| `ENQUEUE` | yes | yes | The passenger joins a lane's queue |
| `SERVICE_START` | yes | yes | The lane's server starts serving the passenger. At the gate this is when boarding service begins (T-40 at the earliest), not when the server takes the passenger from the queue to wait for boarding to open: the wait counts until service starts |
| `SERVICE_END` | yes | yes | Its service ends |
| `GATE_AREA` | yes | | Security cleared it into its flight's waiting area |
| `BOARDED` | yes | yes | Boarding service ended: the passenger is aboard |
| `MISSED_CHECKIN` | yes | its lane | Sent away by check-in after T-60 (SDD-08) |
| `MISSED_GATE` | yes | its lane, if in one | Missed the flight at the gate: left in the waiting area at the close, taken from the boarding queue after it, or cleared by security after it |

Other event names are allowed and ignored by the calibration.

## What the calibration derives

From one log: the flight schedule (departure = `CHECKIN_OPEN` time + 180 minutes, N = passengers with `ARRIVE`), and per stage the mean wait from `ENQUEUE` to `SERVICE_START`, the time-averaged queue length and the longest lane queue, and the fractions of passengers with `MISSED_CHECKIN` and `MISSED_GATE`. The surrogate is run on the same schedule and the distributions are compared (`ml/eval/calibrate.py`, plan section 6).
