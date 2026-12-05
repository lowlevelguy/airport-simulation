/* Includes ------------------------------------------------------------------*/
#include "gui_layout.h"


/* Public functions ----------------------------------------------------------*/
int32_t gui_queue_visible(int32_t count, int32_t height) {
	int32_t capacity = ((height - GUI_TILE) / GUI_QUEUE_PITCH_MIN) + 1;

	if (count < capacity) {
		return count;
	}

	return capacity;
}

int32_t gui_queue_pitch(int32_t visible, int32_t height) {
	if (visible <= 1) {
		return GUI_QUEUE_PITCH_MAX;
	}

	int32_t pitch = (height - GUI_TILE) / (visible - 1);

	if (pitch > GUI_QUEUE_PITCH_MAX) {
		return GUI_QUEUE_PITCH_MAX;
	}
	if (pitch < GUI_QUEUE_PITCH_MIN) {
		return GUI_QUEUE_PITCH_MIN;
	}

	return pitch;
}
