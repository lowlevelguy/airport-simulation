cmake_minimum_required(VERSION 3.22)

include(FetchContent)

# Download CMock (w/ Unity included) as a dependency
FetchContent_Declare(
	cmock
	GIT_REPOSITORY https://github.com/throwtheswitch/cmock.git
	GIT_TAG v2.7.0
)
FetchContent_MakeAvailable(cmock)

set(CMOCK_DIR ${cmock_SOURCE_DIR})
set(UNITY_DIR ${CMOCK_DIR}/vendor/unity)

# Build Unity as a static library
add_library(unity STATIC
	${UNITY_DIR}/src/unity.c
)
target_include_directories(unity PUBLIC
	${UNITY_DIR}/src
)

# Build CMock as a static library
add_library(cmock_lib STATIC
	${CMOCK_DIR}/src/cmock.c
)
target_include_directories(cmock_lib PUBLIC
	${CMOCK_DIR}/src
)
target_link_libraries(cmock_lib PUBLIC unity)


# ---- Test registration -------------------------------------------------------------
# One place that decides how a test binary is invoked: directly, under valgrind,
# or behind an optional wrapper (e.g. setarch -R for TSan).
function(sim_register_test name)
	if (SIM_VALGRIND)
		set(VALGRIND_ARGS --tool=${SIM_VALGRIND_TOOL} --error-exitcode=1)
		if (SIM_VALGRIND_TOOL STREQUAL "memcheck")
			list(APPEND VALGRIND_ARGS --leak-check=full --track-origins=yes --errors-for-leak-kinds=definite)
		endif ()

		add_test(NAME ${name} COMMAND
			${SIM_TEST_WRAPPER} ${VALGRIND_EXECUTABLE} ${VALGRIND_ARGS} $<TARGET_FILE:${name}>
		)
	else ()
		add_test(NAME ${name} COMMAND ${SIM_TEST_WRAPPER} $<TARGET_FILE:${name}>)
	endif ()

	set_tests_properties(${name} PROPERTIES TIMEOUT ${SIM_TEST_TIMEOUT})

	if (SIM_TEST_ENV)
		set_tests_properties(${name} PROPERTIES ENVIRONMENT "${SIM_TEST_ENV}")
	endif ()
endfunction()


# CMock's mock generator is a Ruby script, so Ruby must be installed.
find_program(RUBY_EXECUTABLE ruby REQUIRED)
function(add_cmock_test)
	# ---- Parse the function arguments ----
	cmake_parse_arguments(
		ARG                              # Prefix for parsed variables
		""                               # No boolean flags
		"NAME"                           # Single-value args: NAME
		"SOURCES;MOCKS;INCLUDES;COMPILE_DEFS;LIBS;LINK_OPTIONS"  # Multi-value args
		${ARGN}                          # The actual arguments passed to the function
	)
	# After parsing, we can access:
	#   ARG_NAME         = the test name (e.g. "test_commands")
	#   ARG_SOURCES      = list of .c files to compile
	#   ARG_MOCKS        = list of headers to generate mocks from
	#   ARG_INCLUDES     = list of directories to add to the include path
	#   ARG_COMPILE_DEFS = list of -D defines private to this test target
	#   ARG_LIBS         = extra libraries to link (e.g. Threads::Threads)
	#   ARG_LINK_OPTIONS = extra linker flags (e.g. -Wl,--wrap=some_function)

	# ---- Generate mocks ----
	set(MOCK_OUTPUT_DIR ${CMAKE_CURRENT_BINARY_DIR}/mocks/${ARG_NAME})
	file(MAKE_DIRECTORY ${MOCK_OUTPUT_DIR})

	set(MOCK_SOURCES "")
	foreach (MOCK_HEADER ${ARG_MOCKS})
		get_filename_component(MOCK_BASE ${MOCK_HEADER} NAME_WE)

		set(MOCK_C ${MOCK_OUTPUT_DIR}/mock_${MOCK_BASE}.c)
		set(MOCK_H ${MOCK_OUTPUT_DIR}/mock_${MOCK_BASE}.h)

		add_custom_command(
			OUTPUT ${MOCK_C} ${MOCK_H}
			COMMAND ${RUBY_EXECUTABLE}
			${CMOCK_DIR}/lib/cmock.rb
			-o${CMAKE_CURRENT_SOURCE_DIR}/cmock_config.yml
			${MOCK_HEADER}
			DEPENDS ${MOCK_HEADER} ${CMAKE_CURRENT_SOURCE_DIR}/cmock_config.yml
			WORKING_DIRECTORY ${MOCK_OUTPUT_DIR}
			COMMENT "CMock: Generating mock for ${MOCK_HEADER}"
		)

		list(APPEND MOCK_SOURCES ${MOCK_C})
	endforeach ()

	# ---- Create the test executable ----
	add_executable(${ARG_NAME}
		${ARG_SOURCES}
		${MOCK_SOURCES}
	)

	target_include_directories(${ARG_NAME} PRIVATE
		${MOCK_OUTPUT_DIR}
		${ARG_INCLUDES}
	)

	target_link_libraries(${ARG_NAME} PRIVATE
		unity
		cmock_lib
		sim_warnings
		${ARG_LIBS}
	)

	# ---- Optional per-target compile definitions (e.g. BUILD_TESTING) ----
	# Used to expose #ifdef-guarded SUT accessor blocks to a single test
	# target without leaking the define into the production build.
	if (ARG_COMPILE_DEFS)
		target_compile_definitions(${ARG_NAME} PRIVATE ${ARG_COMPILE_DEFS})
	endif ()

	# ---- Optional per-target linker flags (e.g. --wrap for symbol interception) ----
	if (ARG_LINK_OPTIONS)
		target_link_options(${ARG_NAME} PRIVATE ${ARG_LINK_OPTIONS})
	endif ()

	# ---- Register with CTest ----
	sim_register_test(${ARG_NAME})
