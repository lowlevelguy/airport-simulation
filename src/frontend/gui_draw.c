/* Includes ------------------------------------------------------------------*/
#include <stddef.h>

#include "gfx_backend.h"
#include "gui_font.h"
#include "gui_layout.h"
#include "gui_palette.h"
#include "gui_store.h"
#include "gui_draw.h"


/* Macros --------------------------------------------------------------------*/
#ifndef BUILD_TESTING
#define STATIC static
#else
#define STATIC
#endif

#define DRAW_OPAQUE				255u
#define DRAW_PATTERNS			9		// 8 flight patterns and the unknown flight's bottom bar
#define DRAW_PATTERN_UNKNOWN	8

#define DRAW_PLANE_W			48
#define DRAW_PLANE_H			32
#define DRAW_CHECK_H			7

// Asphalt of SURF in the mock-up: base, light grain, dark grain, and the map's seed
#define DRAW_ASPHALT_BASE		0x373e4cu
#define DRAW_ASPHALT_LIGHT		0x3d4554u
#define DRAW_ASPHALT_DARK		0x323845u
#define DRAW_ASPHALT_SEED		9u

// Passenger colours outside the shared palette (PACK and SHOE of the mock-up)
#define DRAW_PACK				0x8b5a2bu
#define DRAW_SHOE				GUI_SLATE_L

_Static_assert(GUI_SLOT_UNKNOWN == (unsigned)DRAW_PATTERN_UNKNOWN, "unknown flight: pattern 8");


/* Types ---------------------------------------------------------------------*/
/** Appearance of a passenger, sliced from the hash of its ID (variant() of the mock-up). */
typedef struct {
	uint32_t hstyle;			// 0 short, 1 long, 2 cap, 3 ponytail
	uint32_t hcol;				// index into draw_hairs
	uint32_t top;				// index into draw_tops
	uint32_t tstyle;			// 0 plain, 1 stripe, 2 open collar
	uint32_t pants;				// index into draw_pants
	uint32_t acc;				// 0 none, 1 backpack, 2 glasses, 3 scarf
	bool suitcase;
	bool beard;
} draw_variant_t;

/** The five tones of a floor. */
typedef struct {
	uint32_t base;
	uint32_t alt;				// checker
	uint32_t grout;
	uint32_t light;				// flecks
	uint32_t dark;
} draw_floor_t;


/* Private variables ---------------------------------------------------------*/
// Character sub-palette (frontend-plan.md 3.2), as HAIRS, TOPS and PANTS of the mock-up
STATIC const uint32_t draw_hairs[5] = {0x2a1c24u, 0x8b5a2bu, 0xd8b878u, 0xc0cbdcu, 0x5a3a2au};
STATIC const uint32_t draw_tops[6] = {GUI_SLATE_M, GUI_SLATE_L, GUI_CONCRETE, GUI_CREAM, 0x6b5b4au,
	0x4a4f5cu};
STATIC const uint32_t draw_pants[3] = {GUI_SLATE_D, GUI_TAN_D, 0x4a4f5cu};

STATIC const uint32_t draw_livery[4] = {GUI_LIVERY_0, GUI_LIVERY_1, GUI_LIVERY_2, GUI_LIVERY_3};

// 4 x 4 tag patterns (PATTERNS of the mock-up): bit (4 * row + column) is set where it is drawn
STATIC const uint16_t draw_patterns[DRAW_PATTERNS] = {
	0xFFFFu,	// 0 solid
	0xF99Fu,	// 1 ring
	0xA5A5u,	// 2 checker
	0x00FFu,	// 3 top bar
	0x3333u,	// 4 left bar
	0x6FF6u,	// 5 cross
	0x6C93u,	// 6 diagonals
	0x9669u,	// 7 X
	0xFF00u,	// 8 bottom bar: unknown flight
};

// FLOORS of the mock-up, in gui_floor_e order
STATIC const draw_floor_t draw_floors[3] = {
	{0x7a6563u, 0x826d6au, 0x6c5a5au, 0x8d7875u, 0x665353u},	// warm
	{0x56647fu, 0x5d6b87u, 0x4c5972u, 0x697894u, 0x48546bu},	// cool
	{0x4a5670u, 0x505c77u, 0x424d65u, 0x5c6a85u, 0x3d475du},	// dusk
};

/*
 * Pixel maps: '.' transparent, 'o' Outline, 'c' Concrete, 'l' Slate Light, 'd' Slate Dark,
 * 'g' green, 'L' livery, 't' tag background (Outline, the pattern is drawn over it).
 */
// aircraft_image() of the mock-up, facing east, with the livery on the tailplane and wingtips
STATIC const char* const draw_plane_map[DRAW_PLANE_H] = {
	"................................................",
	"...................ooooooo......................",
	"...................LLLLLLco.....................",
	"...................LLLLLLcco....................",
	".....................occcccco...................",
	"......................ocoooooo..................",
	".......................oolllloo.................",
	"...oooo................oooooooo.................",
	"....oLLo................occcccco................",
	".....oLLo................occcccco...............",
	"......oLLoo...............occcccco..............",
	".......oLLLo..............occccccco.............",
	"...oooooooooooooooooooooooooooooooooooooooo.....",
	"...occccccoooooocccccccccccccccccccccccccccoo...",
	"...occccccottttoccccccccccccccccccccccccccdddoo.",
	"...occccccottttoccccccccccccccccccccccccccdddcco",
	"...occccccottttoccccccccccccccccccccccccccdddcco",
	"...occccccottttoccccccccccccccccccccccccccdddoo.",
	"...occccccoooooocccccccccccccccccccccccccccoo...",
	"...oooooooooooooooooooooooooooooooooooooooo.....",
	".......oLLLo..............occccccco.............",
	"......oLLoo...............occcccco..............",
	".....oLLo................occcccco...............",
	"....oLLo................occcccco................",
	"...oooo................oooooooo.................",
	".......................oolllloo.................",
	"......................ocoooooo..................",
	".....................occcccco...................",
	"...................LLLLLLcco....................",
	"...................LLLLLLco.....................",
	"...................ooooooo......................",
	"................................................",
};

