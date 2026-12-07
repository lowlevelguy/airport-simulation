#pragma once

#include <stdint.h>


/**
 * The one font of the front end (docs/gui/frontend-plan.md, section 4.6): 5 x 7 glyphs in a
 * 6 x 8 cell, uppercase ASCII, digits and ": - + / ! . % < >" and space. Generated with the
 * project (the glyphs of .agents/tools/gui_mockup.py), so it carries no third-party licence.
 */

/* Constants -------------------------------------------------------------------------------------*/
#define GUI_FONT_CELL_W			6
#define GUI_FONT_CELL_H			8
#define GUI_FONT_GLYPH_W		5
#define GUI_FONT_GLYPH_H		7


/* Function prototypes----------------------------------------------------------------------------*/
/**
 * @brief The bitmap of a character.
 *
 * @param c: the character (lowercase letters map to uppercase; unknown characters to space)
 *
 * @return GUI_FONT_GLYPH_H rows, top first; bit 4 of a row is its leftmost pixel
 */
const uint8_t* gui_font_glyph(char c);

/**
 * @brief Width of a string in pixels.
 *
 * @param text: the string
 *
 * @return GUI_FONT_CELL_W times its length
 */
int32_t gui_text_width(const char* text);
