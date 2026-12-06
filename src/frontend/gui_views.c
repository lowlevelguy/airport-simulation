/* Includes ------------------------------------------------------------------*/
#include <stddef.h>

#include "gui_view_common.h"
#include "gui_views.h"


/* Public functions ----------------------------------------------------------*/
void gui_view_draw(gui_app_t* app) {
	switch (app->view) {
	case GUI_VIEW_MAP:
		gui_view_map(app);
		break;
	case GUI_VIEW_CHECKIN:
		gui_view_checkin(app);
		break;
	case GUI_VIEW_PASSPORT:
		gui_view_passport(app);
		break;
	case GUI_VIEW_SECURITY:
		gui_view_security(app);
		break;
	case GUI_VIEW_GATE:
		gui_view_gate(app);
		break;
	case GUI_VIEW_AIRFIELD:		// never active: no aircraft elements on the wire
	case GUI_VIEW_ARRIVALS:		// never active: no arrival elements on the wire
	case GUI_VIEW_COUNT:
	default:
		break;
	}

	gui_view_pin(app);
	gui_anim_finish(&app->anim, &app->store);
}