// Green check over an exit ghost, with its Outline
STATIC const char* const draw_check_map[DRAW_CHECK_H] = {
	".....ooo",
	"....oogo",
	"oooooggo",
	"ogooggoo",
	"oggggoo.",
	"ooggoo..",
	".oooo...",
};

// Profile of the aircraft nose seen through the gate window: first column of each fuselage row
STATIC const int32_t draw_nose_start[20] = {
	14, 10, 7, 5, 4, 3, 2, 1, 1, 0, 0, 0, 0, 0, 1, 1, 2, 3, 5, 8,
};


/* Private functions ---------------------------------------------------------*/
/**
 * @brief Fills a rectangle, opaque or blended.
 *
 * @param x: left edge
 * @param y: top edge
 * @param w: width (nothing is drawn when not positive)
 * @param h: height (nothing is drawn when not positive)
 * @param colour: 0xRRGGBB
 * @param alpha: opacity, DRAW_OPAQUE for an opaque fill
 */
STATIC void draw_fill(int32_t x, int32_t y, int32_t w, int32_t h, uint32_t colour, uint8_t alpha) {
	if ((w <= 0) || (h <= 0)) {
		return;
	}
	if (alpha == DRAW_OPAQUE) {
		gfx_rect(x, y, w, h, colour);
	} else {
		gfx_rect_alpha(x, y, w, h, colour, alpha);
	}
}

/**
 * @brief Fills a rectangle with a 1 px Outline border (Canvas.rect with an outline).
 *
 * @param x: left edge
 * @param y: top edge
 * @param w: width
 * @param h: height
 * @param fill: interior colour
 */
STATIC void draw_box(int32_t x, int32_t y, int32_t w, int32_t h, uint32_t fill) {
	draw_fill(x, y, w, h, GUI_OUTLINE, DRAW_OPAQUE);
	draw_fill(x + 1, y + 1, w - 2, h - 2, fill, DRAW_OPAQUE);
}

/**
 * @brief Lightens or darkens a colour channel by channel (shade() of the mock-up).
 *
 * @param rgb: 0xRRGGBB
 * @param delta: amount added to each channel, clamped to 0..255
 *
 * @return the shaded colour
 */
STATIC uint32_t draw_shade(uint32_t rgb, int32_t delta) {
	uint32_t out = 0u;

	for (uint32_t shift = 0u; shift <= 16u; shift += 8u) {
		int32_t c = (int32_t)((rgb >> shift) & 0xFFu) + delta;
		if (c < 0) {
			c = 0;
		}
		if (c > 255) {
			c = 255;
		}
		out |= (uint32_t)c << shift;
	}

	return out;
}

/**
 * @brief Colour of a pixel-map character.
 *
 * @param c: the character (see the pixel maps)
 * @param livery: colour of 'L'
 *
 * @return 0xRRGGBB
 */
STATIC uint32_t draw_map_colour(char c, uint32_t livery) {
	uint32_t colour = GUI_OUTLINE;

	switch (c) {
	case 'c':
		colour = GUI_CONCRETE;
		break;
	case 'l':
		colour = GUI_SLATE_L;
		break;
	case 'd':
		colour = GUI_SLATE_D;
		break;
	case 'g':
		colour = GUI_OK;
		break;
	case 'L':
		colour = livery;
		break;
	default:
		colour = GUI_OUTLINE;	// 'o' and the tag background 't'
		break;
	}

	return colour;
}

/**
 * @brief Draws a pixel map, one rectangle per run of equal characters.
 *
 * @param x: left edge
 * @param y: top edge
 * @param rows: the rows of the map
 * @param h: number of rows
 * @param livery: colour of 'L'
 * @param alpha: opacity
 */
STATIC void draw_map(int32_t x, int32_t y, const char* const* rows, int32_t h, uint32_t livery,
	uint8_t alpha) {
	for (int32_t r = 0; r < h; r++) {
		const char* row = rows[r];
		int32_t i = 0;
		while (row[i] != '\0') {
			char c = row[i];
			int32_t run = 1;
			while (row[i + run] == c) {
				run++;
			}
			if (c != '.') {
				draw_fill(x + i, y + r, run, 1, draw_map_colour(c, livery), alpha);
			}
			i += run;
		}
	}
}

/**
 * @brief Pattern index of a tag slot.
 *
 * @param slot: 0..7, or GUI_SLOT_UNKNOWN (any larger value is treated as unknown)
 *
 * @return index into draw_patterns
 */
STATIC int32_t draw_pattern_index(uint8_t slot) {
	if (slot >= (uint8_t)DRAW_PATTERN_UNKNOWN) {
		return DRAW_PATTERN_UNKNOWN;
	}

	return (int32_t)slot;
}

/**
 * @brief Draws the 4 x 4 pattern of a slot, scaled, one rectangle per run of a row.
 *
 * @param x: left edge of the pattern
 * @param y: top edge
 * @param slot: tag slot
 * @param scale: pixels per pattern cell
 * @param colour: pattern colour
 * @param alpha: opacity
 */
