# GUI work log

One entry per session, newest first, for the GUI subsystem (the front end and the
back end's telemetry thread). It is separate from `LOG.md` so that the `gui` branch and
the iteration branches do not conflict on the same file. Each entry records what
changed and the reasoning behind decisions that are not obvious from the files.

---

## 2026-12-07 — Shared constants moved into the protocol header

`gui_protocol.h` now holds what both sides must agree on (protocol gaps 1, 6 and 7): the stage
numbers (`gui_stage_e`), flights, gates and lanes per stage, the deadlines `GUI_T_CHECKIN_OPEN`,
`GUI_T_CHECKIN_CLOSE`, `GUI_T_BOARD_OPEN`, `GUI_T_GATE_CLOSE`, `GUI_TICKS_PER_MIN`, and
`GUI_SOCKET_PATH`. The front end's own copies were removed (and the static assert that kept two
copies of the check-in deadline equal). GUI build on the Memory platform: no warnings, 30 of 30
tests pass.

- **Snapshots and walking-in passengers (gap 11):** a snapshot sends `PASSENGER_CREATED` for
  passengers created but not yet routed, as agreed earlier ("publish created passengers as long as
  they haven't been routed yet"), so they are not removed as absent. The store already handled it.
- **Counters (gap 3):** accepted as "seen by this front end", the back end has its own metrics.
- **Open, waiting for the user:** `N` on the wire (a `FLIGHT_SIZE` element), and the rule that a
  passenger stays in its lane on the wire until it leaves (gaps 2, 4 and 5).

---

## 2026-12-07 — Plans reconciled with the protocol

Documentation only. `plan.md` section 7 and `frontend-plan.md` section 6 still described the old
design (hello and handshake, full-state messages, service-start events with a duration, an aircraft
record contract); they now follow the protocol decisions of section 6 of the broad plan.

- **Front-end model:** built from update and snapshot packets; flight state, `N`, the counts and
  every discrete event (stage exit and entry, boarding, miss) are **derived by the front end**.
  Counts are therefore "since the front end connected".
- **Simulation speed is estimated** from packet ticks against the front end's clock; the protocol
  does not carry it. The service progress bar is always the indeterminate busy pulse, because
  durations are not on the wire.
- **Aircraft** are proposed as a location per aircraft (ID = flight ID, no rotation, runway
  occupancy and strips derived), not records with durations. Capability bits become a snapshot
  state variable, treated as clear until received. Neither is on the wire yet.
- **Settled in the broad plan's open items:** no transit location (the front end animates the walk,
  the back end subtracts it from service time); message list settled except aircraft and arrivals.
- **Checked:** GUI build on the Memory platform and all 14 tests pass after merging the `src/frontend`
  rename; `gui_checks.py` passes.
- **Merged with the front end implementation** pushed to `gui` by the orchestrated agent in the
  meantime (next entry); this entry's build and test check was run on the scaffold before that merge.

---

## 2026-12-06 — Front end implemented (modules, transport, feed, views)

Built by an orchestrator with implementer subagents on disjoint files, merged into `gui` one
module at a time; an independent verifier (which had not seen the code) checked store, derive,
anim and layout and found 8 bugs, all fixed with regression tests.

- **Modules** (`src/frontend/`): `gui_store` (model: flights, passengers, 30 lane FIFOs, seq
  tracker), `gui_derive` (flight state, countdowns, stats, missed rule, banners, flow meters),
  `gui_link` (LIVE/STALLED/LOST, displayed tick), `gui_net` (non-blocking `AF_UNIX`
  `SOCK_DGRAM` receiver, polled once per frame on the main thread, so no locks), `gui_anim`
  (hop rule, walks, ghosts), `gui_layout` (queue pitch, bays, serpentine, hit boxes),
  `gfx_raylib`/`gui_font`/`gui_draw` (the only raylib caller; all art in code), `gui_app`,
  `gui_hud`, `gui_views` + one file per view, `main.c`; `sim/` holds the synthetic scenario and
  the `sim_feed` sender.
- **Stage numbering** 0..4 = check-in, passport, security, gate area, boarding (gap 1).
- **Snapshots:** clear assignments and lanes, keep counters of flights listed again; evict
  unlisted flights first when the table is full; keep an unrouted passenger once (it cannot be
  listed; gap 11); a backwards `seq` is a sender restart, not 65k drops.
