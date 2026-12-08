# AI Smart Airport: Detailed Frontend Plan

Status: detailed design for the front-end ("game"-like) executable, building upon [the broad GUI plan](plan.md). The front end is a **separate executable with its own CMake target, running as a separate process from the back end**; it shares only the socket and the protocol header with it.

**Scope.** This document covers **only the front-end UI, rendering, art, UX, and client-side C architecture**. The back-end telemetry thread, front-end listening thread, socket transport, and binary wire protocol are **excluded**; the front end treats the local mutex-protected airport model populated by the communication layer as an external read-only input.

**Revision.** Revised on 2026-12-03 after a critical review. Every geometric claim below is asserted by `.agents/tools/gui_mockup.py`, which also renders the wireframes in [`mockups/`](mockups/); colour and capacity claims are asserted by `.agents/tools/gui_checks.py`. If this text and those scripts disagree, fix the one that is wrong.

**Revision 2026-12-07.** Section 6 reconciled with the protocol decisions of the broad plan (no hello, snapshots instead of full states, derived events, estimated speed, aircraft by location).

**Revision 2026-12-04.** Added plane traffic and arrivals (views `6` and `7`, the arrivals strip and airfield pills on the map, arrival cards, eight flight-tag patterns and the capability-driven contract of 6.3). Iteration 1 leaves both out of scope, but the GUI plan is independent of that: both are drawn only when the back end reports them.

---

## 1. Design Goals

