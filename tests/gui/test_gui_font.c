#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "unity.h"

#include "gui_font.h"


/* Private variables ---------------------------------------------------------*/
// The character set of frontend-plan.md 4.6, space excluded
static const char font_set[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789:-+/!.%<>";


void setUp(void) {
}

void tearDown(void) {
}


/* Private functions ---------------------------------------------------------*/
/**
 * @brief Whether a glyph has no pixel set.
 *
 * @param g: the glyph rows
 *
 * @return true when every row is 0
 */
static bool test_blank(const uint8_t* g) {
	for (int32_t r = 0; r < GUI_FONT_GLYPH_H; r++) {
		if (g[r] != 0u) {
			return false;
		}
	}
	return true;
}


/* Tests ---------------------------------------------------------------------*/
static void test_every_character_has_a_glyph_in_five_bits(void) {
	for (size_t i = 0; font_set[i] != '\0'; i++) {
		const uint8_t* g = gui_font_glyph(font_set[i]);
		TEST_ASSERT_NOT_NULL(g);
		TEST_ASSERT_FALSE_MESSAGE(test_blank(g), &font_set[i]);
		for (int32_t r = 0; r < GUI_FONT_GLYPH_H; r++) {
			TEST_ASSERT_EQUAL_HEX8(0u, g[r] & 0xE0u);
		}
	}
}

static void test_glyphs_are_distinct(void) {
	for (size_t i = 0; font_set[i] != '\0'; i++) {
		for (size_t j = i + 1u; font_set[j] != '\0'; j++) {
			TEST_ASSERT_TRUE(memcmp(gui_font_glyph(font_set[i]), gui_font_glyph(font_set[j]),
				GUI_FONT_GLYPH_H) != 0);
		}
	}
}

static void test_space_is_blank(void) {
	TEST_ASSERT_TRUE(test_blank(gui_font_glyph(' ')));
}

static void test_lowercase_equals_uppercase(void) {
	for (char c = 'a'; c <= 'z'; c++) {
		TEST_ASSERT_EQUAL_PTR(gui_font_glyph((char)(c - 'a' + 'A')), gui_font_glyph(c));
	}
}

static void test_unknown_characters_map_to_space(void) {
	const char unknown[] = "#@?_=*,;'\"()[]{}~`$&^|\\\t\n";

	for (size_t i = 0; unknown[i] != '\0'; i++) {
		TEST_ASSERT_EQUAL_PTR(gui_font_glyph(' '), gui_font_glyph(unknown[i]));
	}
	TEST_ASSERT_EQUAL_PTR(gui_font_glyph(' '), gui_font_glyph((char)0x7F));
	TEST_ASSERT_EQUAL_PTR(gui_font_glyph(' '), gui_font_glyph((char)-56));
}

static void test_width_is_six_per_character(void) {
	TEST_ASSERT_EQUAL_INT32(0, gui_text_width(""));
	TEST_ASSERT_EQUAL_INT32(6, gui_text_width("A"));
	TEST_ASSERT_EQUAL_INT32(6 * 16, gui_text_width("FL104 OPEN T-11M"));
	TEST_ASSERT_EQUAL_INT32(6 * 3, gui_text_width("a?b"));
}

static void test_glyph_rows_match_the_mockup(void) {
	// "A": 01110 10001 10001 11111 10001 10001 10001
	const uint8_t a[GUI_FONT_GLYPH_H] = {0x0E, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11};
	// "0": 01110 10001 10011 10101 11001 10001 01110
	const uint8_t zero[GUI_FONT_GLYPH_H] = {0x0E, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0E};
	// "!": 00100 00100 00100 00100 00100 00000 00100
	const uint8_t bang[GUI_FONT_GLYPH_H] = {0x04, 0x04, 0x04, 0x04, 0x04, 0x00, 0x04};
	// "<": 00001 00010 00100 01000 00100 00010 00001
	const uint8_t less[GUI_FONT_GLYPH_H] = {0x01, 0x02, 0x04, 0x08, 0x04, 0x02, 0x01};
	// "%": 11001 11010 00010 00100 01000 01011 10011
	const uint8_t pct[GUI_FONT_GLYPH_H] = {0x19, 0x1A, 0x02, 0x04, 0x08, 0x0B, 0x13};

	TEST_ASSERT_EQUAL_HEX8_ARRAY(a, gui_font_glyph('A'), GUI_FONT_GLYPH_H);
	TEST_ASSERT_EQUAL_HEX8_ARRAY(zero, gui_font_glyph('0'), GUI_FONT_GLYPH_H);
	TEST_ASSERT_EQUAL_HEX8_ARRAY(bang, gui_font_glyph('!'), GUI_FONT_GLYPH_H);
	TEST_ASSERT_EQUAL_HEX8_ARRAY(less, gui_font_glyph('<'), GUI_FONT_GLYPH_H);
	TEST_ASSERT_EQUAL_HEX8_ARRAY(pct, gui_font_glyph('%'), GUI_FONT_GLYPH_H);
}


int main(void) {
	UNITY_BEGIN();
	RUN_TEST(test_every_character_has_a_glyph_in_five_bits);
	RUN_TEST(test_glyphs_are_distinct);
	RUN_TEST(test_space_is_blank);
	RUN_TEST(test_lowercase_equals_uppercase);
	RUN_TEST(test_unknown_characters_map_to_space);
	RUN_TEST(test_width_is_six_per_character);
	RUN_TEST(test_glyph_rows_match_the_mockup);
	return UNITY_END();
}