- **Shared check-in groups:** a lane belongs to the group holder whose check-in is still open
  (earliest departure), else the latest departure (`gui_store_flight_of_group`).
- **Missed:** derived from the deadlines, sticky (gap 4). **In service:** lane head while the
  stage is open (gap 5). **Boarded:** removals from a boarding head.
- **Link:** `LOST` before any packet; `STALLED` after 300 ms without a tick change; `LOST` 300 ms
  after the last packet; the tick freezes at the last received value when not live, so a run
  that ends by losing its sender renders deterministically.
- **Animation:** walks are linear, slot shifts ease out; a passenger first learnt from a
  snapshot snaps; `gui_anim_reset_view` snaps everyone on the next frame.
- **Assets:** none downloaded; sprites, tiles and font are pixel maps ported from
  `gui_mockup.py` (0 differing pixels for the passenger sheet).
- **Socket security:** the front end's socket is created owner-only (umask 0077) and a file
  at the path is unlinked only when it is a socket of the same user.
- **Synthetic feed:** `sim_feed --socket P --speed X` binds `P.simfeed` (shown as `SIM FEED`);
  22 s scenario, 4 flights, a snapshot every 2 s, one deliberately dropped update (seq 27) that
  produces an unknown-flight passenger, a heartbeat-only tail. `airport_gui --scene --at MS`
  runs the same scenario in-process at a fixed 20 ms frame for golden images.
- **Protocol gaps** recorded in `docs/gui/protocol-gaps.md` (11 items); wire format unchanged.
- **Disk:** the C: drive filled up mid-run (WSL disk image 51.8 GB, partly from per-agent
  build directories under `~/ab`) and WSL stopped; after the user freed space the run went on
  with four fixed build directories sharing one raylib download.
- **Integration:** `gui_derive_apply()` evaluates the missed rule at each datagram's own tick
  (before an update, after any packet); without it the live run counted one missed passenger
  fewer than the in-process run, because a frame can receive the deadline and the removal
  together. The scenario announces flights 240 minutes ahead (gap 9). `--scene --at` draws only
  its last second (every animation is shorter), so golden runs take about 2 s.
- **Tests:** golden images of views 1-5 at the busy moment, a pinned inspector and the frozen
  end of the run (`tests/gui/golden/scene_*.png`, `tests/gui/gui_golden.sh`, rewritten with
  `SIM_GUI_UPDATE_GOLDEN=1`), and `gui_e2e` (`tests/gui/gui_e2e.sh`): `sim_feed` over the socket
  to a headless `airport_gui --exit-when-lost`, whose state dump and last frame must equal the
  in-process run's. `.gitattributes` keeps `*.sh` LF.
- **Second verification** (views, HUD, app, transport, feed): no crash or sanitizer report,
  malformed datagrams leave the model untouched; fixed: the check-in view's shared-group lookup,
  stale banners (dropped once their event has passed), banners firing twice after a rewind
  (high-water tick), the inspector's WAIT field, the bottom strip's latest event, Esc/Tab
  clearing the selection, and the gate bays' parked noses. Recorded instead of changed: the
  `SIM FEED` tag placement and the countdown labels (plan section 9).

---

## 2026-12-06 — Protocol elements

Decided with the user and implemented in `src/gui_protocol.*` (`gui_element_encode/decode`).

- **Three element types, 4 bytes each** (`[type][u8][u16]`): `FLIGHT_CREATED` (flight_id,
  departure_tick), `PASSENGER_CREATED` (flight_id, passenger_id; only until routed),
  `PASSENGER_MOVED` (location stage-low/lane-high, passenger_id; `0xFF` is removed). The header
  decoder now also checks the datagram holds `count` elements.
- **No removal types and no flight-state type:** removal is a move to `0xFF`; a lost removal is
  repaired because a snapshot simply omits the passenger. Flight state is derived from the
  departure tick and what happens at the gate.
- **No transit location:** the walk is animated by the front end, its time subtracted from the
  stage's service time by the back end; a move that arrives mid-walk retargets.