Following the pillars of [the broad GUI plan](plan.md#2-pitch-and-pillars), the front end must satisfy four engineering and visual criteria:

1. **Readable at a glance:** queue lengths, server activity, approaching flight deadlines, and missed passengers are legible immediately in every view, even at the default `80x` simulation speed where security (`0.25 s` real time) and boarding (`0.125 s` real time) turn over several times per second.
2. **Cohesive 8-bit charm:** all world tiles, characters, UI panels, cursors, and custom-drawn airport sprites share one locked palette, one `16 x 16` base grid, one outline weight (`1 px`), and one perspective.
3. **Honest:** rendered counts, queue positions, and flight states always reflect the model. Everything else on screen belongs to one of the three classes in section 5.2, and none of it may be mistaken for state.
4. **Accessible and clean:** no meaning carried by colour alone, readable contrast for all text, no flashing above `1 Hz`, and zero overlapping text or clipped queues (asserted by the mock-up script and, later, by golden-image tests).

---

## 2. Graphics Library Decision

### Decision: Raylib (`v6.2`) in C11

The front end uses **Raylib**, version-locked via CMake `FetchContent` (`GIT_REPOSITORY https://github.com/raysan5/raylib.git`, pinned to release tag `6.2` / commit `02566453880e06bec97f5b8160fa6fe1e98397ca`, with `BUILD_EXAMPLES=OFF` and `PLATFORM=Desktop`). The tag and commit were checked against the upstream repository (`git ls-remote`) on 2026-12-03: tag `6.2` points directly at that commit.

Raylib is isolated behind `gfx_backend.h` (section 6), so replacing it later touches one file. The choice is made for the reasons below, not because of what is installed on any particular development host.

**Built-in font renderer.** Raylib includes its own `rtext` font-rendering module (`SUPPORT_MODULE_RTEXT 1`) with `stb_truetype` rasterisation (`LoadFontEx`, or `LoadFontData` with `FONT_BITMAP` + `GenImageFontAtlas`), BMFont `.fnt` loading (`LoadFont`), PNG sprite-font loading (`LoadFontFromImage`), measurement (`MeasureTextEx`) and drawing (`DrawTextEx`). No separate font dependency is required.

**Dependency version-locking policy.** All external dependencies **must be declared and version-locked through CMake `FetchContent`** using an immutable release tag or exact commit SHA (matching `cmock` `v2.7.0` in [tests/CMakeLists.txt](../../tests/CMakeLists.txt)), never tracking `HEAD`, `main`, or unpinned system packages.

**What `FetchContent` does not cover.** Raylib is built from source, so a Linux build host still needs the system OpenGL and X11 development packages (for example `libgl1-mesa-dev`, `libx11-dev`, `libxrandr-dev`, `libxi-dev`, `libxcursor-dev`, `libxinerama-dev`, or `xorg-dev`) and network access at configure time. These are prerequisites of the `BUILD_GUI=ON` configuration only. Back-end builds, unit tests and sanitizer runs use `BUILD_GUI=OFF` and need none of it. The prerequisite list goes into the README when the target is added.

### Why Raylib over Alternatives

| Criterion | Raylib `6.2` (chosen) | SDL2 (+ `SDL2_image` / `SDL2_ttf`) | GLFW + OpenGL / Cairo |
| --- | --- | --- | --- |
| **Pixel-art integer scaling** | Built-in integer-zoom `Camera2D` (nearest-neighbour sprites) | `SDL_RenderSetLogicalSize` + `SDL_RenderSetIntegerScale` | Manual FBO + quad shader (OpenGL) or CPU blitting (Cairo) |
| **Fonts and UI primitives** | Built-in `rtext`, PNG loading (`LoadTexture`), 9-slice (`DrawTextureNPatch`), atlas rectangles (`DrawTexturePro`) | Image and font loading need the separate `SDL2_image` and `SDL2_ttf` (and FreeType), each pinned through `FetchContent` | Image loading, atlas blitting, 9-slice and font rendering written from scratch |
| **C11 and CMake fit** | Native C API, single header `raylib.h`, self-contained `FetchContent` | C API, several chained dependencies | High boilerplate |
| **Threading model** | Window and GL calls on the main thread, matching [the broad plan](plan.md#5-technical-notes) | Render calls on the main thread | Render calls on the main thread |

### Compiler Warnings, `STYLES.md`, and Testability Boundary

`CMakeLists.txt` enables strict warnings on `sim_warnings` (including `-Waggregate-return`, `-Wdouble-promotion` and `-Wfloat-equal`), while Raylib's public C API passes and returns small structs by value (`Vector2`, `Rectangle`, `Color`, `Texture2D`). To preserve strict checking across our own code:

- **Thin platform boundary (`src/frontend/gfx_backend.h` + `src/frontend/gfx_raylib.c`):** only `gfx_raylib.c` includes `<raylib.h>` and compiles with `-Wno-aggregate-return` (plus `-Wno-float-equal` / `-Wno-double-promotion` if needed). All other `src/frontend/*.c` files use pointer-based `gfx_*` wrappers and compile cleanly against the full `sim_warnings` target.
- **Headless rendering through raylib's own `Memory` platform** (`-DSIM_GUI_PLATFORM=Memory`): a software renderer that needs no window, GL driver or display. The **whole** drawing code (views, HUD, banners) therefore runs headless under the sanitizers and in CI, and a screenshot can be compared byte for byte with a committed golden image. This is the mechanism that enforces "no overlap, no clipping" after the mock-ups are replaced by real code. It replaces the second backend (`gfx_soft.c`) that an earlier draft planned: the scaffold showed that raylib already provides one, and writing a second rasteriser would be extra code to keep in step with the real one. Known quirks, handled in `gfx_raylib.c` only: its screen read-back is upside down and BGRA, and an offscreen `RenderTexture2D` reads back blank, which is why the canvas is drawn to the window under an integer-zoom `Camera2D` instead of a render texture.
- **Headless unit testability:** layout calculations, queue-slot positioning, hit-testing, banner queuing and animation state machines live in pure C11 modules (`gui_layout`, `gui_anim`, `gui_hud`) with zero Raylib dependency. They run under `asan`, `tsan`, `valgrind` and `helgrind` via Unity/CMock.
- **Static allocation rule (SDD-15):** textures and fonts are loaded once in `gui_init()` and unloaded in `gui_deinit()`. No `malloc`/`free` occurs in the per-frame update or render loop.

---

## 3. Visual Style, Sprite Sourcing, and Missing-Asset Rules

### 3.1 Selected Public Asset Family

Rather than mixing disparate pixel styles, all base art comes from **one family: Kenney's "Tiny" 16x16 series plus matching Kenney pixel UI packs**, all under **CC0 1.0**.

| Pack | Source | Verified on 2026-12-03 | Still to verify by downloading | Intended use |
| --- | --- | --- | --- | --- |
| **Tiny City** | `kenney.nl/assets/tiny-city` | Exists, CC0, `130` assets, `16 x 16` pieces for streets, districts and props | Whether it contains characters, doors and vehicles (the pack page does not list them), and the outline colour | Terminal exterior, doors, roads, props; character template |
| **Tiny Factory** | `kenney.nl/assets/tiny-factory` | Exists, `130` files (release notice); the page itself could not be fetched | Licence text, tile size, conveyors, scanners, floor tiles | Conveyor belts, scanner machines, floors, hazard stripes |
| **Tiny Town** | `kenney.nl/assets/tiny-town` | Exists, CC0, `130` files, `16 x 16` | Contents | Supplementary floors, signs, doors |
| **Tiny Ski** | `kenney.nl/assets/tiny-ski` | Exists, CC0, `130` files, `16 x 16` | Whether it has numerals, letters and arrows (the page does not say) | Direction chevrons, signage glyphs |
| **UI Pack - Pixel Adventure** | `kenney.nl/assets/ui-pack-pixel-adventure` | Exists (listed beside `UI Pack - Adventure`, which is a different, non-pixel pack) | Asset count, licence text, 9-slice geometry | HUD panels, buttons, banner ribbons |
| **Cursor Pixel Pack** | `kenney.nl/assets/cursor-pixel-pack` | Exists, CC0, `180` files, `16 x 16` | Contents | Pointer and hover cursors, icons |
| **Kenney Fonts** | `kenney.nl/assets/kenney-fonts` | Exists, CC0, `11` files, tagged pixel | Pixel size and whether any font is monospaced (the page does not say) | Candidate body font, see 4.6 |

**Asset audit gate.** The "still to verify" column is a dependency of the vertical slice, not a detail. Before any sprite is used, each pack is downloaded into its own clean directory and audited: confirm the licence file, list the sprites that actually exist, and **extract the real palette and outline colour with a script**. Until then, every hex value in 3.2 that claims to be derived from the packs is provisional. The audit result is recorded in `assets/ASSETS.md` (source URL, author, licence, version or SHA, modified status) before any asset is referenced in code. If the characters turn out not to exist in `Tiny City`, `Tiny Town` and the other packs of the series are searched next, and a custom character template is drawn only after that.

### 3.2 Palette and Semantic Colour Coding

The master palette is locked after the audit. The values below are the working set, and the checks in `gui_checks.py` must pass for any replacement.

| Role | Hex | Usage |
| --- | --- | --- |
| **Universal Outline** | `#3f2631` | `1 px` exterior outline on world sprites, characters, furniture and UI frames (never `#000000`) |
| **Ink** | `#2a3040` | HUD panel fill, letterbox, backdrop. **All text is drawn on Ink** |
| **Tarmac** | `#373e4c` | Outdoor aircraft apron |
| **Slate Dark / Mid / Light** | `#3e4e6e` / `#5a6988` / `#8b9bb4` | Panel borders, terminal walls, steel frames, equipment |
| **Concrete / Cream** | `#c0cbdc` / `#e9d4d0` | Roofs, walkways, glass highlights; Cream is the primary text colour |
| **Warm Floor and Tan** | `#97695a` / `#bd6c4a` / `#eaa56c` | Check-in hall floor, desks, the single skin colour (`#eaa56c`) |
| **Status: Open / OK** | `#84c669` | A stage or server is open or serving: `CHK-IN` and `BOARD` pills, server LEDs, `LIVE` |
| **Status: Time pressure** | `#fdbe53` | A deadline is near (countdown under `10 min`) |
| **Character sub-palette** | skin: one colour, `#eaa56c`; hair `#2a1c24 #8b5a2b #d8b878 #c0cbdc #5a3a2a`; tops `#5a6988 #8b9bb4 #c0cbdc #e9d4d0 #6b5b4a #4a4f5c`; trousers `#3e4e6e #97695a #4a4f5c`; scarf `#bd6c4a` | Passengers only (3.3). **Clothing and hair never use the status or livery hues**, and no top, hair or scarf colour is close to the skin colour, so head and body never merge and a person cannot be mistaken for a status mark or a flight tag |
| **Status: Alert / Missed** | `#c34b35` (sprites, bars, marks) and `#a63a2a` (pill fill) | Missed passengers, closed deadlines with missed passengers, deadline-risk badges. Exclusively reserved |

**Floors.** A flat floor colour gave passengers little contrast (brown trousers and tops on a tan floor, light-slate tops on a light-slate floor) and looked empty. Each hall now has a detailed floor in a **mid-dark, low-saturation tone** so that the light skin, hair and tops stand out and the `1 px` Outline of every sprite stays visible. Each floor is a checker of two close tones, `1 px` grout on the tile edges and `3` deterministic flecks per tile (positions from the tile coordinates, so nothing flickers):

| Floor | Used in | Base / alt / grout / fleck light / fleck dark |
| --- | --- | --- |
| Warm | Check-in hall | `#7a6563` / `#826d6a` / `#6c5a5a` / `#8d7875` / `#665353` |
| Cool | Passport, security, gate lounge | `#56647f` / `#5d6b87` / `#4c5972` / `#697894` / `#48546b` |
| Dusk | Gate boarding-queue columns (darker, so the queue reads as a separate zone) | `#4a5670` / `#505c77` / `#424d65` / `#5c6a85` / `#3d475d` |

**Airside surfaces.** Outdoor ground is **not tiled**: a grid of grout lines would read as an indoor floor. The airfield view (and the apron art elsewhere) uses continuous surfaces with fine per-pixel grain (about `12 %` light and `6 %` dark pixels, from a hash of the pixel position, so it is static) instead:

| Surface | Used for | Base / light grain / dark grain | Extra detail |
| --- | --- | --- | --- |
| Grass | Infield, between the taxilane and the runway | `#34433f` / `#3b4b46` / `#2e3b38` | sparse two-pixel tufts |
| Concrete | Stand apron (rows `1..5`) | `#4a5262` / `#515a6b` / `#434b5a` | slab joints every `4` tiles (`1 px`, `#3d4452`), a faint oil stain under each nose wheel |
| Asphalt | Taxilane and connectors | `#373e4c` / `#3d4554` / `#323845` | repair patches (`#3a4150`), darker kerb lines on the connectors |
| Runway | Runway | `#2a2e3a` / `#30343f` / `#252832` | Cream edge lines, rubber streaks at the touchdown zone (`#23262f`), joints every `6` tiles |

All markings use Slate Light or Cream (amber stays reserved for time pressure). The aircraft body (`#c0cbdc`) contrasts with every surface by at least `3:1` and the grain is within `1.35:1` of each base, both asserted in `gui_checks.py`. Text is never drawn on a surface: labels sit on Ink plates and the approach and hold strips on an Ink panel.

Floor detail stays quiet: every detail tone is within a contrast of `1.35:1` of its base, so the floor never competes with a sprite or a status colour, and no floor tone is a status, livery or sprite colour. The floors are scenery and carry no meaning. `gui_checks.py` asserts the detail contrast and the minimum contrast of floors against the Outline and the skin colour.

**Semantic rules.**

- **Green means open or serving, amber means time pressure, red means missed or at risk.** Colours report state, not arbitrary thresholds: the earlier "green under 50 %, amber under 85 %, red over 85 % utilisation" rule is removed because no such utilisation metric exists in the model.
- **Colour never carries meaning alone.** Every status has text or a shape as well (pill words, hollow versus filled LEDs, the `!` mark). This matters because green and amber are nearly identical for protan viewers (`CIEDE2000` of `5`, and `10` for deutan). The same reason makes the missed mark a Cream `!` glyph: brown hair and the alert red converge for protan and deutan viewers.
- **Red is a fill, never a text colour.** `#c34b35` text has a contrast ratio of `2.7:1` on Ink and `1.7:1` on Slate Dark. Red items are pills or bars with Cream text on `#a63a2a` (`4.5:1`).
- **Text contrast.** Only these pairs are used for text, each at least `4.5:1` (asserted): Cream on Ink `9.3:1`, Cream on Slate Dark `5.9:1`, Amber on Ink `7.9:1`, Green on Ink `6.3:1`, Slate Light on Ink `4.7:1` (secondary text only), Ink on Amber `7.9:1`, Ink on Green `6.3:1`, Cream on the alert fill `4.5:1`. Everything else is forbidden for text: Cream on Slate Mid is only `3.9:1`, Slate Light on Slate Dark only `3.0:1`, Green on Slate Dark `4.1:1`, and the livery colours range from `1.0:1` to `7.4:1` on Slate Dark.
- **Selection** is a Cream outline with corner brackets, not amber, so it cannot be mistaken for a warning.

**Flight livery (4 active flight slots).** The first draft used Sky Blue, Violet, Teal and Rose. Under colour-blind simulation (Machado, severity 1.0) Sky Blue and Violet were `CIEDE2000 = 4` apart for deutan viewers, Teal and Rose `9`, and Teal and Green `10` for tritan viewers. The livery set is replaced, and **every flight is also identified by a pattern**, so colour is secondary:

| Slot | Letter | Colour | Hex | Tag pattern (4 x 4 interior) |
| --- | --- | --- | --- | --- |
| `0` | A | Blue | `#4477AA` | solid |
| `1` | B | Wine | `#882255` | ring (hollow square) |
| `2` | C | Ivory | `#F4F1EA` | checker |
| `3` | D | Lilac | `#B9A2E8` | top bar (upper two rows) |

The set came from an exhaustive search over `27` colour-blind-safe candidates (Okabe-Ito, Paul Tol, extras), scored by the worst pair across normal, protan, deutan and tritan vision. The top-ranked sets (`17.4`) are all cool and dark (blue, indigo, ivory, lilac). The chosen set is the best one that includes a warm hue: `CIEDE2000 = 17` at worst within the set and `15` against the Open, Time and Alert colours. The patterns differ from each other by at least `4` of `16` pixels. A **ninth pattern is reserved for an unknown flight** (a passenger first seen in a snapshot, in a shared passport or security lane, whose flight no check-in group or gate tells): the **bottom bar** (lower two rows) in Slate Light, at least `8` pixels from every other pattern (asserted). The missed state's grey tag keeps its own flight's pattern plus the red mark, so the two cannot be confused. **Eight patterns, four colours:** slots `0..3` are **departing** flights (solid, ring, checker, top bar) and slots `4..7` are **arriving** flights (left bar, cross, diagonals, X). The colour is `slot mod 4` and is only supplementary; the pattern is unique over all eight slots, so a departing `FL104` and an arriving `AR501` can share a view without being confused (the first draft reused the four patterns, and the two looked identical on the airfield). An **arriving** flight's tag also carries a `4 + 2 px` point under it (a small down arrow) wherever the tag is drawn as a UI element (cards, door pills, name plates), and an arriving passenger wears the tag on the **left** shoulder instead of the right. The eight patterns are asserted by `gui_checks.py` (minimum Hamming distance `4`). The livery colours have poor luminance contrast against the tan floor (Blue `1.0:1`) and Ink (Wine `1.5:1`), so **every livery element carries a `1 px` Outline border and the pattern, not the colour, is what identifies the flight**.

Flight labels are derived by the front end from the numeric flight ID (for example `FL` plus three digits). Real airline designators are not used.

### 3.3 Missing Sprites and Style-Matching Design Rules

The Kenney Tiny packs are expected to cover buildings, conveyors, scanners, floors, UI panels and base character silhouettes (subject to the audit in 3.1), leaving **nine airport-specific sprite groups** to draw manually (group `1` was extended and groups `6` to `8` were added for plane traffic and arrivals):

1. **Top-down aircraft (`48 x 32 px`, 3 x 2 tiles), in four headings** (east, and the same art rotated by `90`, `180` and `270` degrees, `32 x 48 px` for north and south), used parked, moving and on the runway: white-slate fuselage, swept wings, cockpit visor, and a **livery layer** (tailfin and wingtip) drawn as a separate white mask sprite and tinted with the flight colour at draw time. Raylib's tint multiplies the whole sprite, so tinting a part of a sprite needs this second layer (or four pre-baked variants). The size is chosen so a stand (`64 x 64 px`) holds a `16 px` jetway stub and the plane side by side.
2. **Jetway boarding bridge (`16 x 16 px` stub on the map, `32 x 16 px` in the gate view):** steel corrugated tube with a glass end-collar.
3. **Passport control booth (`32 x 32 px`, 2 x 2 tiles):** wood and slate counter, glass partition, officer, and a `5 x 5 px` stamp icon.
4. **Walk-through metal detector arch (`16 x 32 px`, 1 x 2 tiles)** with a `3 x 2 px` status lamp on the lintel (Open green, scanning amber, alert red) and a matching X-ray tunnel (`32 x 48 px`) and tray table (`32 x 16 px`).
5. **Gate furniture:** podium and agent (`48 x 28 px`), and benches as scenery along the walls. Passengers are drawn standing or seated by `passenger_id`, which is cosmetic (section 5.2).
6. **Plane glyph (`16 x 16 px`)** for the approach and hold strips of the airfield view: a one-colour silhouette with a `1 px` outline and the flight tag under it (mock-up in [`mockups/airfield.png`](mockups/airfield.png)).
7. **Arrivals furniture:** the curb door (`48 x 16 px`).
8. **Airfield tiles:** runway edge and threshold bars, centre-line dash (`16 x 2 px`), taxiway connector and stand guide line, all on the Apron floor (3.2).
9. **Passenger sprites (`16 x 16 px`).** Built from parts, so that a crowd of 240 reads as 240 different people. Mock-up: [`mockups/passengers.png`](mockups/passengers.png), which shows `16` variants, a column at the full and at the compressed pitch, the flight tags and the missed state.

   | Part | Options | Where (rows `0..15`) |
   | --- | --- | --- |
   | Skin | One standard colour, plus a darker mouth pixel | head interior, rows `1..6` |
   | Hair | `4` styles (short with sideburns, long with side curtains, cap with brim, ponytail) in `5` colours | rows `0..6` |
   | Face | Eyes on row `4`; glasses replace them with a dark bar and two light lens pixels; a beard for about one passenger in four (covers the mouth) | rows `4..6` |
   | Top | `6` colours, `3` styles (plain, horizontal stripe, open collar), darker sleeves, visible hands | rows `7..11` |
   | Accessory | none, backpack (straps on the chest, pack at the left), glasses, scarf | rows `4..12` |
   | Suitcase | rolling case at the right foot for about one passenger in four | rows `11..15`, detail only |
   | Trousers and shoes | `3` colours, shoes in Slate Dark | rows `12..15`, detail only |
   | Flight tag | `6 x 6 px` with a `1 px` outline and the `4 x 4` pattern of 3.2, on the right shoulder for a departing passenger and on the **left** shoulder for an arriving one | rows `5..10` |

   - **Deterministic appearance.** The look is chosen from the passenger ID by a `32`-bit multiplicative hash with a final mixing step, sliced into the fields above, so a passenger never changes clothes and the C code and the mock-up agree. Over IDs `1..240` the top `11` rows show `218` distinct appearances (asserted `>= 200`); hair, beard, top, glasses and the other accessories carry the variety, with one skin colour.
   - **Animation set:** a **walking gait** and a **back-facing version** (5.3, rule 11), and a **2-frame idle sway** offset by `passenger_id` so a queue does not move in lockstep. Legs are a separate layer with three states (together, left leg out and lifted, right leg out and lifted), and the head and torso layer has a front and a back version, so no per-passenger sprite sheet is baked. A standing passenger faces the viewer, so faces stay visible and discernible; a **passenger in motion shows their back**, which makes movement readable at a glance. Passengers stand on **detailed floors** (3.2, "Floors"). The mock-up sheet ([`mockups/passengers.png`](mockups/passengers.png)) shows all six frames.
   - **Missed state:** the tag turns Slate Light (grey) and a `3 x 5 px` red mark with a Cream `!` is drawn in the sprite's top-left corner. This state is **persistent for as long as the passenger is visible**, not a one-off pop (see 5.3). It also solves a real ambiguity: a flight slot is reused by the next flight, while the previous flight's missed passengers may still stand in the shared passport and security lines, so a grey tag guarantees they cannot be read as belonging to the new flight.

#### Strict Custom-Authoring Checklist

Every custom sprite **must** obey all of these rules:

1. **Grid and resolution:** authored at `1x` native (`16 x 16` or exact multiples). No half-pixels or rotation.
2. **Outline:** `1 px` closed exterior contour in `#3f2631` (never `#000000`); internal creases use a darker shade of the surface ramp.
3. **Perspective:** 3/4 oblique top-down. Top surfaces occupy roughly the upper `6 px` of a `16 px` object and front faces the lower `10 px`.
4. **Lighting:** top-left light source, 2 to 3 flat tones per material from the master palette (no gradients, dithering or anti-aliasing).
5. **Atlas packing:** sprites packed on a `16 x 16` cell grid with exact `1 px` transparent borders, sampled with `TEXTURE_FILTER_POINT`, into deterministic sheets under `assets/sprites/`.
6. **Identity in the top 11 rows:** hair, face, glasses, top, shoulders and flight tag of a passenger sprite must lie within its top `11` rows. Queues are compressed to an `11 px` pitch (4.5), which hides the lower `5` rows of every passenger except the last, and identity must survive that. Legs, shoes and the suitcase are decoration.
7. **Character colours:** only the character sub-palette of 3.2. Clothing and hair never use the status or livery hues.

---

## 4. Virtual Resolution, Scaling, and Exact UI Layout

Wireframes of every view at the sizes below are in [`mockups/`](mockups/) ([map](mockups/map.png), [check-in](mockups/checkin.png), [passport](mockups/passport.png), [security](mockups/security.png), [gate](mockups/gate.png), [passenger sprites](mockups/passengers.png)). They use rectangles and a `5 x 7` font only, so they show geometry and legibility, not final art.

### 4.1 Virtual Resolution and Integer Scaling

- **Virtual canvas:** **`640 x 360`** (`16:9`).
- **Exact integer multiples:** `1280 x 720` at `2x`, `1920 x 1080` at `3x`, `2560 x 1440` at `4x`, `3840 x 2160` at `6x`, all with zero borders.
- **Window rules:** the window opens at `1280 x 720`, is resizable and has a minimum size of `640 x 360` (`SetWindowMinSize`). On arbitrary dimensions `(win_w, win_h)` the scale is `max(1, min(win_w / 640, win_h / 360))` with integer division, centred with **Ink** letterboxing (one backdrop colour, not a second dark value). Mouse coordinates are mapped back to `[0..639, 0..359]` before hit-testing.
- **Pixel snapping.** Animations compute positions as floats, but every draw call receives **integer virtual coordinates** (rounded once, at the draw call). Fractional positions shimmer even with point filtering. All animation timing uses the real frame time (`GetFrameTime`), never frame counts, so behaviour is identical at any refresh rate.

### 4.2 Top-Level Screen Partition (`640 x 360`)

```text
  x=0                                                 x=496           x=640
y=0 +---------------------------------------------------+---------------+
    | TOP BAR: SIM HH:MM | LIVE | [1:MAP]..[7:ARR] | PAX/BRD/MIS | ARR/AC | 32 px
y=32+---------------------------------------------------+---------------+
    | [ Banner: x=64..432, y=32..48, viewport row 0 ]   | FLIGHT SLOT 0 |
    |                                                   | (140 x 72 px) |
    |                                                   +---------------+
    |              MAIN VIEWPORT (496 x 304)            | FLIGHT SLOT 1 |
    |            Exact 31 x 19 grid of 16x16 tiles      +---------------+
    |                                                   | FLIGHT SLOT 2 |
    |                                                   +---------------+
    |                                                   | FLIGHT SLOT 3 |
y=336+---------------------------------------------------+---------------+
    | BOTTOM STRIP: Hover/Selection Inspector  | Flight tag legend      | 24 px
y=360+---------------------------------------------------+---------------+
```

| Region | Bounds `(x, y, w, h)` | Purpose |
| --- | --- | --- |
| **Top Bar** | `(0, 0, 640, 32)` | Simulation clock, speed tag, connection pill (`LIVE` / `STALLED` / `LOST`), seven view tabs (`1:MAP` to `7:ARR`), departure counters, and the **arrivals counters** (`ARR` passengers in the arrivals flow, `AC` aircraft on the airfield, `OUT` passengers who have left through the curb). In the wireframe the tabs end at `x = 434`, the departure counters occupy `x = 452..530` and the arrivals counters `x = 540..612`, leaving `28 px` spare (asserted in the mock-up) |
| **Main Viewport** | `(0, 32, 496, 304)` | **Exact `31 x 19` tiles** showing the Global Map or one interior view |
| **Banner** | `(64, 32, 368, 16)` | One viewport row, tile-aligned and centred on the viewport (`x = 248`). It covers only row 0 (the top wall, or the apron window in the gate view) and **never covers a bay header**. The first draft placed it at `(68, 36, 360, 22)`, which reached `10 px` into row 1 and hid the flight headers |
| **Right Sidebar** | `(496, 32, 144, 304)` | 4 fixed Flight Cards of `140 x 72 px`: `2 + 4 x 72 + 3 x 4 + 2 = 304` (the first draft used `73 px` cards, `305 px` in total, `1 px` too tall) |
| **Bottom Strip** | `(0, 336, 640, 24)` | Left: hover or pinned inspector, or the latest event. Right: flight tag legend (`A` to `D`) and the missed marker |

### 4.3 View 1: Global Airport Map

The Global Map reads **left to right**, matching the passenger pipeline.

| Tile columns | Rows | Element | Content |
| --- | --- | --- | --- |
| `0..1` | `0..18` | **Curbside road** | Asphalt, crosswalk |
| `2..7` (`96 px`) | `2..16` | **Building 1: Check-in** | Header `1 CHECK-IN`; `12` lane columns grouped `3` per flight |
| `8` | `8..10` | **Concourse A** | Flow chevrons to Passport |
| `9..13` (`80 px`) | `2..16` | **Building 2: Passport** | Header `2 PASSPORT`; `6` lane columns |
| `14` | `8..10` | **Concourse B** | Flow chevrons to Security |
| `15..19` (`80 px`) | `2..16` | **Building 3: Security** | Header `3 SECURITY`; `4` lane columns |
| `20` | `8..10` | **Concourse C** | Flow chevrons to the gates |
| `21..26` (`96 px`) | `2..16` | **Building 4: Gates** | Header `4 GATES`; per flight a boarding-queue column and a lounge column (`8` columns) |
| `27..30` (`64 px`) | `0..18` | **Apron** | `4` stands of `4 x 4` tiles: a `16 px` jetway stub, a `48 x 32` aircraft and the flight label |

**Building content (replaces the "miniature crowd" and the utilisation bars).** Each lane is a **vertical stacked bar** whose segments are coloured by flight livery and ordered by flight slot, so the mix of flights is readable at a glance. The scale is `2 px` per passenger, with a faint tick every `10` passengers. A bar is `172 px` tall, so it holds `86` passengers; beyond that the top shows a `▲` cap. A row of `3 x 3 px` LEDs above the bars shows which servers are serving (filled) or idle (hollow). The pending total `Q n` is drawn at the foot. No threshold colours are used. All bars are asserted to stay inside their building (a gates building with `8` bars of `6 px` overflowed in the first wireframe and uses `5 px` bars now).

**Alert badge.** A red `!` pill is drawn in **row 1 above the roof** of a building (not in the header, where it collided with the label `3 SECURITY`) while an active flight is within `15` simulated minutes of check-in close with passengers still in check-in, or within `10` minutes of gate close with passengers not yet at the gate. It flashes at `1 Hz`.

**Concourses as flow meters.** The chevrons scroll at a speed proportional to the throughput measured over a sliding one-second real-time window of reported stage-exit events, and stand still when the stage is idle. This replaces the earlier per-passenger "courier" dots, which moved a dot along a `16 px` corridor in `300 ms` while the destination counter had already changed. That implied a transit the back end does not model. A measured rate is honest and still conveys flow. Per-passenger transit is revisited only if the back end gets a simulated transit delay (open item in [the broad plan](plan.md#8-risks-and-open-items)).

**Apron.** With the `AIRCRAFT` capability (6.3) each stand shows the real occupancy: the aircraft that the back end reports at that stand, its flight tag and its label, and an empty stand when none is there. Without the capability the aircraft is **scenery** (section 5.2): a plane is shown while the flight slot is active and the stand is empty otherwise, and nothing about it is claimed.

**Airfield summary (rows `0..1` above the stands, columns `27..30`).** A pill `RWY BUSY` or `RWY FREE`, with a **filled square when occupied and a hollow one when free** (shape, not colour), and a second pill `APP2 HLD1`: aircraft on approach and aircraft holding for the runway. These are the two numbers that tell the viewer, from any view's map, whether the runway is the bottleneck. Clicking the apron opens the airfield view.

**Arrivals strip (rows `17..18`, columns `2..26`).** The arrivals flow, drawn **right to left** (it starts at the apron and ends at the curb, the mirror of the departure flow above it): the arrow-tagged label `ARRIVALS`, then in flow order the pills `DEPL n` (passengers deplaning), `PASS n` (in passport control) and `OUT n` (left the airport), with left-pointing chevrons scrolling at the measured arrivals throughput (the same flow-meter rule as the concourses). Clicking it opens the arrivals view. Without the `ARRIVALS` capability the strip is hidden and the rows stay apron.

Clicking a building opens its interior view.

### 4.4 Interior Views

Every departure interior view has the same spatial grammar: passengers **enter from the bottom concourse**, **queue upward** toward the servers, and **leave through the top**. The arrivals view mirrors it (passengers come from the aircraft at the top and leave through the curb at the bottom), because arriving passengers walk away from the aircraft.

**Shared bay grid.** The check-in, security and gate views all use **four bays of `7` tiles separated by three one-tile dividers** (`4 x 7 + 3 = 31`, no outer walls). Bay `k` starts at tile column `8k`. Consequently **flight slot `k` is at the same horizontal position in the check-in and the gate view**, which makes the two views easy to read as one flight's journey.

#### View 2: Check-in Hall (`12` counters = `4` bays x `3` lanes)

- Bay: column `0` is a **livery pillar** (the flight tag pattern enlarged `3x` at the top, in the flight colour); columns `1..6` hold three lanes of `2` tiles.
- Rows: `0` top wall (banner row); `1` **header**, one line: tag, flight label, state word and countdown, `FL104 OPEN T-11M` (`16` characters = `96 px` of `112 px`); `2` desk and baggage conveyor, with the **service bar drawn on the desk face**; `3` in-service passenger; `4..16` queue (`13` rows); `17..18` concourse and entrance doors.
- The first draft put a `14 x 2 px` service bar *under* the in-service passenger, inside row 4, on top of the first queue slot, and used a two-line header that did not fit `16 px`.

#### View 3: Passport Control (`6` shared booths)

- Layout: `1 + 6 x 4 + 5 + 1 = 31` tiles (left wall, six booth lanes of `4` tiles, five dividers, right wall).
- Rows: `0` wall; `1` sign `P1` to `P6` and status LED; `2..3` glass booth (`32 x 32`) with its service bar on the counter; `4` in-service passenger; `5..16` queue (`12` rows); `17..18` concourse.
- Each booth has **its own line** (one FIFO per lane, as in the back end). The broad plan's earlier wording, "the common line", was wrong and is corrected there.

#### View 4: Security Checkpoint (`4` shared lanes)

- Bay grid as above, one lane per bay.
- Rows: `0` wall; `1` header `SEC n` and status LED; `2..4` X-ray tunnel (`32 x 48` at `+8 px`), metal detector arch (`14 x 44` at `+49 px`) and tray table (`32 x 16` at `+72 px`); `5` in-service passenger at the arch; `6..16` queue (`11` rows); `17..18` concourse.

#### View 5: Gate Lounge and Boarding (`4` gate bays)

- Rows: `0..2` apron window (aircraft nose, jetway, gate label `G1`); `3` header, one line, `FL104 BOARD T-24M` (`17` characters plus the tag = exactly `112 px`); `4..5` boarding podium and agent above the **head column** of the queue (columns `0..2`); `6..17` floor (`12` rows); `18` entrance corridor.
- **Floor split.** Columns `0..2` are the **boarding queue**: a three-column serpentine on a darker floor with chevrons showing the direction. Slot `0` is the top of column `0`, running down; the queue then continues up column `1` and down column `2`. Columns `3..6` are the **gate waiting area**, an open floor of standing and seated passengers separated from the queue by a rope line.
- **Why this split.** The first draft gave the waiting area `50` visible slots and claimed `32` seats from `4` banks of `4` seats (that is `16`), while the waiting area can hold all `N = 60` passengers. It gave the boarding queue a single `17`-slot column. With the generation profile (`66.7 %` of `N` join between `T-50` and `T-40`, and the gate opens at `T-40`) up to `40` passengers are queued **before the first one boards**. The seven-tile bay holds `51` queue slots and `68` waiting slots at the `11 px` pitch.
- Benches are scenery along the walls. Passengers are not mapped to seats.

#### View 6: Airfield (plane traffic)

Mock-up: [`mockups/airfield.png`](mockups/airfield.png). It shows the **single runway as a shared resource** (the airport's scarcest resource after the checkpoints), the four stands, and every aircraft the back end reports. It uses the same bay grid as the gate view, so stand `k` is above gate bay `k`.

| Rows | Content |
| --- | --- |
| `0` | Terminal facade (banner row) |
| `1` | Per bay: gate label `G1`..`G4`, the jetway stub, and a **name plate** (tag, flight name) right of the jetway |
| `2..4` | The aircraft at the stand, nose up (`32 x 48`), centred in the bay; stand guide line on row `5` |
| `5` | Per bay a **state word** left of the aircraft: `BOARD`, `DEPL`, `PUSH`, `STAND` (parked, nothing happening) or `FREE` (no aircraft) |
| `6..7` | **Taxilane** (`2` tiles, so a `48 x 32` aircraft fits exactly), centre line dashed |
| `8..11` | Infield with two `2`-tile **connectors** to the runway: columns `3..4` (departures enter the runway) and `22..23` (arrivals leave it) |
| `12..13` | **Runway** (`2` tiles), centre-line dashes, threshold bars at the west end. Both flows use it in the same direction, west to east |
| `14` | Two one-line headers: `APPROACH n` (columns `0..13`) and `HOLD n` (columns `16..29`) |
| `15..16` | **Strips of plane glyphs** (`28 px` pitch) with the ETA or wait under each: arrivals not yet on the runway, and departures waiting for it |
| `17..18` | Status line: `RWY BUSY  AR503 LANDING ROLL` or `RWY FREE`, with the same filled or hollow square |

A moving aircraft carries a **name plate** (tag and name) placed where it never covers another sprite: below a taxilane aircraft, above a runway aircraft and to the right of one on a connector. All aircraft claims and plates are asserted not to overlap. The sidebar shows the **arrival cards** (4.6) while this view is open.

The runway is shown as a queue deliberately: the approach strip and the hold strip are the *queues for the shared resource*, which is the same story as every other view. At most `7` glyphs per strip fit; beyond that a `+N` pill is drawn, as for passenger lanes.

#### View 7: Arrivals (deplane, passport control, curb)

Mock-up: [`mockups/arrivals.png`]. Arriving passengers go through **passport control only**: there is no baggage claim, the counterpart of departing passengers carrying no baggage. The stage structure is a proposal (nothing in the back end models arrivals yet), and the view is built from the lane records the back end reports (6.3), so lanes can be resized without changing the grammar.

| Rows | Content |
| --- | --- |
| `0` | Banner row |
| `1` | **Door strip**, four bays of `7` tiles, one per arriving flight: arrow-tag, name and `DEPL n/N` (deplaned so far out of the flight's `N`) |
| `2` | Passport lane headers on the passport grid (`1 + 6 x 4 + 5 + 1` tiles): `P1`..`P6` and an activity square |
| `3..13` | The **queue of each passport lane**, `11` rows, head at the bottom, tail above, flowing **down** |
| `14` | The passenger in service, directly above the booth |
| `15..16` | The booth (`32 x 32`); the service bar is the strip on top of the booth |
| `17..18` | Curb: `EXIT TO CURB` and six doors; leaving passengers walk down into a door and fade |

- **Painter's order** is by screen row, top first, in every view. In a downward lane the tail is above the head, so the tail is drawn first and each head is drawn over the legs of the passenger above it, and every head stays visible. A passenger who is walking down shows the front frames, so the only motion cue is the gait itself (visible at pitch `14` or more, rule 11); a standing passenger and a walking one differ little in a compressed downward queue. This is accepted.
- **Capacity** at the `11 px` pitch: a passport lane shows `15` queued passengers plus the one in service (asserted in `gui_checks.py`). A burst of two flights deplaning together (`2 x 60` passengers over `6` lanes, `20` per lane) can exceed `16` per lane, in which case the `+N` pill is shown, which is the intended signal.
- **No deadlines, no missed state.** The departure model's deadlines do not exist for arrivals, so this view uses no amber and no red. Waiting is shown only by queue length.
- **If arriving passengers share the six departure booths** (6.3), this view drops the passport zone: the door strip leads straight into the passport view, which then draws arriving passengers walking down with the left-hand tag, and this view keeps the doors and the curb.

### 4.5 Rendering up to 240 Passengers Legibly

A column of `n` sprites at vertical pitch `p` occupies `(n - 1) * p + 16` pixels. Sprites are drawn in **painter's order**, head of the queue first, so a rear passenger overlaps the lower rows of the one ahead of it and heads stay visible.

- **Pitch:** `16 px` while the queue fits, tightening smoothly down to `11 px` (the minimum that keeps heads, hair and tags unobstructed, see rule 6 in 3.3).
- **Visible capacity at `11 px`** (asserted): the first draft's capacities were wrong for two views.

| View | Queue height | Slots at `11 px` | First draft claimed |
| --- | --- | --- | --- |
| Check-in lane | `13` rows = `208 px` | `18` | `19` |
| Passport lane | `12` rows = `192 px` | `17` | `17` |
| Security lane | `11` rows = `176 px` | `15` | `16` |
| Boarding queue (`3` columns) | `3 x 192 px` | `51` | `17` |
| Gate waiting area (`4` columns) | `4 x 192 px` | `68` | `50` |

- **Overflow:** when the queue exceeds the capacity, the last slot shows an exact `+N` pill (Slate Dark with Cream text, `10 px` high) and `capacity - 1` sprites. The boarding queue (worst case `40`) and waiting area (worst case `60`) never overflow at `N <= 60`, so there the pill is only a safety net.
- **New arrivals.** A passenger who joins a lane appears at the lane's entrance and walks to the tail slot at a speed capped so that the walk takes at most `250 ms`. A passenger first seen in a snapshot, or whose step is larger than one (rule 2), snaps to the slot.
- **Hit-testing** resolves overlaps in favour of the passenger drawn last (front-most), and is covered by `test_gui_layout`.

### 4.6 Persistent HUD and Bitmap Typography

- **One font.** A `6 x 8 px` cell (`5 x 7` glyph plus spacing), **uppercase ASCII only** (digits, `: - + / ! . % < >` and space), so there are no descenders and every label width is a multiple of `6 px`. The earlier plan also specified `8 x 10` bold numerals for the clock and the badges; a second font is an extra asset risk with no benefit, so it is dropped. The font is rendered through `LoadFontFromImage` over a pre-baked PNG sheet.
- **Font acceptance test.** The claim that a `Kenney Fonts` face can be rasterised into a clean fixed `6 x 8` cell is unverified (the pack page states no pixel size or monospacing). Before the font is chosen, the candidate is rendered into a glyph atlas and every glyph in the character set is checked to fit its cell without clipping or anti-aliasing. If none passes, a `5 x 7` font sheet is drawn as a custom asset (it is `45` glyphs). The wireframes use such a sheet.
- **Clock.** `SIM HH:MM`. At `80x` one `60 fps` frame advances `1.33` simulated seconds, so a seconds field flickers unreadably and the minute digit changes every `0.75 s` real time. **Seconds are shown only at speeds of `4x` or below.**
- **Countdowns** show whole minutes, rounded up so they never read zero before the deadline: `T-11M`. Amber under `10` minutes. Under `3` minutes (`2.25 s` of real time at `80x`) the countdown is drawn on a red pill and flashes at `1 Hz`.
- **Right sidebar, four Flight Cards (`140 x 72 px`):**

| Line (`y` offset) | Content |
| --- | --- |
| `+3` | Flight tag (pattern), flight label, departure `HH:MM`, state pill: `SCHED` (slate), `CHK-IN` and `BOARD` (green), `CLOSED` (dark slate) |
| `+17` | Active countdown: `CHK T-11M`, `GATE T-24M` or `OPENS T-62M` |
| `+31` | Stacked bar, `130 x 7 px` outer, `128 px` inner, four segments in order: boarded (green), in system (flight colour), missed (red), **not yet arrived** (empty) out of `N`. Segment widths use largest-remainder rounding so they sum to exactly `128 px` and any non-zero count is at least `1 px` wide. The "not yet arrived" segment is needed because passengers are generated over time |
| `+42` | `N:48  B:14` and, when non-zero, `M:2` as a red pill (otherwise `M:0` in Slate Light) |
| `+54` | Distribution `C12 P6 S4 L12 Q3`: **C** check-in, **P** passport, **S** security, **L** gate waiting area (lounge), **Q** boarding queue (the first draft's `G` had no counterpart for the boarding queue) |

  An empty slot shows `SLOT n: IDLE` in Slate Light.
- **Arrival cards.** While the airfield or arrivals view is open (and under `Tab` on demand) the sidebar shows the same four-card layout for the **arriving** flights, so the sidebar never grows. The arrival-tag point marks them, and the summary in the top bar (`ARR`, `AC`, `OUT`) keeps the arrivals visible from every other view.

| Line (`y` offset) | Content |
| --- | --- |
| `+3` | Arrow-tag, flight label, scheduled arrival `HH:MM`, state pill: `INBOUND` and `LANDING` and `LANDED` (slate), `DEPLANE` (green), `DONE` (dark slate) |
| `+17` | `ETA T+04M`, `ROLLOUT`, `TAXI-IN G2` or `AT STAND G2` |
| `+31` | Stacked bar of `N`: left the airport (green), inside (flight colour), not yet deplaned (empty) |
| `+42` | `N:48  OUT:5` |
| `+54` | `D:9  P:17`: **D** deplaned and walking to passport control, **P** in passport control (the rest of `N` is either not yet deplaned or already out) |

- **Bottom strip legend** shows the tags of the current context: `A`..`D` and the missed marker in the departure views and the map, `E`..`H` and the word `ARRIVING` in the airfield and arrivals views.
- **Banners** `(64, 32, 368, 16)`: a flight tag and text that **names the flight**, for example `FL104 CHECK-IN CLOSES T-15M`. The first draft's bare `CHECK-IN OPEN` was meaningless with four flights. A ring of `8` banners, **dropping the oldest** on overflow (older banners are stale), each shown for `2.5 s` real time (`1.2 s` if another is waiting).

---

## 5. UX, Interactions, and Animation at `80x` Speed

### 5.1 Read-Only Controls

In v1 the front end sends **no simulation commands**. All controls change local viewing and inspection only.

| Input | Action |
| --- | --- |
| Click building / top bar tab / keys `1`-`7` | Switch between Global Map (`1`), Check-in (`2`), Passport (`3`), Security (`4`), Gates (`5`), Airfield (`6`), Arrivals (`7`). Tabs `6` and `7` are drawn disabled (Slate Dark) when the back end lacks the capability (6.2) |
| `Esc` or `Tab` | Clear selection first, or return to the Global Map (`Tab` cycles views) |
| Click Flight Card or keys `F1`-`F4` | Toggle highlight of that flight (Cream outline with corner brackets on its bay and above its passengers across all views) |
| Hover a passenger, counter, booth, arch or gate | Show exact ID, flight, stage and queue or service status in the Bottom Strip |
| Click a passenger or lane | Pin the inspector until clicked away or `Esc` |
| `F11` | Toggle borderless fullscreen and windowed `2x` |
| `G` / `H` | Toggle lane-ID labels / compact controls help overlay |

### 5.2 Honesty Classes

The "Honest" pillar is made checkable by classifying everything drawn.

| Class | Rule | Examples |
| --- | --- | --- |
| **State** | Comes from the model only, and is correct on every frame | Queue membership and order, in-service passenger, counters, LEDs, flight states, missed flag, countdowns |
| **Derived transient** | A cosmetic transform of a reported change, lasting at most `300 ms`, never changing a count | Slot easing, entry walk, exit ghost, missed flash |
| **Interpolated state** | A position that is a pure function of reported values: the phase, the tick at which it started, its planned duration and the extrapolated tick. It is **clamped at the end of its phase**, so it never runs ahead of the back end, and it never changes a count | An aircraft moving along its taxi route or the runway (5.3, rule 12) |
| **Scenery** | Static, or driven only by reported clock and flight fields, and never encoding state | Aircraft sprites **when no aircraft is reported** (the capability is missing), benches, seated or standing posture, apron, floors, idle sway |

A visual that fits none of the three is not drawn.

### 5.3 Animation Rules at `80x`

At `80x`, check-in takes `3.75 s` of real time, passport `2.25 s`, security `0.25 s` and boarding `0.125 s` (`8` passengers per second per gate, up to `32` per second across the four gates). One `60 fps` frame is `16.7 ms`, which is `1.33` simulated seconds.

1. **Logical state is authoritative every frame**, taken straight from the model.
2. **Slot easing (`140 ms`, ease-out)** when a passenger moves up the queue, long enough for two gait frames (rule 11). **Animate only single steps:** for every state variable that animates, the front end compares the value last drawn with the current one, and animates only if the change is at most that variable's *maximum animated step* (default `1`); a larger change snaps. Sizes: a passenger's location is the number of hops in the stage graph (outside is the stage before the first and after the last, a send-back counts as `1`, a skipped stage as `2`); a queue position is the change of the derived position; a flight state is the steps along its sequence; counters do not animate. The comparison is per passenger and per variable, between frames, not per packet, so a snapshot that joins a run in progress snaps everyone (a jump of several hops), a passenger arriving at the door still walks in (outside to check-in is one hop), and a frame stall or a lost packet snaps instead of replaying stale motion. The step table lives in the front end's animation module, not in the protocol.
3. **Entry walk (`<= 250 ms`)** from the lane entrance to the tail slot (4.5).
4. **Exit ghosts (`180 ms`)**: a passenger who leaves a lane after service walks up `16 px` (one tile, back-facing, with the gait) with a green check while fading, without holding the logical slot. At the peak rate (`48` ghosts per second across boarding and security) about `9` are alive at once, so `MAX_GHOSTS = 128` is ample.
5. **Flow chevrons** on the concourses (4.3), driven by measured throughput.
6. **Missed passengers.** On becoming missed a passenger flashes red for `600 ms`, and from then on keeps the **persistent** grey tag and red `!` mark (3.3) for as long as they are visible. What happens to a missed passenger (kept in the shared lines until the exit of security, then sent back, and the turned-away check-in leftovers) is a back-end decision still open on `iteration-1`. This plan only requires that the model exposes a missed flag and the stage the passenger is in, and the visuals follow from that.
7. **Service progress.** The service time of each passenger is drawn from an exponential distribution, so progress cannot be shown honestly unless the back end reports the drawn duration. **The protocol does not carry it, so the bar shows an indeterminate busy pulse, never a fake fill** (a later protocol that adds the duration would allow true progress). Boarding takes `125 ms`, so there the bar is replaced by a scan flash.
8. **Health states.** If the model reports `CLOCK_STALLED` (amber) or `BACKEND_LOST` (red) the top bar pill changes and a status chip appears without clearing the last known scene.
9. **Flashing** never exceeds `1 Hz`, well under the `3 Hz` limit that accessibility guidelines set for flashing content.
10. **Time base.** The simulated tick shown on screen is extrapolated from the last heartbeat and the reported speed; the model must therefore carry the speed.

11. **Walking legs (minimal gait).** While a passenger is moving (a slot easing, an entry walk or an exit walk), the legs alternate between the two step frames every `70 ms`, and return to the standing frame when the move ends. The step phase is offset by `passenger_id`, so passengers do not step in unison. A lifted leg is two rows shorter and lighter shoes make it visible.
    - **Facing.** Moving up (toward the servers, or away on exit) shows the back-facing frames; moving down shows the front-facing frames; standing passengers face the viewer. Horizontal moves use the front frames.
    - **Minimum motion.** Two step frames take `140 ms`, which is why the slot easing is `140 ms` and not the earlier `100 ms`. At boarding a slot opens every `125 ms`, shorter than the easing, so the queue stays in continuous motion, which is the honest look for `8` passengers per second.
    - **Where the legs can be seen.** The legs are the lower rows of the sprite (`12..15`). At the `11 px` queue pitch the passenger behind covers them, so the gait is visible only while the pitch is at least `14 px`: in lanes of up to `14` (check-in), `13` (passport) and `12` (security) passengers, for the last passenger of any queue, and on every entry and exit walk (free-standing). In denser queues and in the boarding serpentine the motion is carried by the back-facing frame and the easing instead. Raising the pitch during a move was considered and rejected, because it would make the queue jump.

12. **Aircraft motion.** An aircraft is reported in a **phase** (`APPROACH`, `LANDING`, `TAXI_IN`, `AT_STAND`, `PUSHBACK`, `TAXI_OUT`, `HOLD`, `TAKEOFF`), the tick at which it began (the tick of the packet that reported the change) and, if the back end ever sends it, a **planned duration** (the aircraft elements are not defined yet, see 6.3). The drawn position is `route(phase, (tick - start) / duration)`, clamped to the end of the phase, and the next phase event moves the aircraft on (an early event eases the sprite on in at most `300 ms`; a late one leaves it waiting at the end of its phase). At `80x` an illustrative landing roll of `60` simulated seconds lasts `0.75 s` real, a taxi `3.75 s`, a pushback `2.25 s`, a take-off roll `0.56 s` and an approach `7.5 s` (asserted to be at least `20` frames so the motion reads). **Without a planned duration** (capability `AIRCRAFT` but not `AIRCRAFT_TIMING`) the aircraft is drawn in **stepped mode**: it hops between the fixed positions of each phase (stand, taxilane, connector, runway) with a `300 ms` ease on each event, and does not pretend to move between them. The runway square is filled exactly while a `LANDING` or `TAKEOFF` aircraft is reported.
13. **Arrivals motion.** Arriving passengers use the same rules as departures, mirrored: they appear at the door of their flight and walk to the tail of their lane (`<= 250 ms`, rule 3), ease down the lane (rule 2, `140 ms`), and leave through the booth bottom and the curb door as a ghost (rule 4) that walks **down** `16 px`, front-facing, while fading. Deplaning is a stream of spawn events at the door, never a bar that fills.

---

## 6. C11 Architecture and Module Plan

### 6.1 Directory Layout

```text
src/
└── frontend/
    ├── main.c              # Main thread entry point, window lifecycle, 60 FPS loop
    ├── gfx_backend.h       # Thin pointer-based rendering and input abstraction (STYLES-clean)
    ├── gfx_raylib.c        # Raylib 6.2 implementation (ONLY file including <raylib.h>)
    ├── gui_palette.h       # Shared palette as 0xRRGGBB
    ├── gui_assets.h/.c     # Texture, atlas and font loading and manifest validation (startup only)
    ├── gui_model_view.h    # Read-only snapshot types and gui_model_read_snapshot() contract
    ├── gui_app.h/.c        # Top-level UI state (active view, selection, hover, banners)
    ├── gui_layout.h/.c     # Pure coordinate math, queue slots, serpentine path, hit-testing
    ├── gui_anim.h/.c       # Static pools for per-passenger easing, ghosts, entry walks
    ├── gui_hud.h/.c        # Top bar, flight cards, bottom strip, banner queue
    └── gui_views.h/.c      # Global map and four interior views
assets/
├── ASSETS.md               # Author, source URL, licence, version, audit result per asset
├── fonts/                  # Pre-baked 6x8 bitmap font PNG
└── sprites/                # Packed 16x16 world, character, aircraft and UI 9-slice sheets
tests/
└── gui/
    ├── test_gui_layout.c   # Capacity table, slot coordinates, hit-testing, window mapping
    ├── test_gui_anim.c     # Pool bounds, easing, entry walk, ghost expiry, size rule and snapping
    ├── test_gui_hud.c      # Countdown rounding, bar segments, banner FIFO, card stats
    └── test_gui_golden.c   # Every view rendered on the Memory platform, compared with goldens
```

### 6.2 Boundary with the Excluded Communication Layer

Each frame on the main thread begins with a single lock-copy-unlock call into the model layer:

```c
// Declared in gui_model_view.h; implemented by the model/comm subsystem (out of scope here).
bool gui_model_read_snapshot(gui_snapshot_t *out_snapshot);
```

"Snapshot" here means **the consistent copy the render loop takes of the model each frame, plus the events accumulated since the previous read**. It is not the protocol's snapshot packet: the model is updated by update packets and replaced by snapshot packets (see [the broad plan](plan.md#6-back-end-contract)). `out_snapshot` points to a **file-scope `STATIC` struct** (respecting `-Wstack-usage=1024`) holding:

- the extrapolated simulation tick, the simulation speed (**estimated** by the front end from the ticks of the packets against its own clock, since the protocol does not carry it), and a connection and clock health enum (from the packets and the heartbeats);
- `4` flight records (run-unique ID, slot, departure tick, state, `N`, and the counts `checked_in`, `boarded`, `missed_checkin`, `missed_gate`);
- `12` check-in, `6` passport, `4` security and `4` boarding lane records, each with the **ordered list of queued passenger IDs** (queue order is arrival order into the lane, and the head is the passenger in service);
- `4` gate waiting area index lists (up to `60` each);
- a **single passenger table** of `240` entries (run-unique `u16` ID, flight ID or *unknown*, stage, lane, and the missed flag, which the front end sets itself: a removal from the boarding lane is a boarding, any other removal is a missed flight or a departure from the airport, judged from the last location and the flight's state).
- a ring of discrete events since the last read, **derived by the front end from the updates it applies** (a move is a stage exit plus an entry; the protocol has no event messages);
- when the capabilities of 6.3 are present (their elements are not defined on the wire yet): up to `4` arriving flight records, up to `8` aircraft records, the runway record, and the arrival lane records (`6` passport lanes), with the passenger table sized for departing **and** arriving passengers.

**One source of truth.** The lane records hold *indices into the passenger table*, and the table holds the attributes. The first draft repeated stage, lane and status in both places, which lets them disagree.

**The event ring only carries animation.** If the render loop falls behind and the ring overflows, events are dropped and animations are skipped. State is never lost, because it is read from the model.

**What the front end takes from the protocol** (settled, see [the broad plan](plan.md#6-back-end-contract)):

- **Run-unique IDs:** a `u16` passenger ID and a `u8` flight ID, so that the front end can track sprites over time.
- **Maxima from a shared header** (`src/gui_protocol.h` and the back end's own constants), not hard-coded literals: lanes per stage, flights, `N` maximum. The layouts above are hand-fitted to `12 / 6 / 4 / 4` lanes and `4` flights, so a `_Static_assert` ties them to the shared constants and unused lanes are drawn inactive.
- **A moved passenger arrives instantly;** the front end animates the walk with its own times (the back end subtracts the walk time from the service time), and measures the animation step against the stage the passenger is walking toward (5.3, rule 2).
- **Stage parameters and service durations are not needed.** No visual requires the mean service times, so the front end does not duplicate them.
- **Unknown flight:** a passenger first seen in a snapshot gets its flight from the check-in group or the gate it stands in, and otherwise wears the reserved ninth tag pattern (3.2).

### 6.3 Plane Traffic and Arrivals: What the Back End Would Report

Iteration 1 models neither (it covers departing passengers only, with mocked departure times). The GUI is developed independently of that, so the front end is written against a **contract that the future model satisfies**, and the contract is *proposed* (it goes into [the broad plan](plan.md#6-back-end-contract) as an addition, and the back end team confirms or changes it).

**Capabilities.** There is no hello, so the bit mask is a state variable carried in snapshots (its element is not defined yet, like every aircraft and arrival element); until it is received every bit counts as clear. The front end draws only what a set bit permits:

| Bit | Meaning | Without it |
| --- | --- | --- |
| `AIRCRAFT` | The back end reports aircraft records and the runway record | Stands show scenery planes, tab `6` is disabled, the apron pills are hidden |
| `AIRCRAFT_TIMING` | Aircraft phase records carry a planned duration | Aircraft are drawn in stepped mode (5.3, rule 12) |
| `ARRIVALS` | Arriving flights and arrival lane records are reported | Tab `7` is disabled, the arrivals strip and the top-bar arrivals counters are hidden |

**Aircraft (proposal, not on the wire yet).** Following the passenger protocol, an aircraft is reported by its **location** and not by a record of phases and durations: `APPROACH`, `LANDING_ROLL`, `TAXI_IN`, `STAND`, `PUSHBACK`, `TAXI_OUT`, `HOLD`, `TAKEOFF_ROLL` and `GONE`, plus the stand when at a stand. An aircraft is one-to-one with its flight (its ID is the flight ID, no rotation), so it needs no creation element. The runway occupant is the aircraft in `LANDING_ROLL` or `TAKEOFF_ROLL`, and the approach and holding strips are the aircraft in `APPROACH` and `HOLD` in the order they entered, so no runway record is needed. A planned duration is dropped unless the back end can supply it; without it the aircraft is drawn in stepped mode (5.3, rule 12). The model itself is not designed yet: whether the taxilane is a shared resource, the runway ordering policy and the timing parameters are still to be decided.

**Arrival lane records** use the same layout as departure lane records, plus a `direction` field (departing or arriving), so the views are data-driven: lanes come from the stream (bounded by a shared maximum, `6` here) and unused lanes are drawn inactive. **Arriving flight records** mirror departing ones: ID, slot (`4..7`), scheduled arrival tick, state (`INBOUND`, `LANDING`, `LANDED`, `DEPLANE`, `DONE`), `N`, and counts `deplaned`, `in_passport`, `exited`. **Arriving passengers** are table entries with a direction flag and the stages `DEPLANE`, `PASSPORT`, `EXIT`.

**Decisions this leaves to the back end** (the front end works with either answer): whether arriving passengers share the six departure passport booths or have their own lanes (if shared, the passport view also draws arriving passengers walking down, with the left-hand tag, and the arrivals view drops the passport zone); and whether an airframe that arrives is the one that departs (a *rotation*, in which case the aircraft record links the two flights and the stand state word shows `STAND` between them). Baggage is settled: none is modelled, for departing or arriving passengers. The suitcases and backpacks on passenger sprites and the check-in conveyor are scenery and identity cues, not state, and nothing is counted or shown moving through them.

**Developing without the back end.** The front end gets a **synthetic feed**: a small test program that emits the proposed aircraft and arrival elements (defined by the feed alone, since the protocol does not have them yet) for a scripted scenario (arrivals, a taxi, a landing, a hold) over the real datagram socket, so views `6` and `7` can be built, tested and demonstrated before the model exists. While the synthetic feed is connected the top bar shows a **`SIM FEED`** pill instead of `LIVE`, so that scripted traffic is never mistaken for the real thing (the honesty pillar applies to the demo too).

### 6.4 Static Memory and `STYLES.md` Compliance

- All files under `src/frontend/` follow `.agents/STYLES.md` (C11, tabs, K&R braces, 100-column limit, `STATIC`, Doxygen on every function, British English comments, the adopted MISRA C:2012 subset).
- Animation pools are compile-time arrays (`MAX_PAX = 240`, `MAX_GHOSTS = 128`, `MAX_WALKERS = 64`, `MAX_BANNERS = 8`) with `_Static_assert` bounds. The worst-case concurrent entry walks (about `50` per second for `250 ms`) stay well under `64`.
- The GUI is its own executable target (name to be chosen, for example `airport_gui`), separate from the back-end executable. Only this target compiles `src/frontend/` and links Raylib; the back-end target neither links it nor depends on it.
- CMake guards the GUI executable behind `option(BUILD_GUI "Build the GUI front end" OFF)` (or a dedicated preset), so headless back-end unit tests and sanitizer runs stay fast and self-contained. The `gfx_soft` golden tests build without the option, because they need no graphics library.

---

## 7. Implementation Stages and Verification Plan

Aligned with [the broad GUI plan](plan.md#1-process), implementation proceeds in four incremental stages.

| Stage | Scope | Done criteria |
| --- | --- | --- |
| **1. Prototype** | `gfx_backend` over raylib, the `640 x 360` integer-scaled canvas, top bar and four flight cards, rectangle-drawn Global Map and check-in view wired to `gui_model_read_snapshot` | Window opens at `2x` (`1280 x 720`), scales crisply on resize, tabs `1`-`5` switch views, rectangles move accurately for one flight; the Memory platform produces PNGs that match the committed wireframe layout |
| **2. Vertical slice** | **Asset audit gate** (3.1) passed and `ASSETS.md` filled; `gui_assets`; custom check-in and aircraft sprites; Global Map, check-in hall, HUD and banners for one flight | Real `16 x 16` art with no blur, live countdown and progress bar, banners fire at `T-180` and `T-60`, font acceptance test passed, `test_gui_*` pass under `asan`, `tsan`, `valgrind` and `helgrind` |
| **3. Production** | Custom passport booth, security arch, gate furniture and all passenger variants; all four interior views, up to four flights (`240` passengers), hover and click inspector | All five views legible at `N = 60` with four flights, golden images committed for every view, flight highlight works across shared queues |
| **3b. Plane traffic and arrivals** | Synthetic feed (6.3); airfield and arrivals views, arrival cards, map strip and pills, `8` tag patterns; capability handling | Views `6` and `7` match the committed wireframes, capability bits switch every dependent element on and off, golden images for both views, the aircraft motion test of rule 12 (clamping, stepped mode) passes headless. Needs no back-end change |
| **4. Polish** | Tune easing and ghost timings at `80x`, the `H` overlay, `F11`, full `ASSETS.md` audit | Team playtest sign-off, golden images identical at `2x`, `3x` and `4x`, clean static-analysis and sanitizer pass on all non-Raylib modules |

---

## 8. Open Items from the Review

- **Asset contents are unverified** (3.1): characters, doors, vehicles, conveyors, numerals and the outline colour. This is the biggest risk to the "mostly public assets" plan, and the audit gate exists for it.
- **Font** (4.6): acceptance test pending.
- **Inter-stage transit** and the **send-back and turn-away visuals** wait for back-end decisions (see [the broad plan](plan.md#8-risks-and-open-items)). The flow chevrons and the persistent missed marker are written so that neither decision invalidates them.
- **Protocol:** the header and the passenger and flight elements are settled (plan.md, section 6). Not carried: the simulation speed (estimated by the front end), service durations (the front end animates with its own times), the capability bits, and every aircraft and arrival element. Shared maxima come from a header.
- **Aircraft** are scenery until the aircraft model exists (the `AIRCRAFT` capability, 6.3); the stand art is a placeholder with a fixed size.
- **Plane traffic and arrivals contract** (6.3) is a proposal. Open back-end questions: shared or separate passport booths, rotation of airframes, the runway policy (one shared runway is assumed) and the number of active arriving flights (`4` is assumed, to fit the livery slots `4..7`).
- **Downward-lane motion cue.** In a compressed arrivals lane a walking passenger shows the front frames, so the gait is the only cue and it is covered at the `11 px` pitch. If a playtest finds this unreadable, a one-pixel lean frame is the fallback.
- **Aircraft art** is a custom sprite group (3.3 group `1`): the Kenney packs are not expected to contain a top-down airliner, which the audit gate confirms.
- **Frame rate** target of `60 fps` is assumed, not measured.

## 9. Decisions Taken While Implementing (2026-12-06)

The implementation on the `gui` branch settled the open items below; the reasons are in
[`.agents/LOG_GUI.md`](../../.agents/LOG_GUI.md) and the protocol consequences in
[`protocol-gaps.md`](protocol-gaps.md).

- **Assets:** no public pack is used. Every sprite, tile and the 5x7 font are generated in code
  from the mock-up generator's pixel maps (`gui_draw.c`, `gui_font.c`; licence note in
  `assets/ASSETS.md`). The audit gate of 3.1 is therefore moot.
- **Stages on the wire:** `0` check-in, `1` passport, `2` security, `3` gate waiting area,
  `4` boarding (lane = gate), as assumed in `gui_store.h` (gap 1).
- **Flight states:** `SCHED`, `CHECKIN` (T-180..T-60), `GATE` (T-60..T-40, Slate pill),
  `BOARD` (T-40..T-15), `CLOSED`. Banners at T-180, T-75, T-60, T-40, T-25 and T-15.
- **Card counts:** `N:--` (N is not on the wire, gap 2); boarded and missed are counted by this
  front end (gap 3). A passenger is marked missed by the deadline rule of gap 4, sticky.
- **In service:** the head of a lane while its stage is open (gap 5).
- **Link:** `LOST` before the first packet; `STALLED` when the tick has not changed for 300 ms;
  `LOST` 300 ms after the last packet. The displayed tick is extrapolated at most 100 ms past
  the last tick change while live, and freezes at the last received tick otherwise.
- **Animation:** per-variable hop rule (animate one hop, snap beyond); walk time
  clamp(4 ms/px, 140..250 ms); exit ghosts only from a lane head; a passenger first learnt from
  a snapshot snaps; a view switch snaps everyone. Cosmetic cycles key off the displayed tick.
- **Synthetic feed:** `sim_feed` sends from a socket bound to the front end's path plus
  `.simfeed`, which the front end shows as `SIM FEED`. Unlike 6.3, the pill keeps showing the
  link state (`LIVE`, `STALLED`, `LOST`, which matter for the feed too) and the `SIM FEED` tag
  takes the place of the speed tag under the clock (the feed does not run at `80x`). The same
  scenario runs in-process with
  `airport_gui --scene` for deterministic golden images.
- **Font** (4.6) is the mock-up's 5x7 bitmap font, accepted by pixel comparison with the mock-ups.
- **Countdown labels** name the deadline they count to: on a flight card, `OPENS` is check-in
  opening, `CHK` check-in closing and `GATE` gate closing; in a gate bay's header, `OPENS` is
  boarding opening (the bay is about boarding). Each is "event in so many minutes".
- **Controls:** `Esc` closes the help, then clears the selection (pin and highlight), then returns
  to the map; `Tab` clears the selection if there is one, else cycles views `1`-`5`.
- **Bottom strip** without hover or pin shows the latest banner text (`LAST: ...`).
- **Gate bays** show a parked aircraft nose whenever a flight holds the gate, like the map's
  stands (scenery; no aircraft state is claimed).