endfunction()


# ---- Tests ------------------------------------------------------------------------
# Add unit tests below, one add_cmock_test() per test target. MOCKS lists headers
# to generate mocks from; COMPILE_DEFS reaches a single target only.
add_cmock_test(
	NAME test_random_stream
	SOURCES
		${CMAKE_CURRENT_SOURCE_DIR}/random/test_random_stream.c
		${CMAKE_SOURCE_DIR}/src/backend/random.c
	INCLUDES
		${CMAKE_SOURCE_DIR}/src/backend
	LIBS
		Threads::Threads
		m
)

add_cmock_test(
	NAME test_arrival_flight_generator
	SOURCES
		${CMAKE_CURRENT_SOURCE_DIR}/flight/test_arrival_flight_generator.c
		${CMAKE_SOURCE_DIR}/src/backend/arrival_flight.c
		${CMAKE_SOURCE_DIR}/src/backend/arrival_random.c
		${CMAKE_SOURCE_DIR}/src/backend/random.c
	INCLUDES
		${CMAKE_SOURCE_DIR}/src/backend
	LIBS
		Threads::Threads
		m
)

add_cmock_test(
	NAME test_arrival_passenger_generator
	SOURCES
		${CMAKE_CURRENT_SOURCE_DIR}/flight/test_arrival_passenger_generator.c
		${CMAKE_SOURCE_DIR}/src/backend/arrival_flight.c
		${CMAKE_SOURCE_DIR}/src/backend/arrival_passenger.c
		${CMAKE_SOURCE_DIR}/src/backend/arrival_random.c
		${CMAKE_SOURCE_DIR}/src/backend/random.c
	INCLUDES
		${CMAKE_SOURCE_DIR}/src/backend
	LIBS
		Threads::Threads
		m
)

add_cmock_test(
	NAME test_arrival_passport
	SOURCES
		${CMAKE_CURRENT_SOURCE_DIR}/flight/test_arrival_passport.c
		${CMAKE_SOURCE_DIR}/src/backend/arrival_passport.c
		${CMAKE_SOURCE_DIR}/src/backend/arrival_random.c
		${CMAKE_SOURCE_DIR}/src/backend/event_log.c
		${CMAKE_SOURCE_DIR}/src/backend/clock.c
		${CMAKE_SOURCE_DIR}/src/backend/queue.c
		${CMAKE_SOURCE_DIR}/src/backend/random.c
		${CMAKE_SOURCE_DIR}/src/gui_protocol.c
	INCLUDES
		${CMAKE_SOURCE_DIR}/src
		${CMAKE_SOURCE_DIR}/src/backend
	LIBS
		Threads::Threads
		m
)