- **Snapshots** come from a global state object, not from the update buffer.
- **`FLIGHT_ASSIGNED` (type 3, `[flight_id][check_in_group][gate]`):** the three check-in lanes
  and the gate of a flight; the gate is the tag slot.
- **Snapshots send no `PASSENGER_CREATED`:** a passenger first seen in one gets its flight from
  the check-in group or gate it stands in; otherwise it wears a reserved **unknown-flight tag**
  (ninth pattern, bottom bar in Slate Light). Rare, so not worth bytes.
- Aircraft elements wait for the back end.

---

## 2026-12-06 — Protocol header

Header agreed with the user and implemented; the element format is deliberately parked.

- **Header (8 bytes, no padding):** `magic` u8 `0xA5`, `kind` u8 (0 update, 1 snapshot, 2
  heartbeat), `count` u16, `seq` u16, `tick` u16 (`tick_t`, as the back end). Little-endian.
  `src/gui_protocol.h/.c` with `test_gui_protocol` (12 tests: byte layout, round trips, bad
  magic, bad kind, short datagram, heartbeat reserved fields, sequence gaps and wrap-around).
- **Dropped on the user's argument:** the version byte (a second magic in effect), the
  "distrust after a gap" idea (snapshots replace everything anyway, so a gap is only a counter),
  the hello and any front-end-to-back-end traffic, and the immediate snapshot after a gap.
- **Heartbeat is a third kind** with `count` and `seq` reserved, and is skipped when another
  packet was sent within the period. Any packet carries the tick, so it also shows liveness.
- **`kind` snapshot stays**, for clearing (replace the stored state, drop what it omits); whether
  to animate is a separate, per-variable rule (animate only single steps, otherwise snap),
  which replaces the old "snap beyond 3 slots or after a resync" rule 2 of the frontend plan.
- **The u16 tick** follows from `tick_t` in `clock.h`; at 80x it wraps after about 6.8 minutes of
  real time, so receivers must compare ticks modulo 2^16. `seq` is u16 for the same size reason.
- **Transport:** UDP-like semantics (no connection, ACK or retransmission), carried by an
  `AF_UNIX` `SOCK_DGRAM` socket (decided; no UDP layer, so no raw socket either). The front end
  binds, the back end sends non-blocking and ignores errors.
- **Parked:** the element format; passenger-centric movement is the leading candidate (a slot
  index was called fragile by the user, so run-unique IDs are likely the key); one packet per
  transition is tentative; where the telemetry state lives.

## 2026-12-05 — Move `src/gui` to `src/frontend` and verify Desktop + Memory builds

Moved the front-end scaffolding from `src/gui/` to `src/frontend/`, renamed
`main_gui.c` to `main.c`, and updated `CMakeLists.txt`, `src/frontend/CMakeLists.txt`,
`tests/CMakeLists.txt`, and `docs/gui/frontend-plan.md` to match.

Verification:

- **Standard presets (`debug`, `asan`, `tsan`, `valgrind`, `helgrind`):** all 5 pass
  `11/11` (`test_gui_layout` plus all 10 back-end tests) with zero warnings.
- **Raylib `Memory` platform (`-DSIM_BUILD_GUI=ON -DSIM_GUI_PLATFORM=Memory`):** passes
  `13/13` (`test_gui_layout`, `gui_render`, `gui_golden`, and all 10 back-end tests).
- **Raylib `Desktop` platform (`-DSIM_BUILD_GUI=ON -DSIM_GUI_PLATFORM=Desktop`):** builds
  cleanly with zero warnings, runs under X11 + OpenGL 3.3 (Mesa Intel) in both
  `--frames 30` windowed mode and `--frames 10 --screenshot` mode, and passes `11/11`
  CTest targets. On this host's tiling window manager (`1898 x 1025` tiled size),
  `Camera2D` integer zoom selects `2x` (`1280 x 720` centred at `(309, 152)` with
  black bars), and downsampling the cropped `2x` region matches `tests/gui/golden/smoke.png`
  pixel-for-pixel (`diff_bbox = None`).

---

## 2026-12-05 — GUI scaffolding

First code on the `gui` branch. Kept deliberately small.

- **Build:** `-DSIM_BUILD_GUI=ON` adds `src/gui/` (off by default, so the back end and its tests
  never fetch raylib). raylib 6.2 comes from `FetchContent`, pinned to the tag. `-DSIM_GUI_PLATFORM=Memory`
  selects raylib's headless software renderer.
