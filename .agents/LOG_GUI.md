# GUI work log

One entry per session, newest first, for the GUI subsystem (the front end and the
back end's telemetry thread). It is separate from `LOG.md` so that the `gui` branch and
the iteration branches do not conflict on the same file. Each entry records what
changed and the reasoning behind decisions that are not obvious from the files.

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