add_cmock_test(
	NAME test_arrival_simulation
	SOURCES
		${CMAKE_CURRENT_SOURCE_DIR}/flight/test_arrival_simulation.c
		${CMAKE_SOURCE_DIR}/src/backend/aircraft.c
		${CMAKE_SOURCE_DIR}/src/backend/arrival_simulation.c
		${CMAKE_SOURCE_DIR}/src/backend/arrival_passport.c
		${CMAKE_SOURCE_DIR}/src/backend/arrival_flight.c
		${CMAKE_SOURCE_DIR}/src/backend/arrival_passenger.c
		${CMAKE_SOURCE_DIR}/src/backend/arrival_random.c
		${CMAKE_SOURCE_DIR}/src/backend/event_log.c
		${CMAKE_SOURCE_DIR}/src/backend/telemetry.c
		${CMAKE_SOURCE_DIR}/src/backend/log.c
		${CMAKE_SOURCE_DIR}/src/backend/clock.c
		${CMAKE_SOURCE_DIR}/src/backend/queue.c
		${CMAKE_SOURCE_DIR}/src/backend/random.c
		${CMAKE_SOURCE_DIR}/src/gui_protocol.c
	INCLUDES
		${CMAKE_SOURCE_DIR}/src
		${CMAKE_SOURCE_DIR}/src/backend
	LIBS
		Threads::Threads
		m
	LINK_OPTIONS
		-Wl,--wrap=pthread_create
)

add_cmock_test(
	NAME test_arrival_failure_cleanup
	SOURCES
		${CMAKE_CURRENT_SOURCE_DIR}/flight/test_arrival_failure_cleanup.c
		${CMAKE_SOURCE_DIR}/src/backend/aircraft.c
		${CMAKE_SOURCE_DIR}/src/backend/arrival_simulation.c
		${CMAKE_SOURCE_DIR}/src/backend/arrival_passport.c
		${CMAKE_SOURCE_DIR}/src/backend/arrival_flight.c
		${CMAKE_SOURCE_DIR}/src/backend/arrival_passenger.c
		${CMAKE_SOURCE_DIR}/src/backend/arrival_random.c
		${CMAKE_SOURCE_DIR}/src/backend/event_log.c
		${CMAKE_SOURCE_DIR}/src/backend/telemetry.c
		${CMAKE_SOURCE_DIR}/src/backend/log.c
		${CMAKE_SOURCE_DIR}/src/backend/clock.c
		${CMAKE_SOURCE_DIR}/src/backend/queue.c
		${CMAKE_SOURCE_DIR}/src/backend/random.c
		${CMAKE_SOURCE_DIR}/src/gui_protocol.c
	INCLUDES
		${CMAKE_SOURCE_DIR}/src
		${CMAKE_SOURCE_DIR}/src/backend
	LIBS
		Threads::Threads
		m
	LINK_OPTIONS
		-Wl,--wrap=pthread_create
		-Wl,--wrap=clock_set_alarm_until
)

add_cmock_test(
	NAME test_queue
	SOURCES
		${CMAKE_CURRENT_SOURCE_DIR}/queue/test_queue.c
		${CMAKE_SOURCE_DIR}/src/backend/queue.c
	INCLUDES
		${CMAKE_SOURCE_DIR}/src/backend
	LIBS
		Threads::Threads
	LINK_OPTIONS
		-Wl,--wrap=pthread_mutex_destroy
)

# Every capacity that does not divide 256 exercised a distinct index bug.
foreach (cap 1 7 255)
	add_cmock_test(
		NAME test_queue_wrap_${cap}
		SOURCES
			${CMAKE_CURRENT_SOURCE_DIR}/queue/test_queue_wrap.c
			${CMAKE_SOURCE_DIR}/src/backend/queue.c
		INCLUDES
			${CMAKE_SOURCE_DIR}/src/backend
		COMPILE_DEFS
			QUEUE_TEST_CAP=${cap}
		LIBS
			Threads::Threads
	)
endforeach ()