- **Files:** `gfx_backend.h` (7 functions: open, close, should-close, frame begin and end, rect,
  screenshot) with `gfx_raylib.c` the only file that includes `<raylib.h>`; `gui_layout.h/.c` (the
  screen partition and the queue pitch and capacity maths, pure); `gui_palette.h`; `main_gui.c` (a
  60 FPS loop that draws the partition and a sample queue; `--frames N` and `--screenshot FILE`
  for headless runs). Nothing else from section 6.1 of the frontend plan yet.
- **Tests:** `test_gui_layout` (capacities 18, 17, 15; the 14, 13, 12 gait limits; sprites never leave
  the lane for 1..240 passengers; the partition) and, on the Memory platform, `gui_render` plus
  `gui_golden`, a byte comparison with `tests/gui/golden/smoke.png`. Passes plain and under
  ASan and UBSan, with no warnings under `sim_warnings`. `-Wno-aggregate-return` applies to
  `gfx_raylib.c` only.
- **Decisions found by running it:**
  - raylib already has a software platform, so the planned `gfx_soft.c` second backend is
    dropped (plan updated).
  - The first smoke test passed on a blank image, which is why the golden comparison exists.
  - An offscreen `RenderTexture2D` reads back blank on that platform and its screen read-back
    is upside down and BGRA. The canvas is now drawn to the window under an integer-zoom
    `Camera2D` (no render texture), and the read-back quirks are fixed in the Memory-only
    branch of `gfx_save_screenshot`.
  - `libm` must be linked explicitly on the Memory platform.
- **MISRA 17.7 and `(void)`:** none needed so far, so `.agents/STYLES.md` is untouched. When the
  model code starts locking mutexes, drop rule 17.7 as the user asked, in the same way as
  iteration 1 (identical edit, so the merge is clean).
- Not verified: the Desktop platform (no GL or display in this environment); only the
  shared drawing code and the Memory platform were run.

---

## 2026-12-04 — Plane traffic and arrivals added to the GUI plan

User observed that plane traffic and arrivals had been forgotten. Iteration 1 leaves both
out of scope, but the GUI plan does not depend on that, so both are now planned and
wireframed. Documentation and tools only; no GUI code yet.

- **Views:** `6 AIR` (airfield) and `7 ARR` (arrivals) join the five existing views. The
  airfield shows the single runway as a *shared resource* with queues for it (approach and
  hold strips of plane glyphs), the four stands above the gate bays, a taxilane, two connectors
  and every aircraft reported. The arrivals view mirrors the departure grammar (flow is down,
  away from the aircraft): door strip, six passport lanes on the passport grid, curb. The map gets an arrivals strip (right to left, along rows 17..18) and an
  airfield summary (`RWY BUSY`, `APP2 HLD1`). The sidebar swaps to arrival cards while views 6
  and 7 are open, so it does not grow.
- **Honesty:** nothing is drawn that the back end cannot report. A capability bit mask
  (`AIRCRAFT`, `AIRCRAFT_TIMING`, `ARRIVALS`, proposed) turns each feature on; without a bit the
  tab is disabled, the strip hidden and the stands show scenery planes. A new honesty class,
  *interpolated state*, covers aircraft motion: position is a pure function of the reported
  phase, its start tick and planned duration, clamped at the end of the phase. Without a
  duration the aircraft hop between fixed positions (stepped mode). A scripted synthetic feed
  lets the views be built before the model exists, and the top bar shows `SIM FEED` while it
  is connected.
- **Flight identity:** reusing the four tag patterns for arriving flights made `FL104` and
  `AR501` look identical on the airfield. There are now eight patterns (four new: left bar,
  cross, diagonals, X), minimum Hamming distance 4, asserted. Departing flights use slots 0..3,
  arriving 4..7, colour is `slot mod 4`. Arriving tags also carry a point under the tag in UI,
  and arriving passengers wear the tag on the left shoulder.
- **Found by rendering:** the stand label collided with the pushback aircraft (labels moved to
  row 1 and a short state word beside the aircraft), the `<` chevron glyph was missing from the
  font, and sidebar sample numbers did not add up (D + I + B + OUT must equal deplaned).
