# AI Smart Airport: GUI Plan

Status: planning only. The GUI is built after the iteration 1 stage module lands on `master`. Items marked *proposed* are not agreed yet, and the open items in section 8 are undecided.

**Scope.** This plan covers the whole GUI subsystem, which has two components joined by a socket:

- the **front end**: the program that draws the airport (detailed in [the frontend plan](frontend-plan.md));
- the **telemetry thread**: the back-end thread that observes the simulation and talks to the front end.

**The front end is a separate executable, built from its own CMake target, and runs as a separate process from the back end.** The two share no code or memory: only the socket and the protocol header (section 6.1) tie them together. Only the front end links the graphics library, so the back end builds and runs without it. The telemetry thread, by contrast, is a thread inside the back-end executable.

The telemetry thread lives in the back end's code, but it exists only to serve the GUI, so it is planned here. Its interface to the rest of the back end is the observation interface (section 7).

## 1. Process

The GUI does not follow ASPICE. It uses a game-development process: a lightweight design document (this plan), a prototype, a vertical slice, then production and polish, with a short playtest after each stage.

| Stage | Goal | Done when |
| --- | --- | --- |
| Prototype | Prove the pipeline from back end to screen | A window shows rectangles for the passengers of one flight moving through the stages, fed over the socket |
| Vertical slice | One flight looks like the final game | The global view and one interior view (the check-in hall, proposed) use real sprites, animation and the HUD for one flight end to end |
| Production | The full game | Every view, up to 4 flights, every HUD element and every asset |
| Polish | Make it feel good | Animation tuning, bug fixing, complete asset register |

Playtest after each stage: team members watch a run, then list what is unclear, ugly or wrong. The rectangles prototype is the fallback if time runs short.

**Branching.** Work happens on the `gui` branch, which starts from `master` and only picks up changes by merging `master` in. Work that the GUI needs from the back end (the observation interface, section 6) lands on `master` first, once reviewed.

## 2. Pitch and pillars

**Pitch:** a 2D management-simulation view of an airport, in the manner of a building-based world map with contextual interior views, with Game Dev Tycoon as a structural reference. The player watches a pixel-art airport run: passengers queue at check-in, passport control, security and the gate, and a HUD shows who makes the flight and who misses it.

**Pillars:**

- **Readable at a glance:** queues, deadlines and missed passengers are visible without explanation, whichever view is open.
- **8-bit charm:** a consistent 8-bit 2D sprite look with a small shared palette.
- **Honest:** the scene shows the true back-end state. Nothing is shown that the back end did not report.

The first version is read-only: it observes the back end and does not control the simulation.