STATIC void draw_pattern(int32_t x, int32_t y, uint8_t slot, int32_t scale, uint32_t colour,
	uint8_t alpha) {
	uint32_t bits = draw_patterns[draw_pattern_index(slot)];

	for (uint32_t j = 0u; j < 4u; j++) {
		uint32_t i = 0u;
		while (i < 4u) {
			if (((bits >> ((4u * j) + i)) & 1u) == 0u) {
				i++;
				continue;
			}
			uint32_t run = 1u;
			while (((i + run) < 4u) && (((bits >> ((4u * j) + i + run)) & 1u) != 0u)) {
				run++;
			}
			draw_fill(x + ((int32_t)i * scale), y + ((int32_t)j * scale), (int32_t)run * scale,
				scale, colour, alpha);
			i += run;
		}
	}
}

/**
 * @brief Draws a 6 x 6 flight tag (Canvas.tag of the mock-up), at any opacity.
 *
 * @param x: left edge
 * @param y: top edge
 * @param slot: tag slot
 * @param grey: pattern in Slate Light (missed)
 * @param alpha: opacity
 */
STATIC void draw_tag(int32_t x, int32_t y, uint8_t slot, bool grey, uint8_t alpha) {
	uint32_t colour = (grey == true) ? GUI_SLATE_L : gui_livery(slot);

	draw_fill(x, y, 6, 6, GUI_OUTLINE, alpha);
	draw_pattern(x + 1, y + 1, slot, 1, colour, alpha);
}

/**
 * @brief Appearance of a passenger from its ID: the 32-bit finaliser of variant() in the mock-up.
 *
 * @param pax_id: passenger ID
 * @param v: the appearance
 */
STATIC void draw_variant(uint16_t pax_id, draw_variant_t* v) {
	uint32_t h = (uint32_t)pax_id * 2654435761u;

	h ^= h >> 15;
	h *= 2246822519u;
	h ^= h >> 13;

	v->hstyle = (h >> 2) & 3u;
	v->hcol = ((h >> 4) & 0x3Fu) % 5u;
	v->top = ((h >> 10) & 0x3Fu) % 6u;
	v->tstyle = ((h >> 16) & 0x1Fu) % 3u;
	v->pants = ((h >> 21) & 0x1Fu) % 3u;
	v->acc = (h >> 26) & 3u;
	v->suitcase = (((h >> 28) & 3u) == 0u);
	v->beard = (((h >> 30) & 3u) == 0u);
}

/**
 * @brief Draws the head of a front-facing passenger: hair style, glasses or eyes, beard or mouth.
 *
 * @param x: left edge of the sprite
 * @param y: top edge
 * @param v: the appearance
 * @param top: colour of the top (the cap is a shade of it)
 * @param alpha: opacity
 */
STATIC void draw_face(int32_t x, int32_t y, const draw_variant_t* v, uint32_t top, uint8_t alpha) {
	uint32_t hair = draw_hairs[v->hcol];

	switch (v->hstyle) {
	case 0u:	// short hair
		draw_fill(x + 5, y + 1, 6, 2, hair, alpha);
		draw_fill(x + 5, y + 3, 1, 1, hair, alpha);
		draw_fill(x + 10, y + 3, 1, 1, hair, alpha);
		break;
	case 1u:	// long hair
		draw_fill(x + 5, y + 1, 6, 2, hair, alpha);
		draw_fill(x + 5, y + 3, 1, 4, hair, alpha);
		draw_fill(x + 10, y + 3, 1, 4, hair, alpha);
		break;
	case 2u:	// cap with brim
		draw_fill(x + 4, y + 1, 8, 2, draw_shade(top, -40), alpha);
		draw_fill(x + 4, y + 3, 8, 1, draw_shade(top, -70), alpha);
		break;
	default:	// ponytail
		draw_fill(x + 5, y + 1, 6, 2, hair, alpha);
		draw_fill(x + 12, y + 2, 1, 4, hair, alpha);
		break;
	}

	if (v->acc == 2u) {	// glasses: dark bar, light lenses
		draw_fill(x + 5, y + 4, 6, 1, GUI_OUTLINE, alpha);
		draw_fill(x + 6, y + 4, 1, 1, GUI_CREAM, alpha);
		draw_fill(x + 9, y + 4, 1, 1, GUI_CREAM, alpha);
	} else {	// eyes
		draw_fill(x + 6, y + 4, 1, 1, GUI_OUTLINE, alpha);
		draw_fill(x + 9, y + 4, 1, 1, GUI_OUTLINE, alpha);
	}

	if (v->beard == true) {	// covers the chin and the mouth
		draw_fill(x + 5, y + 6, 6, 1, hair, alpha);
		draw_fill(x + 5, y + 5, 1, 1, hair, alpha);
		draw_fill(x + 10, y + 5, 1, 1, hair, alpha);
	} else {	// mouth
		draw_fill(x + 7, y + 6, 2, 1, draw_shade(GUI_TAN_L, -45), alpha);
	}
}

/**
 * @brief Draws the back of a passenger's head.
 *
 * @param x: left edge of the sprite
 * @param y: top edge
 * @param v: the appearance
 * @param top: colour of the top (the cap is a shade of it)
 * @param alpha: opacity
 */