- **Numbers (asserted in `gui_checks.py`):** at 80x the illustrative phases last 0.75 s
  (landing roll), 3.75 s (taxi), 2.25 s (pushback), 0.56 s (take-off roll) and 7.5 s
  (approach), all at least 20 frames; a passport lane shows 11 queued plus 1 in service.
- **Follow-up, same day (user: ground under aircraft should not be floor tiles):** the airfield
  had reused the indoor tile floor with grout lines. It now has continuous airside surfaces (grass
  infield, concrete apron with slab joints and oil stains, asphalt taxilane and connectors with
  patches, runway with rubber streaks) with per-pixel grain and no grid. `gui_checks.py` asserts
  the aircraft body contrasts at 3:1 or more with every surface, and that the grain stays quiet.
- **Follow-up, 2026-12-05 (user: baggage claim is unneeded):** departing passengers carry no
  baggage, so arriving ones do not claim any; baggage claim and the carousels are removed.
  Arrivals are deplane, passport control, curb. The lanes grew to 15 queued plus 1 in service
  (queue rows 3..13), the `BAG` pill and the `B:` card figure are gone (cards show `D` and `P`),
  and the capability list no longer mentions baggage. "Immigration" is renamed "passport"
  everywhere, to match the departure side.
- **Open, for the back end:** shared or separate passport booths, airframe rotation, runway policy (one runway assumed) and the number of active arriving
  flights (4 assumed). The front end works with either answer (data-driven lanes).
- **Accepted limitation:** in a compressed downward lane a walking passenger shows front frames,
  so the gait is the only cue and it is covered at the 11 px pitch; a lean frame is the fallback.

---

## 2026-12-03 — Frontend plan review: defects fixed, wireframes, richer passengers

Critical review of `docs/gui/frontend-plan.md`, then a revision. Added two checking
tools under `.agents/tools/` and wireframes under `docs/gui/mockups/`. No GUI code yet.

Tools (need Pillow and numpy; run with `python3 -I`):

- `gui_mockup.py OUT_DIR` renders the five views and a passenger sheet at 640 x 360
  (saved at 2x). It asserts that regions do not overlap, that queues fit their slot
  areas, and that at least 200 of the 240 passengers look different in their top 11 rows.
- `gui_checks.py` asserts the colour, capacity and timing claims of the plan.

Defects found and how they were resolved:

- **Arithmetic:** the sidebar summed to 305 px in a 304 px viewport (cards are now 72 px
  with a 4 px gap). The banner reached 10 px into row 1 and hid the bay headers (now one
  tile-aligned row, `(64, 32, 368, 16)`). Visible queue capacities were wrong for check-in
  (18, not 19) and security (15, not 16). The gate lounge claimed 32 seats from 4 banks of
  4, which is 16.
- **Gate capacity:** with the generation profile up to 40 passengers queue before the gate
  opens and up to 60 wait. The bay is now 7 tiles (3 queue columns as a serpentine, 4
  lounge columns), giving 51 and 68 slots at the 11 px pitch. Check-in and security use
  the same 8-tile bay grid, so flight slot k is at the same x in all three views.
- **Overlaps found by looking at the wireframes:** the service bar sat on the first queue
  slot, the two-line header did not fit 16 px, the podium was over the wrong columns, the
  alert badge hid the label `3 SECURITY`, and the 8th gate bar left its building.
- **Colour:** text contrast was below 4.5:1 for several pairs (red text 1.7:1 on slate),
  so text now sits only on Ink or Slate Dark and red is a fill. The livery set had pairs
  at CIEDE2000 4 to 9 under colour blindness; it is replaced (blue, wine, ivory, lilac)
  and every flight also has a pattern. Amber was used for two non-deadline meanings and
  is now reserved for time pressure.
- **Honesty:** the plan now classes everything drawn as state, derived transient or
  scenery. Per-passenger courier dots implied a transit the back end does not model and
  are replaced by flow chevrons driven by measured throughput. Aircraft are scenery until
  an aircraft model exists. A service progress bar is only shown when the back end reports
  the drawn duration. Missed passengers keep a persistent grey tag and red mark, which
  also stops them being mistaken for the next flight that reuses the slot.
