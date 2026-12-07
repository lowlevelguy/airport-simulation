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
	main.c
	gfx_raylib.c
	gui_font.c
	gui_draw.c
	gui_app.c
	gui_hud.c
	gui_views.c
	gui_view_map.c
	gui_view_checkin.c
	gui_view_passport.c
	gui_view_security.c
	gui_view_gate.c
	gui_view_airfield.c
	gui_view_arrivals.c
	gui_layout.c
	gui_store.c
	gui_derive.c
	gui_link.c
	gui_anim.c
	gui_net.c
	sim/sim_scenario.c
	${CMAKE_SOURCE_DIR}/src/gui_protocol.c
)
target_include_directories(airport_gui PRIVATE
	${CMAKE_CURRENT_SOURCE_DIR}
	${CMAKE_CURRENT_SOURCE_DIR}/sim
	${CMAKE_SOURCE_DIR}/src
	${CMAKE_SOURCE_DIR}/src/backend
)
target_link_libraries(airport_gui PRIVATE sim_warnings raylib m)

# The synthetic feed: the protocol's sender side, playing a scripted scenario over the socket.
# It needs no graphics library; it lives here because only the GUI build uses it.
add_executable(sim_feed
	sim/sim_feed.c
	sim/sim_scenario.c
	${CMAKE_SOURCE_DIR}/src/gui_protocol.c
)
target_include_directories(sim_feed PRIVATE
	${CMAKE_CURRENT_SOURCE_DIR}
	${CMAKE_CURRENT_SOURCE_DIR}/sim
	${CMAKE_SOURCE_DIR}/src
	${CMAKE_SOURCE_DIR}/src/backend
)
target_link_libraries(sim_feed PRIVATE sim_warnings)

# raylib returns structs by value, and only this file calls it.
set_source_files_properties(gfx_raylib.c PROPERTIES COMPILE_OPTIONS -Wno-aggregate-return)

if (SIM_GUI_PLATFORM STREQUAL "Memory")
	target_compile_definitions(airport_gui PRIVATE SIM_GUI_MEMORY)
endif ()

# Headless golden images (Memory platform): the in-process scenario rendered at fixed points,
# compared byte for byte with tests/gui/golden/ (SIM_GUI_UPDATE_GOLDEN=1 ctest -R gui_scene
# rewrites them), and the end-to-end run of sim_feed over the socket against airport_gui.
if (SIM_GUI_PLATFORM STREQUAL "Memory" AND BUILD_TESTING)
	set(GUI_GOLDEN_DIR ${CMAKE_SOURCE_DIR}/tests/gui/golden)
	set(GUI_GOLDEN_SH ${CMAKE_SOURCE_DIR}/tests/gui/gui_golden.sh)
	foreach (view 1 2 3 4 5)
		add_test(NAME gui_scene_view${view} COMMAND bash ${GUI_GOLDEN_SH} $<TARGET_FILE:airport_gui>
			${CMAKE_CURRENT_BINARY_DIR}/scene_view${view}.png ${GUI_GOLDEN_DIR}/scene_view${view}.png
			--scene --at 12000 --view ${view})
	endforeach ()
	# A pinned passenger in the inspector (a missed FL218 passenger at the head of check-in 10)
	add_test(NAME gui_scene_pin COMMAND bash ${GUI_GOLDEN_SH} $<TARGET_FILE:airport_gui>
		${CMAKE_CURRENT_BINARY_DIR}/scene_pin.png ${GUI_GOLDEN_DIR}/scene_pin.png
		--scene --at 12000 --view 2 --click 407,90)
	# After the last datagram: the link is lost and the frame is frozen
	add_test(NAME gui_scene_end COMMAND bash ${GUI_GOLDEN_SH} $<TARGET_FILE:airport_gui>
		${CMAKE_CURRENT_BINARY_DIR}/scene_end.png ${GUI_GOLDEN_DIR}/scene_end.png
		--scene --at 23500)
	add_test(NAME gui_e2e COMMAND bash ${CMAKE_SOURCE_DIR}/tests/gui/gui_e2e.sh
		$<TARGET_FILE:airport_gui> $<TARGET_FILE:sim_feed> ${CMAKE_CURRENT_BINARY_DIR}/e2e
		${GUI_GOLDEN_DIR}/scene_end.png)
	set_tests_properties(gui_scene_view1 gui_scene_view2 gui_scene_view3 gui_scene_view4
		gui_scene_view5 gui_scene_pin gui_scene_end gui_e2e PROPERTIES TIMEOUT ${SIM_TEST_TIMEOUT})