add_cmock_test(
	NAME test_queue_threads
	SOURCES
		${CMAKE_CURRENT_SOURCE_DIR}/queue/test_queue_threads.c
		${CMAKE_SOURCE_DIR}/src/backend/queue.c
	INCLUDES
		${CMAKE_SOURCE_DIR}/src/backend
	LIBS
		Threads::Threads
)

add_cmock_test(
	NAME test_clock
	SOURCES
		${CMAKE_CURRENT_SOURCE_DIR}/clock/test_clock.c
		${CMAKE_SOURCE_DIR}/src/backend/clock.c
	INCLUDES
		${CMAKE_SOURCE_DIR}/src/backend
	COMPILE_DEFS
		BUILD_TESTING
		ALARM_COUNT=4
	LIBS
		Threads::Threads
)

add_cmock_test(
	NAME test_clock_threads
	SOURCES
		${CMAKE_CURRENT_SOURCE_DIR}/clock/test_clock_threads.c
		${CMAKE_SOURCE_DIR}/src/backend/clock.c
	INCLUDES
		${CMAKE_SOURCE_DIR}/src/backend
	COMPILE_DEFS
		ALARM_COUNT=4
	LIBS
		Threads::Threads
)

add_cmock_test(
	NAME test_log
	SOURCES
		${CMAKE_CURRENT_SOURCE_DIR}/log/test_log.c
		${CMAKE_SOURCE_DIR}/src/backend/log.c
	MOCKS
		${CMAKE_SOURCE_DIR}/src/backend/clock.h
	INCLUDES
		${CMAKE_SOURCE_DIR}/src
		${CMAKE_SOURCE_DIR}/src/backend
	LIBS
		Threads::Threads
)

add_cmock_test(
	NAME test_log_release
	SOURCES
		${CMAKE_CURRENT_SOURCE_DIR}/log/test_log_release.c
		${CMAKE_SOURCE_DIR}/src/backend/log.c
	MOCKS
		${CMAKE_SOURCE_DIR}/src/backend/clock.h
	INCLUDES
		${CMAKE_SOURCE_DIR}/src
		${CMAKE_SOURCE_DIR}/src/backend
	COMPILE_DEFS
		LOG_BUILD_LEVEL=LOG_BUILD_LEVEL_RELEASE
	LIBS
		Threads::Threads
)

add_cmock_test(
	NAME test_log_threads
	SOURCES
		${CMAKE_CURRENT_SOURCE_DIR}/log/test_log_threads.c
		${CMAKE_SOURCE_DIR}/src/backend/log.c
	INCLUDES
		${CMAKE_SOURCE_DIR}/src/backend
	LIBS
		Threads::Threads
)

add_cmock_test(
	NAME test_gui_protocol
	SOURCES
		${CMAKE_CURRENT_SOURCE_DIR}/telemetry/test_gui_protocol.c
		${CMAKE_SOURCE_DIR}/src/gui_protocol.c
	INCLUDES
		${CMAKE_SOURCE_DIR}/src
		${CMAKE_SOURCE_DIR}/src/backend
)

add_cmock_test(
	NAME test_gui_layout
	SOURCES
		${CMAKE_CURRENT_SOURCE_DIR}/gui/test_gui_layout.c
		${CMAKE_SOURCE_DIR}/src/frontend/gui_layout.c
	INCLUDES
		${CMAKE_SOURCE_DIR}/src/frontend
)

add_cmock_test(
	NAME test_frontend_protocol
	SOURCES
		${CMAKE_CURRENT_SOURCE_DIR}/gui/test_gui_protocol.c
		${CMAKE_SOURCE_DIR}/src/gui_protocol.c
	INCLUDES
		${CMAKE_SOURCE_DIR}/src
		${CMAKE_SOURCE_DIR}/src/backend
)

add_cmock_test(
	NAME test_event_log
	SOURCES
		${CMAKE_CURRENT_SOURCE_DIR}/telemetry/test_event_log.c
		${CMAKE_SOURCE_DIR}/src/backend/event_log.c
	INCLUDES
		${CMAKE_SOURCE_DIR}/src
		${CMAKE_SOURCE_DIR}/src/backend
	LIBS
		Threads::Threads
)