- **Clock:** at 80x a seconds field flickers (1.33 simulated seconds per frame), so the
  clock shows HH:MM and seconds only at 4x or below.

Verified externally on 2026-12-03: Raylib tag `6.2` points at the commit the plan pins.
The Kenney packs exist and are CC0 (`Tiny City`, `Tiny Factory`, `Tiny Town`, `Tiny Ski`,
`Cursor Pixel Pack`, `Kenney Fonts`, and `UI Pack - Pixel Adventure`). Not verifiable
from the pack pages: whether `Tiny City` has characters, doors or vehicles, the outline
colour, and the pixel size of the fonts. The plan now makes a download-and-audit step a
gate before the vertical slice.

Passengers (on user feedback, "more detailed, more discernable"): rebuilt from parts
(4 skin tones, 4 hair styles in 5 colours, glasses, backpack, scarf, 3 top styles in 6
colours, trousers, suitcase) chosen from the passenger ID. Two palette collisions found
by looking at the sheet were fixed: light skin matched a tan top, and auburn hair matched
the alert red.

Follow-up, same day: one standard skin colour (`#eaa56c`), on user request. The variety
now comes from hair style and colour, a beard, glasses, backpack, scarf, and the top. Ginger
hair was replaced by chestnut because it matched the skin, and a beard option brought the
distinct looks back to 218 of 240 (it had dropped to 208). `gui_checks.py` now also asserts
that hair, tops and scarf stay clearly different from the skin colour.

Walking legs, on user request: a legs-only gait (together, left out and lifted, right out and
lifted) at 70 ms per frame, and a back-facing frame, so a passenger in motion shows their
back and a standing one faces the viewer. Rendering it showed that a 2 px leg change is
invisible, so the stride is a silhouette change (legs spread, lifted leg shorter, lighter
shoes). It also showed a limit: at the 11 px queue pitch the passenger behind covers the
legs, so the gait is only visible at a pitch of 14 px or more (lanes of up to 14, 13 and 12
passengers, the queue tail, and entry and exit walks); denser queues rely on the back-facing
frame. The slot easing grew from 100 to 140 ms to fit two gait frames.

Ground shadows were tried and dropped, on user feedback: the goal was more contrast between
passengers, and a 15 % darkening under the feet was not noticeable (25 % was visible but not
subtle). The code and plan text for them are removed. Instead the floors got detail
("Floors" in section 3.2 of the frontend plan): two close tones in a checker, grout lines and
deterministic flecks, in mid-dark low-saturation tones. This also fixed a real contrast
problem: the old flat tan floor matched brown trousers and tops, and the light-slate floor
matched light-slate tops. `gui_checks.py` asserts that detail stays within 1.35:1 of the base
and that skin and the outline stand out from every floor.

Open: the font acceptance test, the asset audit, the back-end additions listed in
section 6.2 of the frontend plan (run-unique IDs, shared maxima, service duration, speed),
and the transit and send-back visuals, which wait on the back end.

---

## 2026-12-02 — Detailed frontend plan: Raylib, Kenney Tiny style, `640 x 360` layout

Added `docs/gui/frontend-plan.md` and updated `docs/gui/plan.md` to reference it for the
"game"-like front-end subsystem only (excluding the telemetry thread, listening thread,
and wire protocol).

Decisions taken, with the reasoning:

- **Graphics library — Raylib (`6.2`) in C11**: chosen over bare SDL2 (host has `sdl2`
  only, without `SDL2_image`/`SDL2_ttf`) and raw OpenGL/Cairo because Raylib provides
  `RenderTexture2D` + `TEXTURE_FILTER_POINT` integer scaling, PNG loading, 9-slice
  panels (`DrawTextureNPatch`), and its own built-in `rtext` font renderer (`stb_truetype`
  with `FONT_BITMAP`, BMFont `.fnt`, and `LoadFontFromImage`) with no extra font
  dependency. All external dependencies are version-locked via CMake `FetchContent`
  (Raylib pinned to tag `6.2` / commit `02566453880e06bec97f5b8160fa6fe1e98397ca`).
  Isolated behind `gfx_backend.h` / `gfx_raylib.c` so `-Waggregate-return` suppression stays
  confined to the platform file while pure layout/anim/HUD logic stays under full
  `sim_warnings` and headless Unity/CMock unit tests.