STATIC void draw_head_back(int32_t x, int32_t y, const draw_variant_t* v, uint32_t top,
	uint8_t alpha) {
	uint32_t hair = draw_hairs[v->hcol];

	draw_fill(x + 5, y + 1, 6, 5, hair, alpha);
	draw_fill(x + 6, y + 6, 4, 1, GUI_TAN_L, alpha);
	if (v->hstyle == 2u) {
		draw_fill(x + 4, y + 1, 8, 2, draw_shade(top, -40), alpha);
		draw_fill(x + 5, y + 3, 6, 1, draw_shade(top, -70), alpha);
	} else if (v->hstyle == 3u) {
		draw_fill(x + 7, y + 3, 2, 4, draw_shade(hair, -25), alpha);
	} else {
		// short and long hair look the same from behind
	}
}

/**
 * @brief Draws the legs, shoes and trousers of a passenger for a gait frame.
 *
 * @param x: left edge of the sprite
 * @param y: top edge
 * @param gait: 0 standing, 1 left step, 2 right step
 * @param pants: trouser colour
 * @param alpha: opacity
 */
STATIC void draw_legs(int32_t x, int32_t y, uint8_t gait, uint32_t pants, uint8_t alpha) {
	int32_t lx[2] = {4, 8};
	bool lift[2] = {false, false};

	if (gait == 1u) {	// left leg out and lifted, right planted
		lx[0] = 3;
		lx[1] = 9;
		lift[0] = true;
	} else if (gait == 2u) {	// right leg out and lifted, left planted
		lx[0] = 3;
		lx[1] = 9;
		lift[1] = true;
	} else {
		// legs together
	}

	for (int32_t k = 0; k < 2; k++) {	// a lifted leg is two rows shorter
		draw_fill(x + lx[k], y + 12, 4, (lift[k] == true) ? 2 : 4, GUI_OUTLINE, alpha);
		draw_fill(x + lx[k] + 1, y + 12, 2, (lift[k] == true) ? 1 : 2, pants, alpha);
		draw_fill(x + lx[k] + 1, y + ((lift[k] == true) ? 13 : 14), 2, 1, DRAW_SHOE, alpha);
	}
}

/**
 * @brief Draws the torso of a passenger: top, sleeves, hands, top style and accessories.
 *
 * @param x: left edge of the sprite
 * @param y: top edge
 * @param v: the appearance
 * @param look: frame (back, sway) and outline colour (flash)
 */
STATIC void draw_torso(int32_t x, int32_t y, const draw_variant_t* v, const gui_pax_look_t* look) {
	uint8_t a = look->alpha;
	uint32_t top = draw_tops[v->top];
	int32_t hands = ((look->sway == true) && (look->gait == 0u)) ? 10 : 11;

	draw_fill(x + 3, y + 7, 10, 6, (look->flash == true) ? GUI_ALERT : GUI_OUTLINE, a);
	draw_fill(x + 4, y + 8, 8, 4, top, a);
	draw_fill(x + 4, y + 8, 1, 4, draw_shade(top, -28), a);	// sleeves
	draw_fill(x + 11, y + 8, 1, 4, draw_shade(top, -28), a);
	draw_fill(x + 4, y + hands, 1, 1, GUI_TAN_L, a);	// hands
	draw_fill(x + 11, y + hands, 1, 1, GUI_TAN_L, a);

	if (v->tstyle == 1u) {	// horizontal stripe
		draw_fill(x + 5, y + 10, 6, 1, draw_shade(top, 38), a);
	} else if ((v->tstyle == 2u) && (look->back == false)) {	// open collar
		draw_fill(x + 7, y + 8, 2, 1, GUI_TAN_L, a);
		draw_fill(x + 6, y + 8, 1, 1, draw_shade(top, 38), a);
		draw_fill(x + 9, y + 8, 1, 1, draw_shade(top, 38), a);
	} else {
		// plain
	}

	if (v->acc == 1u) {
		if (look->back == true) {	// backpack seen from behind
			draw_fill(x + 5, y + 8, 6, 4, DRAW_PACK, a);
			draw_fill(x + 5, y + 8, 6, 1, draw_shade(DRAW_PACK, 30), a);
		} else {	// straps on the chest
			draw_fill(x + 5, y + 9, 1, 2, DRAW_PACK, a);
			draw_fill(x + 10, y + 9, 1, 2, DRAW_PACK, a);
		}
	}
	if (v->acc == 3u) {	// scarf
		draw_fill(x + 5, y + 7, 6, 1, GUI_TAN_M, a);
		if (look->back == false) {
			draw_fill(x + 5, y + 8, 1, 1, GUI_TAN_M, a);
		}
	}
}

/**
 * @brief Draws a small person (the boarding agent): head with dark hair, uniform torso.
 *
 * @param x: left edge of the 16 px wide figure
 * @param y: top edge
 */
STATIC void draw_agent(int32_t x, int32_t y) {
	draw_fill(x + 3, y + 7, 10, 6, GUI_OUTLINE, DRAW_OPAQUE);	// uniform
	draw_fill(x + 4, y + 8, 8, 4, GUI_SLATE_D, DRAW_OPAQUE);
	draw_fill(x + 7, y + 8, 2, 2, GUI_CREAM, DRAW_OPAQUE);	// shirt collar
	draw_fill(x + 4, y + 0, 8, 8, GUI_OUTLINE, DRAW_OPAQUE);	// head
	draw_fill(x + 5, y + 1, 6, 6, GUI_TAN_L, DRAW_OPAQUE);
	draw_fill(x + 5, y + 1, 6, 2, draw_hairs[0], DRAW_OPAQUE);
	draw_fill(x + 6, y + 4, 1, 1, GUI_OUTLINE, DRAW_OPAQUE);
	draw_fill(x + 9, y + 4, 1, 1, GUI_OUTLINE, DRAW_OPAQUE);
}