endif ()

# Art sheet: every sprite, floor and furniture piece of gui_draw.c on one canvas, saved as a PNG
# and compared with a committed golden image on the Memory platform.
add_executable(gui_art_sheet
	${CMAKE_SOURCE_DIR}/tests/gui/gui_art_sheet.c
	gfx_raylib.c
	gui_draw.c
	gui_font.c
	gui_layout.c
)
target_include_directories(gui_art_sheet PRIVATE
	${CMAKE_CURRENT_SOURCE_DIR}
	${CMAKE_CURRENT_SOURCE_DIR}/sim
	${CMAKE_SOURCE_DIR}/src
	${CMAKE_SOURCE_DIR}/src/backend
)
target_link_libraries(gui_art_sheet PRIVATE sim_warnings raylib m)

if (SIM_GUI_PLATFORM STREQUAL "Memory")
	target_compile_definitions(gui_art_sheet PRIVATE SIM_GUI_MEMORY)
endif ()

if (SIM_GUI_PLATFORM STREQUAL "Memory" AND BUILD_TESTING)
	set(ART_PNG ${CMAKE_CURRENT_BINARY_DIR}/art_sheet.png)
	add_test(NAME gui_art_render COMMAND gui_art_sheet ${ART_PNG})
	add_test(NAME gui_art_golden COMMAND ${CMAKE_COMMAND} -E compare_files ${ART_PNG}
		${CMAKE_SOURCE_DIR}/tests/gui/golden/art_sheet.png)
	set_tests_properties(gui_art_render PROPERTIES FIXTURES_SETUP gui_art TIMEOUT ${SIM_TEST_TIMEOUT})
	set_tests_properties(gui_art_golden PROPERTIES FIXTURES_REQUIRED gui_art)
endif ()

# ---- Drawn views ----------------------------------------------------------------------------
# Helpers shared by the five views (gui_view_*.c).
target_sources(airport_gui PRIVATE gui_view_common.c)

# View harness: plays the in-process scenario up to a moment and saves one view, for developing
# and checking the views (usage in tests/gui/gui_view_harness.c). It links what airport_gui links
# except main.c, gui_app.c and gui_hud.c: it fills the application state itself.
add_executable(gui_view_harness
	${CMAKE_SOURCE_DIR}/tests/gui/gui_view_harness.c
	gfx_raylib.c
	gui_font.c
	gui_draw.c
	gui_views.c
	gui_view_common.c
	gui_view_map.c
	gui_view_checkin.c
	gui_view_passport.c
	gui_view_security.c
	gui_view_gate.c
	gui_view_airfield.c
	gui_view_arrivals.c
	gui_layout.c
	gui_store.c
	gui_derive.c
	gui_link.c
	gui_anim.c
	gui_net.c
	sim/sim_scenario.c
	${CMAKE_SOURCE_DIR}/src/gui_protocol.c
)
target_include_directories(gui_view_harness PRIVATE
	${CMAKE_CURRENT_SOURCE_DIR}
	${CMAKE_CURRENT_SOURCE_DIR}/sim
	${CMAKE_SOURCE_DIR}/src
	${CMAKE_SOURCE_DIR}/src/backend
)
target_link_libraries(gui_view_harness PRIVATE sim_warnings raylib m)

if (SIM_GUI_PLATFORM STREQUAL "Memory")
	target_compile_definitions(gui_view_harness PRIVATE SIM_GUI_MEMORY)
endif ()