add_cmock_test(
	NAME test_telemetry
	SOURCES
		${CMAKE_CURRENT_SOURCE_DIR}/telemetry/test_telemetry.c
		${CMAKE_SOURCE_DIR}/src/backend/telemetry.c
		${CMAKE_SOURCE_DIR}/src/backend/event_log.c
		${CMAKE_SOURCE_DIR}/src/backend/flight.c
		${CMAKE_SOURCE_DIR}/src/backend/passenger.c
		${CMAKE_SOURCE_DIR}/src/backend/log.c
		${CMAKE_SOURCE_DIR}/src/gui_protocol.c
	INCLUDES
		${CMAKE_SOURCE_DIR}/src
		${CMAKE_SOURCE_DIR}/src/backend
	LIBS
		Threads::Threads
)

set(TELEMETRY_SOURCES
		${CMAKE_SOURCE_DIR}/src/backend/telemetry.c
		${CMAKE_SOURCE_DIR}/src/backend/event_log.c
		${CMAKE_SOURCE_DIR}/src/gui_protocol.c
)

set(STAGE_SOURCES
	${CMAKE_SOURCE_DIR}/src/backend/aircraft.c
	${CMAKE_SOURCE_DIR}/src/backend/arrival_flight.c
	${CMAKE_SOURCE_DIR}/src/backend/arrival_passenger.c
	${CMAKE_SOURCE_DIR}/src/backend/arrival_passport.c
	${CMAKE_SOURCE_DIR}/src/backend/arrival_random.c
	${CMAKE_SOURCE_DIR}/src/backend/arrival_simulation.c
	${CMAKE_SOURCE_DIR}/src/backend/stages/stage.c
	${CMAKE_SOURCE_DIR}/src/backend/stages/check_in.c
	${CMAKE_SOURCE_DIR}/src/backend/stages/passport.c
	${CMAKE_SOURCE_DIR}/src/backend/stages/runway.c
	${CMAKE_SOURCE_DIR}/src/backend/stages/security.c
	${CMAKE_SOURCE_DIR}/src/backend/stages/gate.c
	${CMAKE_SOURCE_DIR}/src/backend/stages/stages.c
	${CMAKE_SOURCE_DIR}/src/backend/stages/taxi.c
)

add_cmock_test(
	NAME test_router_policies
	SOURCES
		${CMAKE_CURRENT_SOURCE_DIR}/stage/test_router_policies.c
		${CMAKE_SOURCE_DIR}/src/backend/stages/stage.c
		${CMAKE_SOURCE_DIR}/src/backend/queue.c
		${CMAKE_SOURCE_DIR}/src/backend/random.c
		${CMAKE_SOURCE_DIR}/src/backend/flight.c
		${CMAKE_SOURCE_DIR}/src/backend/log.c
		${TELEMETRY_SOURCES}
	MOCKS
		${CMAKE_SOURCE_DIR}/src/backend/clock.h
	INCLUDES
		${CMAKE_SOURCE_DIR}/src
		${CMAKE_SOURCE_DIR}/src/backend
	COMPILE_DEFS
		BUILD_TESTING
	LIBS
		Threads::Threads
		m					# Standard math library
)

add_cmock_test(
	NAME test_lane_servers
	SOURCES
		${CMAKE_CURRENT_SOURCE_DIR}/stage/test_lane_servers.c
		${STAGE_SOURCES}
		${CMAKE_SOURCE_DIR}/src/backend/queue.c
		${CMAKE_SOURCE_DIR}/src/backend/random.c
		${CMAKE_SOURCE_DIR}/src/backend/flight.c
		${CMAKE_SOURCE_DIR}/src/backend/log.c
		${TELEMETRY_SOURCES}
	INCLUDES
		${CMAKE_SOURCE_DIR}/src
		${CMAKE_SOURCE_DIR}/src/backend
	COMPILE_DEFS
		BUILD_TESTING
	LIBS
		Threads::Threads
		m
)

add_cmock_test(
	NAME test_flight
	SOURCES
		${CMAKE_CURRENT_SOURCE_DIR}/flight/test_flight.c
		${CMAKE_SOURCE_DIR}/src/backend/flight.c
		${TELEMETRY_SOURCES}
		${CMAKE_SOURCE_DIR}/src/backend/log.c
	INCLUDES
		${CMAKE_SOURCE_DIR}/src
		${CMAKE_SOURCE_DIR}/src/backend
	LIBS
		Threads::Threads
)