/* Public functions ----------------------------------------------------------*/
int32_t gui_draw_pill(int32_t x, int32_t y, const char* text, uint32_t fill, uint32_t fg) {
	int32_t w = gui_text_width(text) + 4;

	draw_box(x, y, w, 10, fill);
	gfx_text(x + 2, y + 1, text, fg);

	return w;
}

void gui_draw_box(int32_t x, int32_t y, int32_t w, int32_t h, uint32_t fill) {
	draw_box(x, y, w, h, fill);
}

void gui_draw_frame(int32_t x, int32_t y, int32_t w, int32_t h, uint32_t colour) {
	if ((w <= 0) || (h <= 0)) {
		return;
	}
	draw_fill(x, y, w, 1, colour, DRAW_OPAQUE);
	draw_fill(x, y + h - 1, w, 1, colour, DRAW_OPAQUE);
	draw_fill(x, y, 1, h, colour, DRAW_OPAQUE);
	draw_fill(x + w - 1, y, 1, h, colour, DRAW_OPAQUE);
}

void gui_draw_selection(int32_t x, int32_t y, int32_t w, int32_t h) {
	int32_t l = x - 2;			// bracket outer edges, 2 px outside the box
	int32_t t = y - 2;
	int32_t r = x + w;
	int32_t b = y + h;

	gui_draw_frame(x - 1, y - 1, w + 2, h + 2, GUI_CREAM);
	draw_fill(l, t, 4, 2, GUI_CREAM, DRAW_OPAQUE);	// top left
	draw_fill(l, t, 2, 4, GUI_CREAM, DRAW_OPAQUE);
	draw_fill(r - 2, t, 4, 2, GUI_CREAM, DRAW_OPAQUE);	// top right
	draw_fill(r, t, 2, 4, GUI_CREAM, DRAW_OPAQUE);
	draw_fill(l, b, 4, 2, GUI_CREAM, DRAW_OPAQUE);	// bottom left
	draw_fill(l, b - 2, 2, 4, GUI_CREAM, DRAW_OPAQUE);
	draw_fill(r - 2, b, 4, 2, GUI_CREAM, DRAW_OPAQUE);	// bottom right
	draw_fill(r, b - 2, 2, 4, GUI_CREAM, DRAW_OPAQUE);
}

void gui_draw_tag(int32_t x, int32_t y, uint8_t slot, bool grey) {
	draw_tag(x, y, slot, grey, DRAW_OPAQUE);
}

void gui_draw_bigtag(int32_t x, int32_t y, uint8_t slot, int32_t scale) {
	draw_fill(x, y, (4 * scale) + 2, (4 * scale) + 2, GUI_OUTLINE, DRAW_OPAQUE);
	draw_pattern(x + 1, y + 1, slot, scale, gui_livery(slot), DRAW_OPAQUE);
}

uint32_t gui_livery(uint8_t slot) {
	if (slot >= (uint8_t)DRAW_PATTERN_UNKNOWN) {
		return GUI_SLATE_L;
	}

	return draw_livery[slot & 3u];
}

void gui_draw_passenger(int32_t x, int32_t y, const gui_pax_look_t* look) {
	draw_variant_t v = {0};
	uint8_t a = look->alpha;

	draw_variant(look->pax_id, &v);
	uint32_t top = draw_tops[v.top];

	if ((v.acc == 1u) && (look->back == false)) {	// backpack behind the body
		draw_fill(x + 1, y + 8, 3, 5, GUI_OUTLINE, a);
		draw_fill(x + 2, y + 9, 2, 3, DRAW_PACK, a);
	}
	if (v.suitcase == true) {	// rolling suitcase (lower rows, may be hidden)
		draw_fill(x + 12, y + 11, 4, 5, GUI_OUTLINE, a);
		draw_fill(x + 13, y + 12, 2, 3, GUI_SLATE_L, a);
	}
	draw_legs(x, y, look->gait, draw_pants[v.pants], a);
	draw_torso(x, y, &v, look);

	draw_fill(x + 4, y, 8, 8, (look->flash == true) ? GUI_ALERT : GUI_OUTLINE, a);	// head
	draw_fill(x + 5, y + 1, 6, 6, GUI_TAN_L, a);
	if (look->back == true) {	// back of the head: no face details
		draw_head_back(x, y, &v, top, a);
	} else {
		draw_face(x, y, &v, top, a);
	}

	// A departing passenger wears the flight tag on the right shoulder
	draw_tag(x + 10, y + 5, look->slot, look->missed, a);
	if (look->missed == true) {	// persistent: red corner mark with a Cream "!", grey tag
		draw_fill(x, y, 3, 5, GUI_ALERT, a);
		draw_fill(x + 1, y, 1, 3, GUI_CREAM, a);
		draw_fill(x + 1, y + 4, 1, 1, GUI_CREAM, a);
	}
}