- **Sprite sourcing & missing-asset contract**: verified Kenney's CC0 1.0 `Tiny` series
  (`Tiny City`, `Tiny Factory`, `Tiny Town`, `Tiny Ski`) plus `UI Pack - Pixel Adventure`,
  `Cursor Pixel Pack`, and `Kenney Fonts` directly against their previews. Both `Tiny City`
  and `Tiny Factory` share a `16 x 16` top-down 3/4 oblique grid, a `#3f2631` `1 px`
  warm plum-brown outline, and a common slate/amber/cream palette. Missing airport items
  (top-down aircraft, jetway, passport booth, metal detector arch, gate benches, and
  walk/back/variant passenger frames with flight-coloured luggage tags) follow the locked
  master palette, `#3f2631` outline, and 3/4 oblique perspective.
- **Exact UI layout — `640 x 360` virtual canvas**: scales cleanly by exact integers
  (`2x` 720p, `3x` 1080p, `4x` 1440p, `6x` 4K). Partitioned into Top Bar (`32 px`),
  Main Viewport (`496 x 304`, exact `31 x 19` tiles of `16 x 16`), Right Sidebar
  (`144 x 304` holding 4 fixed `140 x 73` flight cards), and Bottom Inspector Strip
  (`24 px`). Four flight livery colours (Sky Blue, Violet, Teal, Rose) stay separate from
  semantic green/amber/red status colours. Queues up to `240` passengers stay legible via
  painter's-order adaptive stride (`16 px` -> `11 px`) plus exact `+N` overflow pills.
- **Honest `80x` animation**: logical counts stay authoritative every frame; `100 ms`
  queue-slot easing, `180 ms` non-blocking exit/boarding ghost pops, `300 ms` Global Map
  transit dots, and `600 ms` missed `!` pops make `0.125 s`–`0.25 s` stage turnovers
  legible without delaying or falsifying state.

Verification: documentation only; tile/pixel geometry verified with a temporary `640 x 360`
wireframe script and visual inspection of Kenney pack previews and colour distributions.

---

## 2026-12-02 — GUI plan: first version, protocol decisions

Added `docs/gui/plan.md`, the first commits on the `gui` branch. Nothing but
documentation changed; there is no GUI code yet. The branch starts from `master` and
only picks up changes by merging `master` in, so unreviewed work on `iteration-1` is
not inherited. Anything the GUI needs from the back end (the observation interface)
lands on `master` first.

Scope: the plan covers two components joined by a UNIX domain socket: the front end
and the **telemetry thread**, the back-end thread that observes the simulation and
talks to the front end. The name is provisional.

Decisions taken, with the reasoning:

- **Strictly binary protocol**: fixed header (magic, type, payload length), fixed-width
  little-endian integers, explicit layouts, one shared header included by both sides so
  a mismatch fails at compile time.
- **Push, no subscriptions**: stages last a fraction of a second of real time at 80x
  (security 0.25 s, boarding 0.125 s), so polling can miss moves. The front end models
  the whole airport and every view is a projection of that model; the state is small
  enough (at most 240 passengers) that filtering would buy nothing.
- **Overwriting ring buffer** between the simulation threads and the telemetry thread,
  so the simulation never blocks on the GUI and the GUI never shows stale state after a
  stall. The consumer detects overwrites from sequence numbers.
- **One full-state message** serves as connect snapshot, resync after overflow and
  periodic drift correction. The heartbeat comes from the telemetry thread's own timer
  and carries the tick, so a hung back end (no heartbeat) can be told from a stalled
  clock (frozen tick).
- **Views**: a global map plus one interior view per stage, with a persistent HUD, using
  a building-based multi-location management game (Game Dev Tycoon) as a structural
  reference. The global view carries status indicators so that nothing important is
  hidden while another view is open.

Deliberately left open: the delay or animation for inter-stage transitions, how
passengers cross between views, the message and event list, the ring and period
values, the screen layout and the graphics library. Raylib is only the leading
candidate; the plan is written so that it does not depend on it.

Verification: documentation only. The plan was checked against the iteration 1 plan
for the numbers it quotes (4 flights, N up to 60, stage lane counts and service times,
80x speed).
