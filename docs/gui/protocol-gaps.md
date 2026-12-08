# GUI protocol: gaps found while building the front end

Status: open items for the back-end team and the user. The wire format (`src/gui_protocol.h`,
[plan section 6](plan.md#6-back-end-contract)) was **not** changed. Each entry says what the views
need, what the front end does meanwhile, and a proposal. Found on 2026-12-06 while implementing the
front end on the `gui` branch.

| # | Gap | Front end meanwhile | Proposal |
| --- | --- | --- | --- |
| 1 | RESOLVED 2026-12-07: moved to `gui_protocol.h`. **Stage numbers are not defined in the shared header.** The location byte packs a stage and a lane, but nothing says which stage is `0`, `1`, ... or how many lanes each has. | `gui_store.h` assumes the pipeline order of the iteration 1 plan: `0` check-in (12 lanes), `1` passport (6), `2` security (4), `3` gate waiting area (lane = gate), `4` boarding (lane = gate). | Move a `gui_stage_e` and the lane counts into `gui_protocol.h`, so a mismatch fails at compile time like the rest of the contract. |
| 2 | **A flight's registered passengers `N` is not on the wire.** The flight card shows `N` and a "not yet arrived" bar segment (frontend plan 4.6). Passengers are created over time, so `N` cannot be counted. | The card shows `N:--` and the bar is scaled to the passengers seen so far (boarded + in system + missed), without the "not yet arrived" segment. | A `FLIGHT_SIZE` element (`flight_id` u8, `n` u16) sent with `FLIGHT_CREATED` and in every snapshot. |
| 3 | ACCEPTED 2026-12-07: the back end has its own metrics tool, so these counts stay "seen by this front end". **Boarded and missed counters cannot be repaired.** The front end counts boardings (removals from the head of a boarding lane) and missed passengers itself. A front end started late, or one that lost the packet of a removal, under-counts for the rest of the flight, and a snapshot cannot fix it. | Counts are "seen by this front end"; they are correct only for a front end that ran from the start and lost nothing. | A `FLIGHT_COUNTS` element (`flight_id` u8, `boarded` u8, `missed` u8) in snapshots only. |
| 4 | **The missed flag is derived, not reported.** The front end marks a passenger missed from the deadlines (check-in closed while it is not at the head of a check-in lane, or gate closed while it is not at the head of a boarding lane), following SDD-08. Where the back end decides otherwise (for example a passenger already in service at the deadline but not at the head on the wire), the two disagree. | Derived from the iteration 1 rule, sticky while the passenger exists. | None until a disagreement is seen. If one is, a spare location value (for example stage `0xE`, "sent back") or a flag bit would carry it. |
| 5 | **In-service is implied.** Nothing says which passenger is being served. | The head of a lane is the one in service while its stage is open (check-in while its flight is in check-in, boarding while boarding, passport and security always). This holds only if the back end keeps a passenger in its lane on the wire until it leaves it, even when the lane's FIFO pops it at the start of service. | Confirm that rule in plan section 6. Service progress stays an indeterminate pulse unless a service-start element with the drawn duration is added (frontend plan 5.3, rule 7). |
| 6 | RESOLVED 2026-12-07: moved to `gui_protocol.h`. **The deadlines are not shared.** T-180, T-60, T-40 and T-15 live in the iteration 1 plan only. | Hard-coded in `gui_derive.h` (`GUI_T_*`). | Constants in a shared header next to `tick_t`. |
| 7 | RESOLVED 2026-12-07: moved to `gui_protocol.h`. **The socket path is not shared.** | `GUI_SOCKET_PATH` = `/tmp/airport_gui.sock` in `gui_net.h`, overridable with `--socket`. | Put the path in `gui_protocol.h`. |
| 8 | **The simulation speed is not on the wire.** The displayed clock is extrapolated between packets at the speed. | `REALTIME_TO_SIMULATION_MULTIPLIER` from `clock.h` (both sides are built together, so they agree as long as the speed is a compile-time constant). | Only needed if the speed becomes a run-time setting: then a byte in the heartbeat. |
| 9 | **`departure_tick` is a wrapping u16.** A flight created more than about 273 simulated minutes (half the tick range) before its departure reads as past. | Ticks are compared modulo 2^16 (`gui_tick_diff()`), which is correct within that range. The same limit applies backwards: a closed flight still stored more than about 273 minutes after its departure reads as scheduled again. | Keep flights announced less than 4.5 hours ahead (check-in opens at T-180), stop listing a flight in snapshots once it has departed, and document the limit in plan section 6. |
| 10 | **Flights are never removed by an update.** | A flight stays (closed) until a snapshot omits it or another flight is assigned its gate. | Fine with periodic snapshots; noted so that the back end keeps sending them. |
| 11 | RESOLVED 2026-12-07: a snapshot sends `PASSENGER_CREATED` for passengers not yet routed (plan.md, 6.1); the store already applies it, so the workaround becomes unnecessary. **A passenger still walking in cannot be listed in a snapshot.** Snapshots carry no `PASSENGER_CREATED` and list only passengers in lanes, so a passenger created but not yet routed is "omitted" by every snapshot taken while it walks in; removing it would make its next move unknown, and it would vanish until the following snapshot. | A snapshot keeps an unrouted passenger it could not list, once: an unrouted passenger that has already survived one snapshot is removed by the next. | Either allow `PASSENGER_CREATED` in snapshots for passengers not yet routed, or state in plan section 6 that a passenger is routed within one snapshot period of its creation. |

Not gaps, by design: aircraft phases are now reported by the back end, with planned durations
for service phases (queueing phases are stepped — see `docs/iteration-2/aircraft.md` §10 for
the phase mapping), and arriving passengers are reported too (DEPLANE/PASSPORT stages, the
`ARRIVALS` capability bit); there is no hello, version, ACK or reconnect.

## How the synthetic feed is told apart

The synthetic feed must never be mistaken for the back end, and there is no hello to say so. It
binds its own sending socket to the front end's path plus `.simfeed`; the real back end sends from
an unbound socket. The front end reads the sender's address with `recvfrom()` and shows `SIM FEED`
for those packets. This uses only transport metadata, so the wire format is unchanged.

The socket is created owner-only (mode 0600), so only the user's own processes can send to the
front end; the suffix only chooses the `SIM FEED` label and grants nothing. A stale file at the
path is removed only if it is a socket owned by the same user; otherwise the front end refuses to
start rather than delete someone else's file.