void gui_draw_floor(int32_t x, int32_t y, int32_t tiles_w, int32_t tiles_h, gui_floor_e kind) {
	const draw_floor_t* f = &draw_floors[0];
	int32_t tx0 = (x - GUI_VIEW_X) / GUI_TILE;	// tile coordinates in the viewport, for the hash
	int32_t ty0 = (y - GUI_VIEW_Y) / GUI_TILE;

	switch (kind) {
	case GUI_FLOOR_COOL:
		f = &draw_floors[1];
		break;
	case GUI_FLOOR_DUSK:
		f = &draw_floors[2];
		break;
	case GUI_FLOOR_WARM:
	default:
		f = &draw_floors[0];
		break;
	}

	for (int32_t j = 0; j < tiles_h; j++) {
		for (int32_t i = 0; i < tiles_w; i++) {
			int32_t x0 = x + (i * GUI_TILE);
			int32_t y0 = y + (j * GUI_TILE);
			uint32_t tx = (uint32_t)(tx0 + i);
			uint32_t ty = (uint32_t)(ty0 + j);

			gfx_rect(x0, y0, GUI_TILE, GUI_TILE, (((tx + ty) & 1u) == 0u) ? f->base : f->alt);
			gfx_rect(x0, y0 + GUI_TILE - 1, GUI_TILE, 1, f->grout);	// grout, bottom and right
			gfx_rect(x0 + GUI_TILE - 1, y0, 1, GUI_TILE, f->grout);

			uint32_t h = (tx * 73856093u) ^ (ty * 19349663u);
			for (int32_t n = 0; n < 3; n++) {
				h = ((h * 1103515245u) + 12345u) & 0x7FFFFFFFu;
				int32_t fx = 1 + (int32_t)((h >> 4) % 13u);
				int32_t fy = 1 + (int32_t)((h >> 12) % 13u);
				gfx_rect(x0 + fx, y0 + fy, 1, 1, (n < 2) ? f->light : f->dark);
			}
		}
	}
}

void gui_draw_asphalt(int32_t x, int32_t y, int32_t w, int32_t h) {
	const uint32_t seed = (DRAW_ASPHALT_SEED * 83492791u) & 0xFFFFu;

	draw_fill(x, y, w, h, DRAW_ASPHALT_BASE, DRAW_OPAQUE);

	// Only the grain pixels (about 18 %) are drawn, merged into runs of one colour
	for (int32_t j = 0; j < h; j++) {
		uint32_t row = ((uint32_t)(y + j) * 19349663u) ^ seed;
		int32_t run_x = 0;
		int32_t run_n = 0;
		uint32_t run_c = 0u;
		for (int32_t i = 0; i <= w; i++) {
			uint32_t c = 0u;
			if (i < w) {
				uint32_t hsh = (((uint32_t)(x + i) * 73856093u) ^ row) & 0xFFFFu;
				uint32_t r = ((hsh * 40503u) & 0xFFFFu) % 100u;
				if (r < 12u) {
					c = DRAW_ASPHALT_LIGHT;
				} else if (r < 18u) {
					c = DRAW_ASPHALT_DARK;
				} else {
					c = 0u;
				}
			}
			if ((run_n > 0) && (c == run_c)) {
				run_n++;
				continue;
			}
			if (run_n > 0) {
				gfx_rect(x + run_x, y + j, run_n, 1, run_c);
			}
			run_x = i;
			run_n = (c != 0u) ? 1 : 0;
			run_c = c;
		}
	}
}

void gui_draw_led(int32_t x, int32_t y, int32_t size, bool on) {
	if (size < 5) {	// map LED: filled green, or a hollow Slate Dark ring
		if (on == true) {
			draw_fill(x, y, size, size, GUI_OK, DRAW_OPAQUE);
		} else {
			gui_draw_frame(x, y, size, size, GUI_SLATE_D);
		}
		return;
	}

	if (on == true) {
		draw_box(x, y, size, size, GUI_OK);
		draw_fill(x + 1, y + 1, 1, 1, GUI_CREAM, DRAW_OPAQUE);	// glint, top left
	} else {	// hollow: Outline and a Slate Mid ring, the header shows through
		gui_draw_frame(x, y, size, size, GUI_OUTLINE);
		gui_draw_frame(x + 1, y + 1, size - 2, size - 2, GUI_SLATE_M);
	}
}

void gui_draw_service_bar(int32_t x, int32_t y, int32_t w, bool busy, float phase) {
	int32_t inner = w - 2;

	draw_fill(x, y, w, 2, GUI_OUTLINE, DRAW_OPAQUE);
	if ((busy == false) || (inner <= 0)) {
		return;
	}

	// A short block sweeping to and fro: it moves while busy and never fills up
	int32_t seg = (inner >= 9) ? (inner / 3) : 2;
	if (seg > inner) {
		seg = inner;
	}
	float p = phase;
	if ((p < 0.0f) || (p > 1.0f)) {
		p = 0.0f;
	}
	float tri = (p < 0.5f) ? (2.0f * p) : (2.0f - (2.0f * p));
	int32_t at = (int32_t)((tri * (float)(inner - seg)) + 0.5f);
	draw_fill(x + 1 + at, y, seg, 2, GUI_OK, DRAW_OPAQUE);
}

void gui_draw_check(int32_t x, int32_t y, uint8_t alpha) {
	draw_map(x, y, draw_check_map, DRAW_CHECK_H, GUI_OK, alpha);
}

void gui_draw_chevron(int32_t x, int32_t y, uint32_t colour) {
	gfx_text(x, y, ">", colour);
}

void gui_draw_desk(int32_t x, int32_t y) {
	// Desk: Tan top face (upper 6 px), darker front, lit left edge, a monitor on the top
	draw_box(x, y, 16, 16, GUI_TAN_D);
	draw_fill(x + 1, y + 1, 14, 5, GUI_TAN_M, DRAW_OPAQUE);
	draw_fill(x + 1, y + 6, 1, 9, GUI_TAN_M, DRAW_OPAQUE);
	draw_box(x + 9, y + 1, 5, 4, GUI_SLATE_D);
	draw_fill(x + 10, y + 2, 1, 1, GUI_SLATE_L, DRAW_OPAQUE);

	// Baggage conveyor: belt with rollers on the top face, steel front
	int32_t cx = x + GUI_TILE;
	draw_box(cx, y, 16, 16, GUI_SLATE_M);
	draw_fill(cx + 1, y + 1, 14, 5, GUI_SLATE_D, DRAW_OPAQUE);
	draw_fill(cx + 1, y + 1, 14, 1, GUI_SLATE_L, DRAW_OPAQUE);
	for (int32_t k = 3; k < 15; k += 3) {
		draw_fill(cx + k, y + 2, 1, 4, GUI_SLATE_M, DRAW_OPAQUE);
	}
	draw_fill(cx + 1, y + 6, 14, 1, GUI_OUTLINE, DRAW_OPAQUE);	// belt edge
	draw_fill(cx + 1, y + 14, 14, 1, GUI_SLATE_D, DRAW_OPAQUE);
}

