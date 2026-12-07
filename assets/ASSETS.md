# Assets

The front end uses no third-party art. Every sprite, floor, surface and the font are generated in
code from the rules of [the front-end plan](../docs/gui/frontend-plan.md) (sections 3.2, 3.3 and
4.6) and from the executable mock-up `.agents/tools/gui_mockup.py`. The plan allows "CC0 or
generated" art; generated art was chosen, so there are no image or font files to license.

| Asset group | Source | Author | Licence | Modified |
| --- | --- | --- | --- | --- |
| Font (5 x 7 glyphs in a 6 x 8 cell, 46 glyphs) | generated in code (`src/frontend/gui_font.c`), from `.agents/tools/gui_mockup.py` (`_G`) | project | same as the project (no third-party licence) | n/a |
| Passenger parts (head, hair, face, top, accessories, legs, suitcase; gait, back, sway, flash, ghost) | generated in code (`src/frontend/gui_draw.c`), from `.agents/tools/gui_mockup.py` (`Canvas.passenger`, `variant`) | project | same as the project (no third-party licence) | n/a |
| Flight tags (9 patterns), enlarged tags, pills, boxes, selection | generated in code (`src/frontend/gui_draw.c`), from `.agents/tools/gui_mockup.py` (`PATTERNS`, `Canvas.tag`, `bigtag`, `pill`) | project | same as the project (no third-party licence) | n/a |
| Floors (warm, cool, dusk) | generated in code (`src/frontend/gui_draw.c`), from `.agents/tools/gui_mockup.py` (`FLOORS`, `floor`) | project | same as the project (no third-party licence) | n/a |
| Asphalt | generated in code (`src/frontend/gui_draw.c`), from `.agents/tools/gui_mockup.py` (`SURF`, `surface`) | project | same as the project (no third-party licence) | n/a |
| Furniture (desk and conveyor, booth, X-ray, arch, tray table, podium and agent, jetway, LED, service bar, check, chevron) | generated in code (`src/frontend/gui_draw.c`), from `.agents/tools/gui_mockup.py` (`view_checkin`, `view_passport`, `view_security`, `view_gate`, `view_map`) | project | same as the project (no third-party licence) | n/a |
| Aircraft (48 x 32 top-down with livery tail, gate-window nose) | generated in code (`src/frontend/gui_draw.c`), from `.agents/tools/gui_mockup.py` (`aircraft_image`) | project | same as the project (no third-party licence) | n/a |

## Asset audit gate (plan 3.1)

The Kenney packs listed in plan 3.1 (Tiny City, Tiny Factory, Tiny Town, Tiny Ski, UI Pack - Pixel
Adventure, Cursor Pixel Pack, Kenney Fonts) were **not used**. No external asset is referenced by
the code, so the audit gate is closed with no external assets to audit. The font acceptance test of
plan 4.6 is settled by the custom `5 x 7` sheet (the mock-up's glyphs), checked by
`tests/gui/test_gui_font.c`.

`tests/gui/gui_art_sheet.c` draws every asset group on one canvas; its output is the golden image
`tests/gui/golden/art_sheet.png`.