add_cmock_test(
	NAME test_passenger_generator
	SOURCES
		${CMAKE_CURRENT_SOURCE_DIR}/flight/test_passenger_generator.c
		${CMAKE_SOURCE_DIR}/src/backend/passenger_generator.c
		${CMAKE_SOURCE_DIR}/src/backend/passenger.c
		${CMAKE_SOURCE_DIR}/src/backend/flight.c
		${CMAKE_SOURCE_DIR}/src/backend/random.c
		${CMAKE_SOURCE_DIR}/src/backend/log.c
		${TELEMETRY_SOURCES}
	INCLUDES
		${CMAKE_SOURCE_DIR}/src
		${CMAKE_SOURCE_DIR}/src/backend
	LIBS
		Threads::Threads
		m
)

add_cmock_test(
	NAME test_flight_generator
	SOURCES
		${CMAKE_CURRENT_SOURCE_DIR}/flight/test_flight_generator.c
		${CMAKE_SOURCE_DIR}/src/backend/flight_generator.c
		${CMAKE_SOURCE_DIR}/src/backend/flight.c
		${CMAKE_SOURCE_DIR}/src/backend/passenger_generator.c
		${CMAKE_SOURCE_DIR}/src/backend/passenger.c
		${CMAKE_SOURCE_DIR}/src/backend/random.c
		${CMAKE_SOURCE_DIR}/src/backend/log.c
		${TELEMETRY_SOURCES}
	MOCKS
		${CMAKE_SOURCE_DIR}/src/backend/clock.h
	INCLUDES
		${CMAKE_SOURCE_DIR}/src
		${CMAKE_SOURCE_DIR}/src/backend
	LIBS
		Threads::Threads
		m
)

add_cmock_test(
	NAME test_flight_runtime
	SOURCES
		${CMAKE_CURRENT_SOURCE_DIR}/flight/test_flight_runtime.c
		${CMAKE_SOURCE_DIR}/src/backend/flight_runtime.c
		${CMAKE_SOURCE_DIR}/src/backend/passenger_generator.c
		${CMAKE_SOURCE_DIR}/src/backend/passenger.c
		${CMAKE_SOURCE_DIR}/src/backend/flight.c
		${CMAKE_SOURCE_DIR}/src/backend/random.c
		${CMAKE_SOURCE_DIR}/src/backend/log.c
		${STAGE_SOURCES}
		${TELEMETRY_SOURCES}
		${CMAKE_SOURCE_DIR}/src/backend/queue.c
	INCLUDES
		${CMAKE_SOURCE_DIR}/src
		${CMAKE_SOURCE_DIR}/src/backend
	COMPILE_DEFS
		BUILD_TESTING
	LIBS
		Threads::Threads
		m
	LINK_OPTIONS
		-Wl,--wrap=pthread_create
)

add_cmock_test(
	NAME test_aircraft
	SOURCES
		${CMAKE_CURRENT_SOURCE_DIR}/flight/test_aircraft.c
		${CMAKE_SOURCE_DIR}/src/backend/aircraft.c
		${CMAKE_SOURCE_DIR}/src/backend/event_log.c
		${CMAKE_SOURCE_DIR}/src/backend/queue.c
		${CMAKE_SOURCE_DIR}/src/backend/log.c
	INCLUDES
		${CMAKE_SOURCE_DIR}/src
		${CMAKE_SOURCE_DIR}/src/backend
	COMPILE_DEFS
		BUILD_TESTING
	LIBS
		Threads::Threads
		m
)

add_cmock_test(
	NAME test_aircraft_stages
	SOURCES
		${CMAKE_CURRENT_SOURCE_DIR}/flight/test_aircraft_stages.c
		${CMAKE_SOURCE_DIR}/src/backend/flight.c
		${CMAKE_SOURCE_DIR}/src/backend/queue.c
		${CMAKE_SOURCE_DIR}/src/backend/random.c
		${CMAKE_SOURCE_DIR}/src/backend/log.c
		${STAGE_SOURCES}
		${TELEMETRY_SOURCES}
	INCLUDES
		${CMAKE_SOURCE_DIR}/src
		${CMAKE_SOURCE_DIR}/src/backend
	COMPILE_DEFS
		BUILD_TESTING
	LIBS
		Threads::Threads
		m
)

