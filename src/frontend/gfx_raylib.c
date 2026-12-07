/* Includes ------------------------------------------------------------------*/
#include <raylib.h>

#include "gfx_backend.h"
#include "gui_font.h"
#include "gui_layout.h"
#include "gui_palette.h"


/* Macros --------------------------------------------------------------------*/
// The font atlas holds the printable ASCII range, one 6 x 8 cell per character
#define MODULE_ATLAS_FIRST		32
#define MODULE_ATLAS_COUNT		95

#define MODULE_WINDOW_SCALE		2	// windowed size after leaving fullscreen


/* Private variables ---------------------------------------------------------*/
static Camera2D camera;			// integer zoom and centring of the canvas
static int32_t canvas_scale = 1;	// zoom of the current frame
static Texture2D font_atlas;		// white glyphs on transparent, built once in gfx_open()
static bool font_ready = false;

// raylib key of each gfx_key_e, in enum order
static const int32_t module_keys[GFX_KEY_COUNT] = {
	KEY_ONE, KEY_TWO, KEY_THREE, KEY_FOUR, KEY_FIVE, KEY_SIX, KEY_SEVEN,
	KEY_ESCAPE, KEY_TAB, KEY_F1, KEY_F2, KEY_F3, KEY_F4, KEY_F11, KEY_G, KEY_H,
};


/* Private functions ---------------------------------------------------------*/
/**
 * @brief Converts 0xRRGGBB to a raylib colour.
 *
 * @param rgb: colour as 0xRRGGBB
 * @param alpha: opacity
 *
 * @return the raylib colour
 */
static Color module_colour(uint32_t rgb, uint8_t alpha) {
	Color c = {(unsigned char)((rgb >> 16) & 0xFFu), (unsigned char)((rgb >> 8) & 0xFFu),
		(unsigned char)(rgb & 0xFFu), alpha};

	return c;
}

/**
 * @brief Draws one glyph as 1 px rectangles (fallback when the atlas texture is not available).
 *
 * @param x: left edge of the cell
 * @param y: top edge
 * @param c: the character
 * @param tint: colour
 */
static void module_glyph_rects(int32_t x, int32_t y, char c, Color tint) {
	const uint8_t* g = gui_font_glyph(c);

	for (int32_t r = 0; r < GUI_FONT_GLYPH_H; r++) {
		for (int32_t b = 0; b < GUI_FONT_GLYPH_W; b++) {
			if ((((uint32_t)g[r] >> (uint32_t)(GUI_FONT_GLYPH_W - 1 - b)) & 1u) != 0u) {
				DrawRectangle(x + b, y + r, 1, 1, tint);
			}
		}
	}
}

/**
 * @brief Builds the glyph atlas texture of gui_font.h: white pixels on transparent, sampled
 * with point filtering, so gfx_text() tints one texture rectangle per character.
 *
 * @return true when the texture was created
 */
static bool module_font_load(void) {
	Image img = GenImageColor(MODULE_ATLAS_COUNT * GUI_FONT_CELL_W, GUI_FONT_CELL_H, BLANK);

	for (int32_t i = 0; i < MODULE_ATLAS_COUNT; i++) {
		const uint8_t* g = gui_font_glyph((char)(MODULE_ATLAS_FIRST + i));
		for (int32_t r = 0; r < GUI_FONT_GLYPH_H; r++) {
			for (int32_t b = 0; b < GUI_FONT_GLYPH_W; b++) {
				if ((((uint32_t)g[r] >> (uint32_t)(GUI_FONT_GLYPH_W - 1 - b)) & 1u) != 0u) {
					ImageDrawPixel(&img, (i * GUI_FONT_CELL_W) + b, r, WHITE);
				}
			}
		}
	}

	font_atlas = LoadTextureFromImage(img);
	UnloadImage(img);
	if (font_atlas.id == 0u) {
		return false;
	}
	SetTextureFilter(font_atlas, TEXTURE_FILTER_POINT);

	return true;
}


/* Public functions ----------------------------------------------------------*/
bool gfx_open(const char* title, int32_t scale) {
	SetConfigFlags(FLAG_WINDOW_RESIZABLE);
	InitWindow(GUI_CANVAS_W * scale, GUI_CANVAS_H * scale, title);
	if (IsWindowReady() == false) {
		return false;
	}

	SetWindowMinSize(GUI_CANVAS_W, GUI_CANVAS_H);
	SetTargetFPS(60);
	SetExitKey(KEY_NULL);	// Esc clears the selection; only the window's close button quits
	font_ready = module_font_load();	// without the atlas, gfx_text() draws pixel rectangles

	return true;
}

void gfx_close(void) {
	if (font_ready == true) {
		UnloadTexture(font_atlas);
		font_ready = false;
	}
	CloseWindow();
}