**Plane traffic and arrivals.** Iteration 1 leaves both out of scope, but the GUI is planned for the whole airport and does not wait for them: the front end has an airfield view and an arrivals view, which it draws only when the back end reports aircraft and arriving passengers (capability bits, section 6.2). The records the back end would need to report are *proposed* in [the frontend plan §6.3](frontend-plan.md#63-plane-traffic-and-arrivals-what-the-back-end-would-report). Until then a scripted synthetic feed drives them, and the HUD says so.

## 3. Views

The front end has one global view, one interior view per departure stage, an airfield view and an arrivals view. A persistent HUD is drawn over all of them.

| View | What it shows |
| --- | --- |
| Global view | The airport as a building-based map, one building per stage, used to choose the interior view. Each building carries status indicators (queue length, deadline alerts) so nothing important is hidden while another view is open. |
| Check-in hall | Up to 12 counters, 3 per flight, with the passenger waiting line of each flight |
| Passport control | 6 booths shared by all flights, each with its own line |
| Security | 4 lanes shared by all flights, each with its own line |
| Gate area | Up to 4 gate waiting areas with their seated passengers, and one boarding lane per flight with its line |
| Airfield | The runway as a shared resource, the 4 stands, the taxilane and connectors, every aircraft reported, and the approach and holding queues for the runway (capability `AIRCRAFT`) |
| Arrivals | Arriving flights' doors, the passport lanes and the curb exit (no baggage claim, as departing passengers carry no baggage), with the passengers of arriving flights flowing from the aircraft to the curb (capability `ARRIVALS`) |

**Persistent HUD:** simulation clock; flight cards (identifier, scheduled departure, countdown, registered passengers N, boarded and missed counts); banners for check-in opens and closes, boarding opens and gate closes; the arrivals counters (passengers in the arrivals flow, aircraft on the airfield, passengers out); and, while the airfield or arrivals view is open, cards for the arriving flights in place of the departing ones.

Every view is a projection of one model of the whole airport (section 6). Choosing a view changes only what is drawn, never what the front end receives.

## 4. Art and assets

- Style: 8-bit 2D, one shared palette (`#3f2631` outline, `16 x 16` native grid). Sourced from Kenney's CC0 1.0 `Tiny` series (`Tiny City`, `Tiny Factory`, `Tiny Town`, `Tiny Ski`) plus matching Kenney pixel UI/cursor/font packs; see [the frontend plan §3](frontend-plan.md#3-visual-style-sprite-sourcing-and-missing-asset-rules) for the palette, missing-sprite list, and style-matching authoring rules.
- Asset register: `assets/ASSETS.md` lists source, author and licence of every asset before it is used.

## 5. Technical notes

- Graphics library: **Raylib (`6.2`) in C11**, isolated behind a thin pointer-based `gfx_backend` wrapper (see [the frontend plan §2](frontend-plan.md#2-graphics-library-decision)).
- Virtual resolution: `640 x 360`, integer-scaled (`2x` at 720p, `3x` at 1080p, `4x` at 1440p) via an integer-zoom `Camera2D` at `60 FPS` (see [the frontend plan §4](frontend-plan.md#4-virtual-resolution-scaling-and-exact-ui-layout)).
- Executables: the back end and the front end are two separate executables (separate CMake targets, separate processes). The front end target is optional in the build, so back-end builds, tests and sanitizer runs never need the graphics library.
- Front-end threads: the rendering loop on the main thread (Raylib/OpenGL requires this), and one communication thread that applies the stream from the back end to the model of the airport. The render loop copies a snapshot of the model under a mutex once per frame.
- The model is a plain copy of the back end's state. Animation state belongs to the views, not to the model.
- Dependencies on the back end: the observation interface and event feed (section 6), stable run-unique passenger and flight IDs so that sprites can be tracked, and the simulated clock speed (default 80 times real time).

## 6. Back-end contract

The telemetry thread sends and the front end receives, UDP-style: **no connection, no ACK, no retransmission**. The thread is always sending, the front end can start listening at any moment, and the periodic snapshot repairs whatever was lost. "Server" and "client" are avoided because the telemetry thread pushes. The transport is a UNIX domain **datagram** socket (`AF_UNIX`, `SOCK_DGRAM`): one packet is one datagram, delivered whole or not at all, with no framing to recover and no IP or UDP layer. The front end binds the socket path; the back end sends non-blocking and ignores errors (a missing or slow front end just means skipped packets, which the next snapshot repairs).

### 6.1 Format

- Strictly binary. No text formats.
- All integers are fixed-width and little-endian, since both ends run on the same machine.
- The contract lives in one header (`src/gui_protocol.h`) included by both sides, so a mismatch fails at compile time. It also reuses the back end's `tick_t`.
- A packet is a **header** followed by `count` **elements**. Every element is **4 bytes**, `[type u8][u8][u16]`, so the decoder checks that the datagram holds `count` elements. Aircraft elements wait for the back end to model aircraft.

**Header, 8 bytes, no padding:**

| Offset | Size | Field | Notes |
| --- | --- | --- | --- |
| 0 | u8 | `magic` | `0xA5`, for Airport 5imulation |
| 1 | u8 | `kind` | `0` update, `1` snapshot, `2` heartbeat; anything else is discarded |
| 2 | u16 | `count` | Elements that follow. Reserved for a heartbeat |
| 4 | u16 | `seq` | Counts updates and snapshots only, and wraps. Reserved for a heartbeat. Only used to count dropped packets |
| 6 | u16 | `tick` | Simulation tick (`tick_t`) when the packet was built |

**Elements, 4 bytes each** (offset 0 `type`, then the fields of that type, in the order of the table):

| Type | Value | `u8` | `u16` | Meaning |
| --- | --- | --- | --- | --- |
| `FLIGHT_CREATED` | `0` | `flight_id` | `departure_tick` | A departing flight exists and leaves at that tick. Its state (registration, boarding, closed) is derived by the front end from the tick and from what passengers do at its gate; there is no flight-state or flight-removal element |
| `PASSENGER_CREATED` | `1` | `flight_id` | `passenger_id` | A passenger exists but has **not been routed to a lane yet** (still walking in), and belongs to that flight |
| `FLIGHT_ASSIGNED` | `3` | `flight_id`, `check_in_group`, `gate` (three `u8`) | | The flight's three check-in lanes (`3 * group .. 3 * group + 2`) and its gate. Sent right after `FLIGHT_CREATED`. The gate is also the flight's tag slot (four gates, four departing slots) |
| `PASSENGER_MOVED` | `2` | `location` | `passenger_id` | The passenger is now in that lane, appended **at its tail** (queue order is arrival order); `0xFF` means removed (boarded, missed the deadline or left) |

`location` packs the stage in the low nibble and the lane in the high one. There is **no transit location**: a move is instantaneous in the model, and the front end animates the walk (the walk time is taken from the service time of the stage by the back end). `passenger_id` is run-unique.

**Snapshots** are built from a global state object that the simulation modules update as they report changes, next to the update buffer; they never read the buffer. A snapshot lists every live flight, then the passengers in each lane head to tail as `PASSENGER_MOVED` elements. A passenger that is **absent** from a snapshot is removed by the front end, which is how a lost removal is repaired. A snapshot sends `PASSENGER_CREATED` **only for passengers that are created but not routed to a lane yet** (they are in no lane, so a snapshot would otherwise omit them and the front end would remove them), and `PASSENGER_MOVED` for every routed passenger. A routed passenger first seen in a snapshot gets its flight from the check-in lane group or gate it stands in (`FLIGHT_ASSIGNED`); one in a shared passport or security lane has no known flight and wears the reserved **unknown-flight tag** (frontend plan 3.2) for the rest of its stay. This edge case is rare and not worth bytes.

A datagram shorter than the header or than `count` elements, with a wrong `magic` or with an unknown `kind` or element type is discarded, and the next one is read: there is nothing to resynchronise. A heartbeat's `count` and `seq` may hold any value and are ignored (the codec writes zero and reads zero).

### 6.2 Model of communication

The back end pushes, and the protocol flows in that direction only: there is no hello and no version handshake (the front end and the back end are built together). There are no subscriptions: the front end tracks the whole airport whichever view is open, and the cost is small (at most 240 passengers plus lanes and flights).

| Message | Direction | Purpose |
| --- | --- | --- |
| State update (kind 0) | Back end to front end | One or more changes of state, applied on top of the stored state. One packet per transition (*tentative*) |
| Snapshot (kind 1) | Back end to front end | The complete state, sent periodically (proposed: about once per second). It **replaces** the stored state and drops whatever it omits, so a lost update never leaves a ghost for long. The front end applies it without playing a transition unless the per-variable rule of the frontend plan (5.3, rule 2) says the change is a single step |
| Aircraft and arrival events *(not defined: waits for the back end to model them)* | Back end to front end | Aircraft phase changes (with the planned duration when `AIRCRAFT_TIMING` is set), runway occupancy and queue changes, arriving flight states, and arrival stage entries and exits. The snapshot grows by the aircraft, runway and arrival lane records. The **capability bits** (`AIRCRAFT`, `AIRCRAFT_TIMING`, `ARRIVALS`; *proposed*) are a state variable carried in every snapshot, since there is no handshake to carry them |
| Heartbeat (kind 2) | Back end to front end | Liveness only, carrying the tick; `count` and `seq` are reserved and ignored. Sent on the sender thread's real-time timer (proposed: about 100 ms), and **skipped when any other packet was sent within the period** |

**Failure detection.** Any packet carries the tick, so a packet of any kind shows the back end is alive. Three heartbeat periods with no packet at all mean the back end is hung (or not running). A tick that does not advance across packets means the simulation clock has stalled. Between packets the front end extrapolates time from the last tick and the simulation speed.

**Back-end side.** The simulation threads push updates into an overwriting ring buffer without blocking, so the timing of the simulation never depends on the front end. One sender thread drains the ring onto the socket. If the front end stalls and the ring fills, the oldest entries are overwritten. The front end only *counts* the gap (from `seq`, a statistic); it does not change how it behaves. The next snapshot replaces the stored state and corrects any loss or drift.

Control messages (pause, speed change) are not part of the first version. They would need a separate channel later, because this protocol flows in one direction only.

## 7. Telemetry thread and observation interface

**Telemetry thread (back-end side).** It owns the socket and everything on the back end's side of section 6:

- creating the datagram socket and sending to the front end's socket path, non-blocking and ignoring every send error (no front end listening is a normal state);
- draining the ring buffer into update packets;
- building a snapshot from the global state object about once per second, which also repairs anything lost to an overflow;
- sending the heartbeat on its own real-time timer, skipped when another packet went out within the period.

It is one thread (proposed), waiting on the ring with a timeout equal to the heartbeat period, so a single wait covers both the events and the heartbeat. It only reads simulation state and never blocks a simulation thread.

**Observation interface.** The boundary between the core and the telemetry thread: a read-only way to read the full state, and the event feed that fills the ring buffer. The core posts events through it and the telemetry thread never reaches into stage internals. Its header is reviewed and merged into `master` before the GUI starts using it, and its place in the back end's architecture is then described in the SAD.

## 8. Risks and open items

Front-end design choices (graphics library, sprite sourcing and custom-asset rules, `640 x 360` exact layout, `60 FPS` target, and `80x` animation behaviour) are now settled in [the frontend plan](frontend-plan.md). Remaining open items on the back-end/protocol side and shared semantics:

- **Inter-stage transitions (settled):** the back end keeps instantaneous stage transitions (SDD-02) and the protocol has no transit location; the front end animates the walk, and the back end subtracts the walk time from the service time. On the front end, [the frontend plan §5.2](frontend-plan.md#52-honest-animation-at-80x-simulation-speed) keeps logical state authoritative while showing brief non-blocking walkway couriers and `180 ms` exit pops.
- **Plane traffic and arrivals model** (back-end semantics, *proposed* in [the frontend plan §6.3](frontend-plan.md#63-plane-traffic-and-arrivals-what-the-back-end-would-report)): shared or separate passport booths, whether an airframe arrives and then departs, the runway policy (one shared runway assumed) and the number of active arriving flights (4 assumed).
- **Message list (settled, section 6.1):** the header and the flight and passenger elements. Still to be defined: the aircraft and arrival elements and the capability bits.
- **Overflow policy details:** the ring buffer size, and the periods of the heartbeat (proposed 100 ms) and the snapshot (proposed about one second).
- **Missed and sent-back passengers:** exact back-end send-back rule depends on iteration 1; front-end missed-passenger pop/counter behaviour is specified in [the frontend plan §5.2](frontend-plan.md#52-honest-animation-at-80x-simulation-speed).
- **Controls** such as pause or speed change: not in the first version (read-only local inspection controls are defined in [the frontend plan §5.1](frontend-plan.md#51-read-only-controls)).
- **Risk: art takes longer than expected.** Mitigation: the rectangles prototype keeps the pipeline testable, and custom assets are limited to the nine airport-specific groups listed in [the frontend plan §3.3](frontend-plan.md#33-missing-sprites--style-matching-design-rules).
