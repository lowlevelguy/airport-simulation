/* Includes ------------------------------------------------------------------*/
#include <raylib.h>

#include "gfx_backend.h"
#include "gui_layout.h"


/* Private variables ---------------------------------------------------------*/
static Camera2D camera;	// integer zoom and centring of the canvas


/* Private functions ---------------------------------------------------------*/
/**
 * @brief Converts 0xRRGGBB to a raylib colour.
 *
 * @param rgb: colour as 0xRRGGBB
 *
 * @return the opaque raylib colour
 */
static Color module_colour(uint32_t rgb) {
	Color c = {(unsigned char)((rgb >> 16) & 0xFFu), (unsigned char)((rgb >> 8) & 0xFFu),
		(unsigned char)(rgb & 0xFFu), 255};

	return c;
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

	return true;
}

void gfx_close(void) {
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

	camera.zoom = (float)scale;
	camera.offset.x = (float)((GetScreenWidth() - (GUI_CANVAS_W * scale)) / 2);
	camera.offset.y = (float)((GetScreenHeight() - (GUI_CANVAS_H * scale)) / 2);

	BeginDrawing();
	ClearBackground(BLACK);
	BeginMode2D(camera);
	DrawRectangle(0, 0, GUI_CANVAS_W, GUI_CANVAS_H, module_colour(colour));
}

void gfx_frame_end(void) {
	EndMode2D();
	EndDrawing();
}

void gfx_rect(int32_t x, int32_t y, int32_t w, int32_t h, uint32_t colour) {
	DrawRectangle(x, y, w, h, module_colour(colour));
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

// Skeleton stubs below: replaced by the graphics module's implementation.
void gfx_rect_alpha(int32_t x, int32_t y, int32_t w, int32_t h, uint32_t colour, uint8_t alpha) {
	(void)alpha;
	gfx_rect(x, y, w, h, colour);
}

void gfx_text(int32_t x, int32_t y, const char* text, uint32_t colour) {
	(void)x;
	(void)y;
	(void)text;
	(void)colour;
}

bool gfx_key_pressed(gfx_key_e key) {
	(void)key;
	return false;
}

bool gfx_mouse(int32_t* x, int32_t* y) {
	*x = -1;
	*y = -1;
	return false;
}

bool gfx_mouse_clicked(void) {
	return false;
}

void gfx_toggle_fullscreen(void) {
}