add_cmock_test(
	NAME test_simulation
	SOURCES
		${CMAKE_CURRENT_SOURCE_DIR}/flight/test_simulation.c
		${CMAKE_SOURCE_DIR}/src/backend/simulation.c
		${CMAKE_SOURCE_DIR}/src/backend/flight_generator.c
		${CMAKE_SOURCE_DIR}/src/backend/flight_runtime.c
		${CMAKE_SOURCE_DIR}/src/backend/passenger_generator.c
		${CMAKE_SOURCE_DIR}/src/backend/passenger.c
		${CMAKE_SOURCE_DIR}/src/backend/flight.c
		${CMAKE_SOURCE_DIR}/src/backend/random.c
		${CMAKE_SOURCE_DIR}/src/backend/log.c
		${STAGE_SOURCES}
		${TELEMETRY_SOURCES}
		${CMAKE_SOURCE_DIR}/src/backend/queue.c
	INCLUDES
		${CMAKE_SOURCE_DIR}/src
		${CMAKE_SOURCE_DIR}/src/backend
	COMPILE_DEFS
		BUILD_TESTING
	LIBS
		Threads::Threads
		m
	LINK_OPTIONS
		-Wl,--wrap=pthread_create
		-Wl,--wrap=passenger_generator_init
)

# Runs the driver against the real clock thread and a real telemetry datagram receiver. The
# multiplier keeps the six-hour-horizon flight short enough for a unit test.
add_cmock_test(
	NAME test_realtime_gui
	SOURCES
		${CMAKE_CURRENT_SOURCE_DIR}/flight/test_realtime_gui.c
		${CMAKE_SOURCE_DIR}/src/backend/clock.c
		${CMAKE_SOURCE_DIR}/src/backend/simulation.c
		${CMAKE_SOURCE_DIR}/src/backend/flight_generator.c
		${CMAKE_SOURCE_DIR}/src/backend/flight_runtime.c
		${CMAKE_SOURCE_DIR}/src/backend/passenger_generator.c
		${CMAKE_SOURCE_DIR}/src/backend/passenger.c
		${CMAKE_SOURCE_DIR}/src/backend/flight.c
		${CMAKE_SOURCE_DIR}/src/backend/random.c
		${CMAKE_SOURCE_DIR}/src/backend/log.c
		${STAGE_SOURCES}
		${TELEMETRY_SOURCES}
		${CMAKE_SOURCE_DIR}/src/backend/queue.c
	INCLUDES
		${CMAKE_SOURCE_DIR}/src
		${CMAKE_SOURCE_DIR}/src/backend
	COMPILE_DEFS
		BUILD_TESTING
		REALTIME_TO_SIMULATION_MULTIPLIER=8000
	LIBS
		Threads::Threads
		m
)
# Real-clock pacing plus every stage and aircraft thread under Helgrind's lockstep scheduling
# brings these tests close to (or past) the default timeout; give them room (both are a few
# seconds uninstrumented).
set_tests_properties(test_realtime_gui PROPERTIES TIMEOUT 240)
# Under Helgrind this binary's exit reporting over its many fake-clock lockset contexts can
# take several minutes by itself; give it room there only.
if(DEFINED SIM_VALGRIND_TOOL AND "${SIM_VALGRIND_TOOL}" STREQUAL "helgrind")
	set_tests_properties(test_simulation PROPERTIES TIMEOUT 1200)
else()
	set_tests_properties(test_simulation PROPERTIES TIMEOUT 240)
endif()

add_cmock_test(
	NAME test_deadlines
	SOURCES
		${CMAKE_CURRENT_SOURCE_DIR}/stage/test_deadlines.c
		${STAGE_SOURCES}
		${CMAKE_SOURCE_DIR}/src/backend/queue.c
		${CMAKE_SOURCE_DIR}/src/backend/random.c
		${CMAKE_SOURCE_DIR}/src/backend/flight.c
		${CMAKE_SOURCE_DIR}/src/backend/log.c
		${TELEMETRY_SOURCES}
	INCLUDES
		${CMAKE_SOURCE_DIR}/src
		${CMAKE_SOURCE_DIR}/src/backend
	COMPILE_DEFS
		BUILD_TESTING
	LIBS
		Threads::Threads
		m
)