bool gfx_should_close(void) {
	return WindowShouldClose();
}

void gfx_frame_begin(uint32_t colour) {
	int32_t scale = GetScreenWidth() / GUI_CANVAS_W;
	int32_t scale_y = GetScreenHeight() / GUI_CANVAS_H;
	if (scale_y < scale) {
		scale = scale_y;
	}
	if (scale < 1) {
		scale = 1;
	}

	canvas_scale = scale;
	camera.zoom = (float)scale;
	camera.offset.x = (float)((GetScreenWidth() - (GUI_CANVAS_W * scale)) / 2);
	camera.offset.y = (float)((GetScreenHeight() - (GUI_CANVAS_H * scale)) / 2);

	BeginDrawing();
	ClearBackground(module_colour(GUI_INK, 255u));	// Ink letterbox (frontend-plan.md 4.1)
	BeginMode2D(camera);
	DrawRectangle(0, 0, GUI_CANVAS_W, GUI_CANVAS_H, module_colour(colour, 255u));
}

void gfx_frame_end(void) {
	EndMode2D();
	EndDrawing();
}

void gfx_rect(int32_t x, int32_t y, int32_t w, int32_t h, uint32_t colour) {
	DrawRectangle(x, y, w, h, module_colour(colour, 255u));
}

void gfx_rect_alpha(int32_t x, int32_t y, int32_t w, int32_t h, uint32_t colour, uint8_t alpha) {
	if (alpha == 0u) {
		return;
	}
	DrawRectangle(x, y, w, h, module_colour(colour, alpha));
}

void gfx_text(int32_t x, int32_t y, const char* text, uint32_t colour) {
	Color tint = module_colour(colour, 255u);

	for (int32_t i = 0; text[i] != '\0'; i++) {
		int32_t c = (int32_t)(unsigned char)text[i];
		if ((c <= MODULE_ATLAS_FIRST) || (c >= (MODULE_ATLAS_FIRST + MODULE_ATLAS_COUNT))) {
			continue;	// space, or a character the font draws as a space
		}
		if (font_ready == true) {
			Rectangle cell = {(float)((c - MODULE_ATLAS_FIRST) * GUI_FONT_CELL_W), 0.0f,
				(float)GUI_FONT_CELL_W, (float)GUI_FONT_CELL_H};
			Vector2 at = {(float)(x + (i * GUI_FONT_CELL_W)), (float)y};
			DrawTextureRec(font_atlas, cell, at, tint);
		} else {
			module_glyph_rects(x + (i * GUI_FONT_CELL_W), y, text[i], tint);
		}
	}
}

bool gfx_key_pressed(gfx_key_e key) {
	if (((int32_t)key < 0) || ((int32_t)key >= (int32_t)GFX_KEY_COUNT)) {
		return false;
	}

	return IsKeyPressed(module_keys[key]);
}

bool gfx_mouse(int32_t* x, int32_t* y) {
	*x = -1;
	*y = -1;

#ifdef SIM_GUI_MEMORY
	return false;	// headless: there is no pointer
#else
	Vector2 p = GetMousePosition();
	int32_t wx = (int32_t)p.x - (int32_t)camera.offset.x;
	int32_t wy = (int32_t)p.y - (int32_t)camera.offset.y;
	if ((wx < 0) || (wy < 0)) {
		return false;
	}

	int32_t cx = wx / canvas_scale;
	int32_t cy = wy / canvas_scale;
	if ((cx >= GUI_CANVAS_W) || (cy >= GUI_CANVAS_H)) {
		return false;
	}

	*x = cx;
	*y = cy;

	return true;
#endif
}

bool gfx_mouse_clicked(void) {
#ifdef SIM_GUI_MEMORY
	return false;
#else
	return IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
#endif
}

void gfx_toggle_fullscreen(void) {
	bool leaving = IsWindowState(FLAG_BORDERLESS_WINDOWED_MODE);

	ToggleBorderlessWindowed();
	if (leaving == true) {
		SetWindowSize(GUI_CANVAS_W * MODULE_WINDOW_SCALE, GUI_CANVAS_H * MODULE_WINDOW_SCALE);
	}
}

bool gfx_save_screenshot(const char* path) {
	Image img = LoadImageFromScreen();

#ifdef SIM_GUI_MEMORY
	// The software renderer's read-back is upside down, and BGRA labelled as RGBA
	ImageFlipVertical(&img);
	unsigned char* px = (unsigned char*)img.data;
	for (int32_t i = 0; i < (img.width * img.height); i++) {
		unsigned char t = px[(i * 4) + 0];
		px[(i * 4) + 0] = px[(i * 4) + 2];
		px[(i * 4) + 2] = t;
	}
#endif

	bool ok = ExportImage(img, path);
	UnloadImage(img);

	return ok;
}