void gui_draw_booth(int32_t x, int32_t y) {
	// Wooden body with a lighter top face
	draw_box(x, y, 32, 32, GUI_TAN_D);
	draw_fill(x + 1, y + 1, 30, 5, GUI_TAN_M, DRAW_OPAQUE);

	// Glass partition with the officer behind it, and two glints
	draw_box(x + 4, y + 3, 24, 12, GUI_CONCRETE);
	draw_fill(x + 12, y + 6, 8, 8, GUI_OUTLINE, DRAW_OPAQUE);
	draw_fill(x + 13, y + 7, 6, 6, GUI_TAN_L, DRAW_OPAQUE);
	draw_fill(x + 12, y + 6, 8, 3, GUI_SLATE_D, DRAW_OPAQUE);	// officer's cap
	draw_fill(x + 12, y + 9, 8, 1, GUI_OUTLINE, DRAW_OPAQUE);
	draw_fill(x + 14, y + 11, 1, 1, GUI_OUTLINE, DRAW_OPAQUE);
	draw_fill(x + 17, y + 11, 1, 1, GUI_OUTLINE, DRAW_OPAQUE);
	draw_fill(x + 6, y + 6, 1, 1, GUI_CREAM, DRAW_OPAQUE);
	draw_fill(x + 7, y + 5, 1, 1, GUI_CREAM, DRAW_OPAQUE);
	draw_fill(x + 24, y + 12, 1, 1, GUI_CREAM, DRAW_OPAQUE);
	draw_fill(x + 25, y + 11, 1, 1, GUI_CREAM, DRAW_OPAQUE);

	// Counter: wood top, slate trim, darker front (the service bar is drawn on it)
	draw_fill(x + 1, y + 16, 30, 4, GUI_TAN_M, DRAW_OPAQUE);
	draw_fill(x + 1, y + 20, 30, 1, GUI_SLATE_M, DRAW_OPAQUE);
	draw_fill(x + 1, y + 21, 30, 1, GUI_OUTLINE, DRAW_OPAQUE);
	draw_box(x + 24, y + 15, 5, 5, GUI_SLATE_D);	// 5 x 5 stamp
	draw_fill(x + 25, y + 16, 1, 1, GUI_CONCRETE, DRAW_OPAQUE);
	draw_fill(x + 1, y + 22, 1, 9, GUI_TAN_M, DRAW_OPAQUE);	// lit left edge
}

void gui_draw_xray(int32_t x, int32_t y) {
	// Housing: Slate Light top face, Slate Mid front
	draw_box(x, y, 32, 48, GUI_SLATE_M);
	draw_fill(x + 1, y + 1, 30, 13, GUI_SLATE_L, DRAW_OPAQUE);
	draw_fill(x + 1, y + 14, 30, 1, GUI_SLATE_D, DRAW_OPAQUE);
	draw_fill(x + 4, y + 4, 24, 1, GUI_SLATE_M, DRAW_OPAQUE);	// roof panel seams
	draw_fill(x + 4, y + 9, 24, 1, GUI_SLATE_M, DRAW_OPAQUE);

	// Tunnel mouth with the lead curtain, and the belt coming out of it
	draw_box(x + 6, y + 20, 20, 8, GUI_INK);
	for (int32_t k = 8; k < 25; k += 2) {
		draw_fill(x + k, y + 21, 1, 4, GUI_SLATE_D, DRAW_OPAQUE);
	}
	draw_fill(x + 6, y + 28, 20, 2, GUI_SLATE_D, DRAW_OPAQUE);

	// Operator screen and the plinth
	draw_box(x + 20, y + 33, 8, 6, GUI_SLATE_D);
	draw_fill(x + 22, y + 35, 4, 1, GUI_CONCRETE, DRAW_OPAQUE);
	draw_fill(x + 1, y + 44, 30, 3, GUI_SLATE_D, DRAW_OPAQUE);
}

void gui_draw_arch(int32_t x, int32_t y, bool on) {
	// Two posts and a lintel; the floor shows through the opening
	draw_box(x, y + 9, 4, 35, GUI_SLATE_D);
	draw_box(x + 10, y + 9, 4, 35, GUI_SLATE_D);
	draw_fill(x + 1, y + 10, 1, 33, GUI_SLATE_M, DRAW_OPAQUE);	// lit left faces
	draw_fill(x + 11, y + 10, 1, 33, GUI_SLATE_M, DRAW_OPAQUE);
	draw_box(x, y, 14, 10, GUI_SLATE_D);
	draw_fill(x + 1, y + 1, 12, 1, GUI_SLATE_M, DRAW_OPAQUE);
	draw_fill(x + 1, y + 9, 2, 1, GUI_SLATE_D, DRAW_OPAQUE);	// joints of lintel and posts
	draw_fill(x + 11, y + 9, 2, 1, GUI_SLATE_D, DRAW_OPAQUE);

	// Status lamp on the lintel: green when serving, unlit Slate otherwise
	draw_fill(x + 5, y + 2, 4, 3, (on == true) ? GUI_OK : GUI_SLATE_M, DRAW_OPAQUE);
}

