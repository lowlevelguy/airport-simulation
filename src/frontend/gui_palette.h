#pragma once

// Shared palette (docs/gui/frontend-plan.md, section 3.2), as 0xRRGGBB. The pairs allowed for
// text are listed there; red is a fill, never a text colour.
#define GUI_OUTLINE			0x3f2631	// 1 px outline of sprites, furniture and frames
#define GUI_INK				0x2a3040	// HUD panels, letterbox; all text sits on Ink
#define GUI_TARMAC			0x373e4c
#define GUI_SLATE_D			0x3e4e6e
#define GUI_SLATE_M			0x5a6988
#define GUI_SLATE_L			0x8b9bb4
#define GUI_CONCRETE		0xc0cbdc
#define GUI_CREAM			0xe9d4d0	// primary text
#define GUI_TAN_D			0x97695a
#define GUI_TAN_M			0xbd6c4a
#define GUI_TAN_L			0xeaa56c	// the single skin colour
#define GUI_OK				0x84c669	// open or serving
#define GUI_WARN			0xfdbe53	// time pressure only
#define GUI_ALERT			0xc34b35	// missed or at risk: sprites, bars, marks
#define GUI_ALERT_FILL		0xa63a2a	// alert pill fill (Cream text on it)
#define GUI_CORRIDOR		0x4a4f5c	// concourses and the curb road on the map

// Flight livery, colour = slot mod 4; the tag pattern, not the colour, identifies the flight
#define GUI_LIVERY_0		0x4477aa	// A blue
#define GUI_LIVERY_1		0x882255	// B wine
#define GUI_LIVERY_2		0xf4f1ea	// C ivory
#define GUI_LIVERY_3		0xb9a2e8	// D lilac
