# The front end: a separate executable, built only with -DSIM_BUILD_GUI=ON, so the back end and its
# tests never need the graphics library.
include(FetchContent)

# Desktop opens a real window; Memory is raylib's software renderer, for headless runs and CI.
set(SIM_GUI_PLATFORM "Desktop" CACHE STRING "Desktop | Memory")
set(PLATFORM ${SIM_GUI_PLATFORM} CACHE STRING "" FORCE)
set(BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)

FetchContent_Declare(
	raylib
	GIT_REPOSITORY https://github.com/raysan5/raylib.git
	GIT_TAG 6.2
)
FetchContent_MakeAvailable(raylib)

add_executable(airport_gui
	main_gui.c
	gfx_raylib.c
	gui_layout.c
)
target_link_libraries(airport_gui PRIVATE sim_warnings raylib m)

# raylib returns structs by value, and only this file calls it.
set_source_files_properties(gfx_raylib.c PROPERTIES COMPILE_OPTIONS -Wno-aggregate-return)

if (SIM_GUI_PLATFORM STREQUAL "Memory")
	target_compile_definitions(airport_gui PRIVATE SIM_GUI_MEMORY)
endif ()

# Headless golden-image test: render a few frames and compare with the committed screenshot.
if (SIM_GUI_PLATFORM STREQUAL "Memory" AND BUILD_TESTING)
	set(SMOKE_PNG ${CMAKE_CURRENT_BINARY_DIR}/smoke.png)
	add_test(NAME gui_render COMMAND airport_gui --frames 3 --screenshot ${SMOKE_PNG})
	add_test(NAME gui_golden COMMAND ${CMAKE_COMMAND} -E compare_files ${SMOKE_PNG}
		${CMAKE_SOURCE_DIR}/tests/gui/golden/smoke.png)
	set_tests_properties(gui_render PROPERTIES FIXTURES_SETUP gui_smoke TIMEOUT ${SIM_TEST_TIMEOUT})
	set_tests_properties(gui_golden PROPERTIES FIXTURES_REQUIRED gui_smoke)
endif ()