# Front-end modules that need no graphics library run in every build.
set(GUI_TEST_INCLUDES
	${CMAKE_SOURCE_DIR}/src
	${CMAKE_SOURCE_DIR}/src/backend
	${CMAKE_SOURCE_DIR}/src/frontend
	${CMAKE_SOURCE_DIR}/src/frontend/sim
)

add_cmock_test(
	NAME test_gui_store
	SOURCES
		${CMAKE_CURRENT_SOURCE_DIR}/gui/test_gui_store.c
		${CMAKE_SOURCE_DIR}/src/frontend/gui_store.c
		${CMAKE_SOURCE_DIR}/src/gui_protocol.c
	INCLUDES
		${GUI_TEST_INCLUDES}
)

add_cmock_test(
	NAME test_gui_derive
	SOURCES
		${CMAKE_CURRENT_SOURCE_DIR}/gui/test_gui_derive.c
		${CMAKE_SOURCE_DIR}/src/frontend/gui_derive.c
		${CMAKE_SOURCE_DIR}/src/frontend/gui_store.c
		${CMAKE_SOURCE_DIR}/src/gui_protocol.c
	INCLUDES
		${GUI_TEST_INCLUDES}
)

add_cmock_test(
	NAME test_gui_link
	SOURCES
		${CMAKE_CURRENT_SOURCE_DIR}/gui/test_gui_link.c
		${CMAKE_SOURCE_DIR}/src/frontend/gui_link.c
	INCLUDES
		${GUI_TEST_INCLUDES}
)

add_cmock_test(
	NAME test_gui_net
	SOURCES
		${CMAKE_CURRENT_SOURCE_DIR}/gui/test_gui_net.c
		${CMAKE_SOURCE_DIR}/src/frontend/gui_net.c
		${CMAKE_SOURCE_DIR}/src/frontend/gui_link.c
		${CMAKE_SOURCE_DIR}/src/frontend/gui_derive.c
		${CMAKE_SOURCE_DIR}/src/frontend/gui_store.c
		${CMAKE_SOURCE_DIR}/src/gui_protocol.c
	INCLUDES
		${GUI_TEST_INCLUDES}
)

add_cmock_test(
	NAME test_sim_scenario
	SOURCES
		${CMAKE_CURRENT_SOURCE_DIR}/gui/test_sim_scenario.c
		${CMAKE_SOURCE_DIR}/src/frontend/sim/sim_scenario.c
		${CMAKE_SOURCE_DIR}/src/frontend/gui_store.c
		${CMAKE_SOURCE_DIR}/src/gui_protocol.c
	INCLUDES
		${GUI_TEST_INCLUDES}
)

add_cmock_test(
	NAME test_gui_anim
	SOURCES
		${CMAKE_CURRENT_SOURCE_DIR}/gui/test_gui_anim.c
		${CMAKE_SOURCE_DIR}/src/frontend/gui_anim.c
		${CMAKE_SOURCE_DIR}/src/frontend/gui_store.c
		${CMAKE_SOURCE_DIR}/src/gui_protocol.c
	INCLUDES
		${GUI_TEST_INCLUDES}
)

add_cmock_test(
	NAME test_gui_font
	SOURCES
		${CMAKE_CURRENT_SOURCE_DIR}/gui/test_gui_font.c
		${CMAKE_SOURCE_DIR}/src/frontend/gui_font.c
	INCLUDES
		${GUI_TEST_INCLUDES}
)

add_cmock_test(
	NAME test_gui_app
	SOURCES
		${CMAKE_CURRENT_SOURCE_DIR}/gui/test_gui_app.c
		${CMAKE_SOURCE_DIR}/src/frontend/gui_app.c
		${CMAKE_SOURCE_DIR}/src/frontend/gui_anim.c
		${CMAKE_SOURCE_DIR}/src/frontend/gui_derive.c
		${CMAKE_SOURCE_DIR}/src/frontend/gui_layout.c
		${CMAKE_SOURCE_DIR}/src/frontend/gui_link.c
		${CMAKE_SOURCE_DIR}/src/frontend/gui_store.c
		${CMAKE_SOURCE_DIR}/src/gui_protocol.c
	INCLUDES
		${GUI_TEST_INCLUDES}
)