void gui_draw_tray(int32_t x, int32_t y) {
	// Table: wood top face and front, two grey trays on it
	draw_box(x, y, 32, 16, GUI_TAN_D);
	draw_fill(x + 1, y + 1, 30, 9, GUI_TAN_M, DRAW_OPAQUE);
	draw_fill(x + 1, y + 10, 1, 5, GUI_TAN_M, DRAW_OPAQUE);
	for (int32_t k = 0; k < 2; k++) {
		int32_t tx = x + 3 + (k * 14);
		draw_box(tx, y + 2, 12, 7, GUI_SLATE_L);
		draw_fill(tx + 2, y + 4, 8, 3, GUI_SLATE_M, DRAW_OPAQUE);
	}
}

void gui_draw_podium(int32_t x, int32_t y, int32_t w, int32_t h) {
	// The agent stands behind the counter
	draw_agent(x + (w / 2) - 8, y);

	// Counter: wood top face, slate trim, darker front, a scanner on the top
	draw_box(x, y + 10, w, h - 10, GUI_TAN_D);
	draw_fill(x + 1, y + 11, w - 2, 5, GUI_TAN_M, DRAW_OPAQUE);
	draw_fill(x + 1, y + 16, w - 2, 1, GUI_SLATE_M, DRAW_OPAQUE);
	draw_fill(x + 1, y + 17, 1, h - 18, GUI_TAN_M, DRAW_OPAQUE);
	draw_box(x + w - 12, y + 11, 8, 4, GUI_SLATE_D);
	draw_fill(x + w - 11, y + 12, 2, 1, GUI_CONCRETE, DRAW_OPAQUE);
}

void gui_draw_jetway(int32_t x, int32_t y, int32_t w, int32_t h) {
	// Corrugated steel tube
	draw_box(x, y, w, h, GUI_SLATE_M);
	draw_fill(x + 1, y + 1, w - 2, 1, GUI_SLATE_L, DRAW_OPAQUE);
	draw_fill(x + 1, y + h - 2, w - 2, 1, GUI_SLATE_D, DRAW_OPAQUE);
	for (int32_t k = 3; k < (w - 5); k += 3) {
		draw_fill(x + k, y + 2, 1, h - 4, GUI_SLATE_D, DRAW_OPAQUE);
	}

	// Glass end collar at the aircraft side (right)
	draw_box(x + w - 4, y, 4, h, GUI_CONCRETE);
	draw_fill(x + w - 3, y + 1, 1, 1, GUI_CREAM, DRAW_OPAQUE);
}

void gui_draw_plane(int32_t x, int32_t y, uint8_t slot) {
	draw_map(x, y, draw_plane_map, DRAW_PLANE_H, gui_livery(slot), DRAW_OPAQUE);
	draw_pattern(x + 11, y + 14, slot, 1, gui_livery(slot), DRAW_OPAQUE);
}

void gui_draw_plane_nose(int32_t x, int32_t y, uint8_t slot) {
	const int32_t top = y + 6;		// fuselage rows 6..25; the right edge is cut by the window
	const int32_t rows = 20;

	// Silhouette in Outline, then the body inset by one pixel, belly in Slate Light
	for (int32_t r = 0; r < rows; r++) {
		draw_fill(x + draw_nose_start[r], top + r, 64 - draw_nose_start[r], 1, GUI_OUTLINE,
			DRAW_OPAQUE);
	}
	for (int32_t r = 1; r < (rows - 1); r++) {
		int32_t s = draw_nose_start[r];
		if (draw_nose_start[r - 1] > s) {
			s = draw_nose_start[r - 1];
		}
		if (draw_nose_start[r + 1] > s) {
			s = draw_nose_start[r + 1];
		}
		draw_fill(x + s + 1, top + r, 63 - s, 1, (r >= 15) ? GUI_SLATE_L : GUI_CONCRETE,
			DRAW_OPAQUE);
	}

	// Livery cheat line with its Outline, under the windows
	draw_fill(x + 4, top + 10, 60, 1, GUI_OUTLINE, DRAW_OPAQUE);
	draw_fill(x + 4, top + 11, 60, 2, gui_livery(slot), DRAW_OPAQUE);
	draw_fill(x + 4, top + 13, 60, 1, GUI_OUTLINE, DRAW_OPAQUE);

	// Cockpit windows and the cabin windows
	draw_fill(x + 9, top + 3, 5, 1, GUI_SLATE_D, DRAW_OPAQUE);
	draw_fill(x + 7, top + 4, 7, 2, GUI_SLATE_D, DRAW_OPAQUE);
	draw_fill(x + 11, top + 3, 1, 3, GUI_CONCRETE, DRAW_OPAQUE);	// window post
	for (int32_t k = 28; k < 63; k += 4) {
		draw_fill(x + k, top + 6, 2, 2, GUI_SLATE_D, DRAW_OPAQUE);
	}

	// Front door, where the jetway docks
	gui_draw_frame(x + 18, top + 3, 7, 13, GUI_OUTLINE);
	draw_fill(x + 19, top + 4, 5, 11, GUI_CONCRETE, DRAW_OPAQUE);
	draw_fill(x + 22, top + 9, 1, 1, GUI_SLATE_D, DRAW_OPAQUE);

	// Nose gear
	draw_fill(x + 12, top + 20, 2, 3, GUI_SLATE_D, DRAW_OPAQUE);
	draw_box(x + 10, top + 22, 6, 4, GUI_SLATE_D);
}
