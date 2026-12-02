# AI Smart Airport: Detailed Frontend Plan

Status: detailed design for the front-end ("game"-like) executable, building upon [the broad GUI plan](plan.md). The front end is a **separate executable with its own CMake target, running as a separate process from the back end**; it shares only the socket and the protocol header with it.

**Scope.** This document covers **only the front-end UI, rendering, art, UX, and client-side C architecture**. The back-end telemetry thread, front-end listening thread, socket transport, and binary wire protocol are **excluded**; the front end treats the local mutex-protected airport model populated by the communication layer as an external read-only input.

---

## 1. Design Goals

Following the pillars of [the broad GUI plan](plan.md#L27-L37), the front end must satisfy four engineering and visual criteria:

1. **Readable at a glance:** queue lengths, server activity, approaching flight deadlines, and missed passengers are legible immediately in every view, even at the default `80x` simulation speed where security (`0.25 s` real time) and boarding (`0.125 s` real time) turn over multiple times per second.
2. **Cohesive 8-bit charm:** all world tiles, characters, UI panels, cursors, and custom-drawn airport sprites share one locked palette, one `16 x 16` base grid, one outline weight (`1 px`), and one perspective.
3. **Honest:** rendered counts, queue positions, and flight states always reflect the latest snapshot from the airport model. Transient animations add visual continuity without delaying state updates or inventing fake transit stages.
4. **Intuitive UX & acceptable visual polish:** clear left-to-right pipeline on the airport map, uniform bottom-to-top flow inside every stage hall, persistent flight cards, contextual hover inspection, and zero overlapping text or clipped queues.

---

## 2. Graphics Library Decision

### Decision: Raylib (`v6.2`) in C11 — Zero Extra Font/Image Dependencies

The front end will use **Raylib**, version-locked via CMake `FetchContent` (`GIT_REPOSITORY https://github.com/raysan5/raylib.git`, pinned to release tag `6.2` / commit `02566453880e06bec97f5b8160fa6fe1e98397ca`, with `BUILD_EXAMPLES=OFF` and `PLATFORM=Desktop`).

**Built-in font renderer.** Raylib includes its own `rtext` font-rendering module (`SUPPORT_MODULE_RTEXT 1`), which bundles `stb_truetype` for `.ttf`/`.otf` rasterisation (`LoadFontEx`, or `LoadFontData` with `FONT_BITMAP` + `GenImageFontAtlas` for non-anti-aliased pixel glyphs), BMFont `.fnt` loading (`LoadFont`), PNG sprite-font loading (`LoadFontFromImage`), text measurement (`MeasureTextEx`), and rendering (`DrawTextEx`). **No separate font-rendering dependency (such as FreeType or `SDL2_ttf`) is required.**

**Dependency version-locking policy.** All external dependencies—both Raylib for the front end and any future third-party library—**must be declared and version-locked through CMake `FetchContent`** using an immutable release tag or exact commit SHA (matching `cmock` `v2.7.0` in [tests/CMakeLists.txt](../../tests/CMakeLists.txt)), never tracking `HEAD`, `main`, or unpinned system packages.

### Why Raylib over Alternatives

| Criterion | Raylib `6.2` (Chosen) | SDL2 (+ `SDL2_image` / `SDL2_ttf`) | GLFW + OpenGL / Cairo |
| --- | --- | --- | --- |
| **Pixel-art integer scaling** | Built-in `RenderTexture2D` + `TEXTURE_FILTER_POINT` | Requires `SDL_RenderSetLogicalSize` + `SDL_RenderSetIntegerScale` | Manual FBO + quad shader (OpenGL) or CPU blitting (Cairo) |
| **Font & UI primitives** | Built-in `rtext` font renderer (`stb_truetype` `FONT_BITMAP`, `.fnt`, `LoadFontFromImage`, `DrawTextEx`, `MeasureTextEx`), PNG loading (`LoadTexture`), 9-slice (`DrawTextureNPatch`), atlas rects (`DrawTexturePro`) | Host provides bare `sdl2` only; `SDL2_image` and `SDL2_ttf` (plus FreeType) would all need separate `FetchContent` setup | Must write image loading, atlas blitting, 9-slice, and font rendering from scratch |
| **C11 & CMake fit** | Native C API, single header `raylib.h`, self-contained CMake `FetchContent` | C API, multiple chained external dependencies | High boilerplate |
| **Threading model** | OpenGL/window calls restricted to main thread — matches [broad GUI plan §5](plan.md#L64) | Render calls on main thread | Render calls on main thread |

### Compiler Warnings, `STYLES.md`, and Testability Boundary

`CMakeLists.txt` enables strict warnings on `sim_warnings` (including `-Waggregate-return`, `-Wdouble-promotion`, and `-Wfloat-equal`), while Raylib's public C API passes and returns small structs by value (`Vector2`, `Rectangle`, `Color`, `Texture2D`). To preserve strict checking across our own code:

- **Thin platform boundary (`src/gui/gfx_backend.h` + `src/gui/gfx_raylib.c`):** only `gfx_raylib.c` includes `<raylib.h>` and compiles with `-Wno-aggregate-return` (plus `-Wno-float-equal` / `-Wno-double-promotion` if needed for Raylib helpers). All other `src/gui/*.c` files use pointer-based `gfx_*` wrappers and compile cleanly against the full `sim_warnings` target.
- **Headless unit testability:** layout calculations, queue-slot positioning, hit-testing, banner queuing, and animation state machines live in pure C11 modules (`gui_layout`, `gui_anim`, `gui_hud`) with zero Raylib dependency. They run under `asan`, `tsan`, `valgrind`, and `helgrind` via Unity/CMock without opening a window or touching OpenGL drivers.
- **Static allocation rule (SDD-15):** textures and fonts are loaded once in `gui_init()` and unloaded in `gui_deinit()`. No `malloc`/`free` calls occur in the per-frame update or render loop.

---

## 3. Visual Style, Sprite Sourcing, and Missing-Asset Rules

### 3.1 Selected Public Asset Family

Rather than mixing disparate pixel styles (e.g. isometric black-outlined packs or soft-shaded fantasy RPG tiles), all base art is drawn from a **single cohesive family — Kenney's "Tiny" 16x16 series plus matching Kenney pixel UI packs**, all under **CC0 1.0 Public Domain**:

| Pack | Source & Licence | Native Grid | What We Reuse Directly |
| --- | --- | --- | --- |
| **Tiny City** | `kenney.nl/assets/tiny-city` (CC0 1.0, 130 assets) | `16 x 16` | Terminal exterior buildings, sliding glass doors, windows, roof tiles, roads, crosswalks, shuttle vehicles, trees/planters, 3 base `16 x 16` character templates (civilian & uniformed cap) |
| **Tiny Factory** | `kenney.nl/assets/tiny-factory` (CC0 1.0, 130 assets) | `16 x 16` | Horizontal & vertical animated conveyor belts (baggage & X-ray), 4-colour scanner/kiosk machines, steel walls with yellow safety stripes, checkered/diagonal terminal floor tiles, hazard barriers, crate/baggage props, red warning beacons |
| **Tiny Town** | `kenney.nl/assets/tiny-town` (CC0 1.0, 130 assets) | `16 x 16` | Supplementary indoor floor/courtyard transitions, signs, doors |
| **Tiny Ski** | `kenney.nl/assets/tiny-ski` (CC0 1.0) | `16 x 16` | Directional chevron gates (`>>>` / `<<<`) for concourse flow markers; `16 x 16` outlined pixel numerals (`0-9`) & uppercase letters (`A-Z`) for building/gate signage |
| **UI Pack - Pixel Adventure** | `kenney.nl/assets/ui-pack-pixel-adventure` (CC0 1.0, 500 assets) | 9-slice / `16 x 16` | Steel & hazard-stripe HUD panels, buttons, progress bar frames, red ribbon event banners, `!` alert badges, map pins |
| **Cursor Pixel Pack** | `kenney.nl/assets/cursor-pixel-pack` (CC0 1.0, 180 assets) | `16 x 16` | Pixel pointer, hand hover cursor, `!` / `?` status icons, clock dial icons |
| **Kenney Fonts** | `kenney.nl/assets/kenney-fonts` (CC0 1.0, 11 assets) | Pixel bitmap | Clean non-anti-aliased pixel body font (rasterised at native `1x` into a fixed-width glyph atlas) |

All downloaded packs and any derived/custom sheets must be logged in `assets/ASSETS.md` (source URL, author, licence, SHA/version, modified status) before being referenced in code.

### 3.2 Master Palette & Semantic Colour Coding

`Tiny City` and `Tiny Factory` share an identical dark plum-brown outline (`#3f2631`) and clean 2–3 step colour ramps. The front end locks a **master palette** derived directly from those sheets so every custom sprite matches seamlessly:

| Role | Hex | Usage |
| --- | --- | --- |
| **Universal Outline** | `#3f2631` | `1 px` exterior outline on all world sprites, characters, furniture, and UI frames (never `#000000`) |
| **Viewport Backdrop / Tarmac** | `#2a3040` / `#373e4c` | Letterbox background and outdoor aircraft apron |
| **Slate Dark / Mid / Light** | `#3e4e6e` / `#5a6988` / `#8b9bb4` | HUD panels, terminal walls, steel frames, passport/security equipment |
| **Concrete & Highlight** | `#c0cbdc` / `#e9d4d0` | Terminal roofs, walkways, glass highlights, primary HUD text |
| **Warm Floor & Tan** | `#97695a` / `#bd6c4a` / `#eaa56c` | Check-in hall floor tiles, desks, luggage accents |
| **Status: OK / Boarded** | `#84c669` | Active server LED, `BOARDING` pill, boarded bar fill, `LIVE` connection |
| **Status: Warning / Busy** | `#fdbe53` | Approaching deadline countdown (`< 10 min`), selected ring, `CHK-IN` pill, hazard trim |
| **Status: Alert / Missed** | `#c34b35` | **Exclusively reserved** for missed passengers, closed deadlines, overloaded queues, and `!` alerts |

**Flight Livery Colours (4 Active Flight Slots).** To prevent flight colours from colliding with semantic green/amber/red status indicators, the 4 active flight slots use four distinct hues:

| Flight Slot | Colour Name | Hex | Applied To |
| --- | --- | --- | --- |
| Slot `0` | Sky Blue | `#3399da` | Flight card swatch, aircraft tailfin, bay header, passenger luggage/badge |
| Slot `1` | Violet | `#a36bc4` | Flight card swatch, aircraft tailfin, bay header, passenger luggage/badge |
| Slot `2` | Teal | `#38b7b0` | Flight card swatch, aircraft tailfin, bay header, passenger luggage/badge |
| Slot `3` | Rose | `#d96b98` | Flight card swatch, aircraft tailfin, bay header, passenger luggage/badge |

### 3.3 Missing Sprites & Style-Matching Design Rules

The Kenney Tiny packs cover buildings, conveyors, scanners, floors, UI panels, and base character silhouettes, leaving **six airport-specific sprite groups** to draw manually:

1. **Top-down parked aircraft (`64 x 48 px`, 4 x 3 tiles):** white-slate fuselage (`#e9d4d0` / `#c0cbdc`), swept wings (`#8b9bb4`), cockpit visor (`#3e4e6e`), and a dedicated **recolourable tailfin + wingtip livery mask** tinted at draw time (or pre-baked in 4 variants) to match the active flight slot colour.
2. **Jetway boarding bridge (`32 x 16 px` extendable corridor):** steel corrugated tube derived from `Tiny Factory` pipes + glass end-collar matching `Tiny City` sliding doors.
3. **Passport control booth (`32 x 32 px`, 2 x 2 tiles):** wood/slate counter base (`#97695a` / `#5a6988`), glass partition (`#c0cbdc` with diagonal 1 px specular stripe), seated/standing officer (recoloured from `Tiny City`'s blue-capped figure), and a `5 x 5 px` passport stamp icon on the desk.
4. **Walk-through metal detector arch (`16 x 32 px`, 1 x 2 tiles):** grey steel arch (`#5a6988` / `#8b9bb4`) with a `3 x 2 px` status lamp on the lintel (`#84c669` ready, `#fdbe53` scanning, `#c34b35` alert).
5. **Gate waiting benches (`32 x 16 px`, 2-seat bank; `16 x 16 px`, single seat):** slate-blue padded seats (`#5a6988` / `#8b9bb4`) with `#3f2631` armrests, sized so a `16 x 16` seated passenger aligns cleanly onto each seat cushion.
6. **Passenger variations, animation frames, and props (`16 x 16 px`):**
   - **6–8 passenger appearance variants** (recolouring hair/jacket/shirt on the `Tiny City` chibi template, deterministically indexed by `passenger_id % variant_count` so a passenger never changes clothes mid-run).
   - **2-frame walk bob** (`1 px` vertical leg alternation) + **back-facing frame** (used when facing upward toward counters in interior views, keeping hair/backpack/suitcase readable!).
   - **Flight-tinted carry-on / badge (`4 x 5 px` suitcase or shoulder tag)** drawn with the passenger's flight slot colour so mixed queues in Passport Control and Security clearly show which flight each traveller belongs to.
   - **Missed / panic overlay (`8 x 8 px`):** red `!` badge above head (`#c34b35` with `#3f2631` outline).

#### Strict Custom-Authoring Checklist

Every custom sprite **must** obey all five rules derived from inspecting `Tiny City` and `Tiny Factory`:

1. **Grid & resolution:** authored at `1x` native (`16 x 16` or exact multiples like `32 x 32`, `64 x 48`). Zero half-pixels or rotated blurs.
2. **Outline:** `1 px` closed exterior contour in `#3f2631` (never `#000000`); internal creases use a darker shade of the surface ramp rather than `#3f2631`.
3. **Perspective:** 3/4 oblique top-down — top surfaces occupy roughly the upper `6 px` of a `16 px` object, front vertical faces occupy the lower `10 px`.
4. **Lighting & shading:** top-left light source, 2–3 flat cel-shaded tones per material from the master palette (no gradients, no dithering, no anti-aliasing).
5. **Atlas packing:** sprites are packed on a `16 x 16` cell grid (zero-bleed padding or exact `1 px` transparent border sampled with `TEXTURE_FILTER_POINT`) into deterministic sheets under `assets/sprites/`.

---

## 4. Virtual Resolution, Scaling, and Exact UI Layout

### 4.1 Virtual Resolution & Integer Scaling

- **Virtual canvas:** **`640 x 360`** (`16:9`).
- **Exact integer multiples on standard displays:**
  - `1280 x 720` (720p): **`2x`** (zero borders, `16 x 16` tile = `32 x 32` screen px)
  - `1920 x 1080` (1080p): **`3x`** (zero borders, `16 x 16` tile = `48 x 48` screen px)
  - `2560 x 1440` (1440p): **`4x`** (zero borders, `16 x 16` tile = `64 x 64` screen px)
  - `3840 x 2160` (4K): **`6x`** (zero borders, `16 x 16` tile = `96 x 96` screen px)
- **Window resizing & non-16:9 fallback:** initial window opens at `1280 x 720` (`2x`), resizable or fullscreen (`F11`). On arbitrary window dimensions `(win_w, win_h)`, scale factor is `scale = max(1, min(win_w / 640, win_h / 360))` (integer division), centred with `#1e222e` letterboxing. Mouse coordinates are mapped back to `[0..639, 0..359]` before hit-testing.

### 4.2 Top-Level Screen Partition (`640 x 360`)

```text
  x=0                                                 x=496           x=640
y=0 +---------------------------------------------------+---------------+
    | TOP BAR: Clock | Conn | [1:MAP][2:CHK]...[5:GATE] | PAX/BRD/MIS   | 32 px
y=32+---------------------------------------------------+---------------+
    |                                                   | FLIGHT SLOT 0 |
    |                                                   | (140 x 73 px) |
    |                                                   +---------------+
    |              MAIN VIEWPORT (496 x 304)            | FLIGHT SLOT 1 |
    |            Exact 31 x 19 grid of 16x16 tiles      | (140 x 73 px) |
    |                                                   +---------------+
    |    [ Banner Overlay: x=68..428, y=36..58 ]        | FLIGHT SLOT 2 |
    |                                                   | (140 x 73 px) |
    |                                                   +---------------+
    |                                                   | FLIGHT SLOT 3 |
    |                                                   | (140 x 73 px) |
y=336+---------------------------------------------------+---------------+
    | BOTTOM STRIP: Hover/Selection Inspector  | Flight Colour Legend   | 24 px
y=360+---------------------------------------------------+---------------+
```

| Region | Bounds `(x, y, w, h)` | Purpose |
| --- | --- | --- |
| **Top Bar** | `(0, 0, 640, 32)` | Simulation clock (`SIM HH:MM:SS`), speed tag (`80x`), connection health pill (`LIVE` / `STALLED` / `LOST`), 5 view tabs (`1:MAP`..`5:GATE`), global counters (`PAX`, `BRD`, `MIS`) |
| **Main Viewport** | `(0, 32, 496, 304)` | **Exact `31 x 19` tiles** (`16 x 16 px` each) showing either the Global Map or one of the 4 Interior Views |
| **Banner Overlay** | `(68, 36, 360, 22)` | Transient milestone notifications (`CHECK-IN OPEN/CLOSED`, `BOARDING OPEN`, `GATE CLOSED`), sitting inside the `row 0` wall/margin so it never covers desks or passengers |
| **Right Sidebar** | `(496, 32, 144, 304)` | 4 fixed Flight Cards (`140 x 73 px` each, `2 px` padding, `3 px` vertical gap) |
| **Bottom Strip** | `(0, 336, 640, 24)` | Left (`x=6..460`): live hover/selection inspector or latest event; Right (`x=464..636`): `F1`–`F4` colour key + `!` missed legend |

### 4.3 View 1: Global Airport Map (`31 x 19` tiles inside `496 x 304 px`)

The Global Map reads **left-to-right**, matching the passenger pipeline:

| Tile Columns | Tile Rows | Element | Visual & Status Indicators |
| --- | --- | --- | --- |
| `0..1` (`32 px`) | `0..18` | **Curbside Road** | Asphalt, crosswalks, shuttle drop-off (`Tiny City`), glass sliding doors entering Check-in |
| `2..7` (`96 px`) | `2..16` | **Building 1: Check-in** | Header `1:CHK` + `!` alert; queue badge `Q:NN`; 12 mini server LEDs (`4 x 3` grid matching the 4 flights) |
| `8` (`16 px`) | `8..10` | **Concourse A** | Paved hallway + `>>>` animated transit corridor to Passport |
| `9..13` (`80 px`) | `2..16` | **Building 2: Passport** | Header `2:PAS` + `!` alert; queue badge `Q:NN`; 6 mini booth LEDs + load bar |
| `14` (`16 px`) | `8..10` | **Concourse B** | Paved hallway + `>>>` animated transit corridor to Security |
| `15..19` (`80 px`) | `2..16` | **Building 3: Security** | Header `3:SEC` + `!` alert; queue badge `Q:NN`; 4 mini lane LEDs + load bar |
| `20` (`16 px`) | `8..10` | **Concourse C** | Paved hallway + `>>>` animated transit corridor to Gate Lounge |
| `21..26` (`96 px`) | `2..16` | **Building 4: Gates** | Header `4:GATE` + `!` alert; lounge count `L:NN` + boarding queue `B:NN`; 4 gate bay LEDs |
| `27..30` (`64 px`) | `0..18` | **Apron & 4 Stands** | 4 horizontal aircraft stands (`rows 2..5`, `6..9`, `10..13`, `14..17`), jetway bridge + parked plane tinted by flight livery when active |

Each building pavilion renders **live miniature crowd density** inside its glass lobby window proportional to occupancy, **coloured utilization bars** (green `< 50%`, amber `50–85%`, red `> 85%`), and a **flashing `!` badge** whenever any active flight is within `15 sim min` of check-in close with passengers still in Check-in or within `10 sim min` of gate close with passengers not yet at the gate. Clicking any building opens its interior view.

### 4.4 Interior Views (`31 x 19` tiles, Uniform Bottom-to-Top Flow)

Every interior view shares the same spatial grammar: passengers **enter from the bottom concourse**, **queue upward** toward the **service counters at the top (`rows 1..5`)**, and **exit northward** through marked doors or jetways.

#### View 2: Check-in Hall (`12` counters = `4` flight bays x `3` lanes)
- **Horizontal layout (`31` tiles):** `2` tiles left wall + **`4` flight bays x `6` tiles** (`96 px` each) separated by **`3 x 1` tile** hazard-striped floor dividers + `2` tiles right wall = `31` tiles.
- **Per-lane geometry (`2` tiles = `32 px` wide per counter):**
  - `row 0`: Top wall (`16 px` — banner-safe).
  - `row 1`: **Flight Bay Header** (`6` tiles = `96 px` wide): flight livery bar, flight ID (`AF104`), status (`OPEN` / `CLOSING` / `CLOSED` / `IDLE`), and check-in countdown.
  - `row 2`: Left `16 x 16` = **Check-in Desk + Agent**; Right `16 x 16` = **Baggage Conveyor Belt** (`Tiny Factory`).
  - `row 3`: **In-Service Passenger** (`16 x 16` sprite facing up + `14 x 2 px` service bar underneath).
  - `rows 4..16` (`208 px` tall): **FIFO Queue Line** (see §4.5 for adaptive spacing up to 19 visible sprites + `+N` badge).
  - `rows 17..18`: **Arrival Concourse** with sliding entrance doors (`row 18`).

#### View 3: Passport Control (`6` shared booths)
- **Horizontal layout (`31` tiles):** `1` tile left wall + **`6` booth lanes x `4` tiles** (`64 px` each) separated by **`5 x 1` tile** stanchion dividers + `1` tile right wall = `31` tiles.
- **Per-booth geometry (`4` tiles = `64 px` wide):**
  - `row 0`: Top wall.
  - `row 1`: Booth Sign (`P1`..`P6`) + status LED (`#84c669` busy, `#5a6988` idle).
  - `rows 2..3`: **Glass Passport Booth (`32 x 32 px`)** centred in the `64 px` lane, flanked by velvet barriers.
  - `row 4`: **In-Service Passenger** + service bar.
  - `rows 5..16` (`192 px` tall): **FIFO Queue Line** (up to 17 visible sprites + `+N` badge; each passenger's flight-tinted suitcase/badge makes mixed-flight bottlenecks obvious).
  - `rows 17..18`: Arrival concourse from Check-in.

#### View 4: Security Checkpoint (`4` shared lanes)
- **Horizontal layout (`31` tiles):** `2` tiles left wall + **`4` security lanes x `6` tiles** (`96 px` each) separated by **`3 x 1` tile** dividers + `2` tiles right wall = `31` tiles.
- **Per-lane geometry (`6` tiles = `96 px` wide):**
  - `row 0`: Top wall.
  - `row 1`: Lane Header (`SEC 1`..`SEC 4`) + status LED.
  - `rows 2..4`: Left `2` tiles = **X-Ray Conveyor & Scanner Tunnel** (`Tiny Factory` belts + scanner); Centre `2` tiles = **Walk-through Metal Detector Arch** (`16 x 32`) + Security Officer; Right `2` tiles = **Tray Table & Barrier**.
  - `row 5`: **In-Service Passenger** passing through the arch + fast scan pulse.
  - `rows 6..16` (`176 px` tall): **FIFO Queue Line** (up to 16 visible sprites + `+N` badge).
  - `rows 17..18`: Arrival concourse from Passport Control.

#### View 5: Gate Lounge & Boarding (`4` gate bays)
- **Horizontal layout (`31` tiles):** `2` tiles left wall + **`4` gate bays x `6` tiles** (`96 px` each) separated by **`3 x 1` tile** glass/pillar partitions + `2` tiles right wall = `31` tiles.
- **Per-bay geometry (`6` tiles = `96 px` wide):**
  - `rows 0..2`: **Apron Window** showing parked aircraft nose & jetway bridge for that flight slot (or empty tarmac if slot idle).
  - `row 3`: **Gate Header** (`G1 AF104`) + state pill (`WAIT` / `BOARD` / `CLOSED`) + gate countdown.
  - `rows 4..5`: Left `2` tiles = **Jetway Door + Boarding Podium & Agent**; Right `4` tiles = **Active Boarding Passenger** + fast scan bar.
  - `rows 6..17` (`192 px` tall), split vertically:
    - Left `2` tiles (`32 px`): **Boarding FIFO Queue** (up to 17 visible sprites + `+N` badge).
    - Right `4` tiles (`64 px`): **Gate Waiting Area** — `4` banks of `4`-seat airport benches (`32` seated slots) + `18` standing waiting spots along the aisle/front (`50` simultaneous visible sprites + `+N` corner pill if `51..60` wait simultaneously).
  - `row 18`: Entrance corridor from Security.

### 4.5 Rendering Up to 240 Queued Passengers Legibly

Because `Tiny City` character heads sit in the upper `8 px` of a `16 x 16` sprite and feet occupy the lower `8 px`, queues stay crisp even under heavy rushes using **adaptive vertical stride + painter's-algorithm draw order** (top-most/front passenger drawn first, rear passenger drawn after so heads are never covered):

- **Uncompressed (`queue_len <= 11`):** `16 px` vertical pitch — zero sprite overlap, full-body visibility.
- **Compressed (`queue_len > 11`):** smoothly tightens vertical pitch down to `11 px`, fitting **16 to 19 distinct sprites** per lane with every head, hair, face, and flight tag unobstructed.
- **Overflow badge (`queue_len > visible_cap`):** the last slot displays a crisp `#3e4e6e` / `#fdbe53` pill badge (`+12`) showing the **exact remaining count** in that lane, preserving Pillar 3 (Honesty).

### 4.6 Persistent HUD & Bitmap Typography

- **Typography:** rendered via Raylib's built-in `rtext` engine (`LoadFontFromImage` over a pre-baked PNG sprite-font sheet, or `LoadFontData` with `FONT_BITMAP` + `GenImageFontAtlas` on `Kenney Fonts` TTF, sampled with `TEXTURE_FILTER_POINT` so anti-aliasing is disabled). Uses a fixed-width **`6 x 8 px` bitmap font** for body/labels/counters and **`8 x 10 px` bold numerals** for the Top Bar clock and building badges. Every label width is an exact multiple of `6 px` or `8 px`, preventing truncation or overlap.
- **Right Sidebar — 4 Fixed Flight Cards (`140 x 73 px` each):**
  - `y+3` (`12 px`): `[6 x 10 Livery Swatch]` + Flight ID (`AF104`) + Dep Time (`03:00`) + State Pill (`SCHED` / `CHK-IN` / `BOARD` / `CLOSED`).
  - `y+17` (`12 px`): Active Deadline Countdown (`CHK -11:20` or `GATE -04:10`; amber under `10 min`, pulsing red under `3 min`).
  - `y+32` (`7 px`): Stacked Progress Bar (`130 x 5 px` inside `1 px` border) — green = `boarded`, flight colour = `in-system`, red = `missed` out of `N`.
  - `y+43` (`12 px`): `N:48  B:14  M:2` (`M` highlights red when `> 0`).
  - `y+56` (`12 px`): Per-checkpoint distribution (`C:12 P:6 S:4 G:12`).
  - Empty slot displays `SLOT N: IDLE` in muted `#8b9bb4`.
- **Contextual Milestone Banners (`(68, 36, 360, 22)`):**
  - Triggered by flight state changes (`CHECK-IN OPEN`, `CHECK-IN CLOSED`, `BOARDING OPEN`, `GATE CLOSED`).
  - Fixed ring queue of up to `8` banners; displays `1` banner at a time for `2.5 s` real time (snapping to `1.2 s` if another banner is waiting) using `UI Pack - Pixel Adventure` ribbon styling.

---

## 5. UX, Interactions, and Animation at `80x` Speed

### 5.1 Read-Only Controls

In v1, the front end sends **no simulation commands** to the back end; all controls adjust local viewing and inspection state only:

| Input | Action |
| --- | --- |
| Click building on Global Map / Top Bar tab / keys `1`–`5` | Switch between Global Map (`1`), Check-in (`2`), Passport (`3`), Security (`4`), Gates (`5`) |
| `Esc` or `Tab` | Clear selection/filter first, or return to Global Map (`Tab` cycles views `1 -> 5`) |
| Click Flight Card or keys `F1`–`F4` | Toggle highlight on that flight (gold selection outline on its bays and above its passengers' heads across all views) |
| Hover any passenger, counter, booth, arch, or gate | Show exact ID, flight, stage, and queue/service status in the Bottom Strip |
| Click passenger or lane | Pin inspector details in Bottom Strip until clicked away / `Esc` |
| `F11` | Toggle borderless fullscreen / windowed `2x` |
| `G` / `H` | Toggle subtle lane-ID labels (`G`) or compact controls help overlay (`H`) |

### 5.2 Honest Animation at `80x` Simulation Speed

At `80x` real time, check-in takes `3.75 s` and passport takes `2.25 s`, while security takes `0.25 s` and boarding takes `0.125 s` (8 passengers/sec per gate). Standard slow walking animations would lag far behind truth and hide throughput. Therefore:

1. **Logical state is authoritative every frame:** queue counts, in-service occupant, and flight counters come straight from the latest snapshot.
2. **Fast slot interpolation (`100 ms` ease-out):** when a passenger moves up one slot in a queue, their visual `(x, y)` lerps quickly over `100 ms`; if their queue position jumps by `> 3` slots (or after a full-state resync), they snap immediately.
3. **Non-blocking visual ghosts (`180 ms`):** when a passenger finishes Security or Boarding and leaves the snapshot's lane, a purely visual ghost sprite pops upward (`+8 px`) with a tiny green checkmark (`180 ms` fade) so rapid `8 pax/s` boarding reads as crisp, energetic movement without holding the logical slot.
4. **Global Map transit couriers (`300 ms`):** when a passenger advances stages between snapshots, a `4 x 4 px` flight-coloured dot glides along the connecting concourse (`A`, `B`, or `C`) while the destination building's queue counter already reflects the true state.
5. **Missed-passenger feedback (`600 ms`):** passengers flagged missed spawn a `600 ms` red `!` pop and walk-fade toward the exit while the Flight Card's `M:` counter flashes red for `1.0 s`.
6. **Health states:** if the model reports `CLOCK_STALLED` (amber) or `BACKEND_LOST` (red), the Top Bar pill updates and a compact non-intrusive status chip appears without clearing the last known airport scene.

---

## 6. C11 Architecture & Module Plan

### 6.1 Directory Layout

```text
src/
└── gui/
    ├── main_gui.c          # Main thread entry point, window lifecycle, 60 FPS loop
    ├── gfx_backend.h       # Thin pointer-based rendering & input abstraction (STYLES-clean)
    ├── gfx_raylib.c        # Raylib 6.2 implementation (ONLY file including <raylib.h>)
    ├── gui_assets.h/.c     # Texture/atlas/font loading & manifest validation (startup only)
    ├── gui_model_view.h    # Read-only snapshot types & gui_model_read_snapshot() contract
    ├── gui_app.h/.c        # Top-level UI state (active view, selection, hover, banners)
    ├── gui_layout.h/.c     # Pure coordinate math, lane slot grids, adaptive queue stride, hit-testing
    ├── gui_anim.h/.c       # Static pools for per-pax lerp, ghost pops, Global Map couriers
    ├── gui_hud.h/.c        # Top Bar, 4 Flight Cards, Bottom Strip, Banner queue rendering
    └── gui_views.h/.c      # Global Map + 4 Interior Views rendering
assets/
├── ASSETS.md               # Author, source URL, licence (CC0 1.0), and provenance register
├── fonts/                  # Pre-baked 6x8 and 8x10 bitmap font PNGs
└── sprites/                # Packed 16x16 world, character, aircraft, and UI 9-slice sheets
tests/
└── gui/
    ├── test_gui_layout.c   # Queue stride, slot coordinates, hit-testing, window-to-virtual mapping
    ├── test_gui_anim.c     # Fixed pool bounds, 100 ms ease, ghost expiry, resync snapping
    └── test_gui_hud.c      # Countdown formatting, banner queue FIFO, flight card stats
```

### 6.2 Boundary with the Excluded Communication Layer

Each frame on the main thread begins with a single lock-copy-unlock call into the excluded model layer:

```c
// Declared in gui_model_view.h; implemented by the model/comm subsystem (out of scope here).
bool gui_model_read_snapshot(gui_snapshot_t *out_snapshot);
```

`out_snapshot` points to a **file-scope `STATIC` struct** in `gui_app.c` (respecting `-Wstack-usage=1024`), holding:
- extrapolated simulation tick + connection/clock health enum;
- `4` flight records (ID, slot colour index, departure tick, state, `N`, `checked_in`, `boarded`, `missed_checkin`, `missed_gate`, lane assignments);
- `12` check-in + `6` passport + `4` security + `4` boarding lane summaries (in-service passenger ID, queue length, ordered array of queued passenger IDs);
- `4` gate waiting area passenger ID arrays (max `60` each);
- `240` active passenger slots (ID, flight slot `0..3`, stage, lane, status, state sequence counter);
- ring of recent discrete transition/deadline events since the last snapshot (for triggering banners, missed pops, and Global Map couriers without diffing every array manually).

### 6.3 Static Memory & `STYLES.md` Compliance

- All frontend files under `src/gui/` follow `.agents/STYLES.md` (C11, tabs, K&R braces, 100-column limit, `STATIC`, Doxygen on every function, British English comments, adopted MISRA C:2012 subset).
- Animation pools are compile-time fixed arrays (`MAX_PAX = 240`, `MAX_GHOSTS = 128`, `MAX_WALKERS = 64`, `MAX_BANNERS = 8`) with `_Static_assert` bounds checks.
- The GUI is its own executable target (name to be chosen, for example `airport_gui`), separate from the back-end executable. Only this target compiles `src/gui/` and links Raylib; the back-end target neither links it nor depends on it.
- CMake guards the GUI executable behind `option(BUILD_GUI "Build the Raylib GUI front end" OFF)` (or dedicated preset) so headless back-end unit tests and CI sanitizer runs stay fast and self-contained.

---

## 7. Implementation Stages & Verification Plan

Aligned with [the broad GUI plan §1](plan.md#L16-L23), frontend implementation proceeds in four incremental stages:

| Stage | Scope | Done Criteria |
| --- | --- | --- |
| **1. Prototype** | `gfx_backend`, `640 x 360` integer-scaled `RenderTexture2D`, Top Bar + 4 Flight Cards, rectangle-drawn Global Map + Check-in view wired to `gui_model_read_snapshot` | Window opens cleanly at `2x` (`1280 x 720`), scales crisply on resize, tabs `1`–`5` switch views, coloured rectangles move accurately for 1 flight |
| **2. Vertical Slice** | Download & register Kenney Tiny assets, implement `gui_assets`, draw custom check-in & aircraft sprites, animate Global Map + Check-in Hall + HUD + Banners for 1 flight | Real `16 x 16` pixel art with zero blur, live flight card countdown & progress bar, banners fire on `T-180`/`T-60`, `test_gui_*` unit suites pass under `asan`/`tsan`/`valgrind`/`helgrind` |
| **3. Production** | Custom passport booth, security arch, gate benches, and all 6–8 passenger variants; enable all 4 interior views + up to 4 active flights (`240` pax) + hover/click inspector | All 5 views populated and legible at `N=60 x 4` flights, `+N` overflow badges verified under stress test, flight highlight works across shared queues |
| **4. Polish** | Tune `100 ms` queue ease & `180 ms` boarding pops at `80x`, `H` legend overlay, `F11` fullscreen, full `assets/ASSETS.md` audit | Team playtest sign-off, zero visual overlaps or clipped text at `2x`/`3x`/`4x`, clean static-analysis and sanitizer pass on all non-Raylib modules |
