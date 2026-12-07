#include <stdbool.h>
#include <stddef.h>
#include <pthread.h>

#include "arrival_simulation.h"
#include "clock.h"
#include "event_log.h"

typedef struct {
	arrival_flight_t* flight;
	arrival_passenger_t passengers[ARRIVAL_MAX_PASSENGERS_PER_FLIGHT];
	bool flight_event_logged;
	bool flight_finish_logged;
} arrival_runtime_t;

typedef struct {
	arrival_passenger_t* passenger;
} arrival_release_entry_t;

typedef struct {
	arrival_passport_t* passport;
	uint8_t flight_count;
	bool ok;
} arrival_dispatch_t;

static arrival_flight_t flights[ARRIVAL_SIMULATION_MAX_FLIGHTS];
static arrival_runtime_t runtimes[ARRIVAL_SIMULATION_MAX_FLIGHTS];
static arrival_passport_t shared_passport;
static pthread_t dispatcher_thread;
static arrival_release_entry_t release_order[ARRIVAL_SIMULATION_MAX_FLIGHTS
	* ARRIVAL_MAX_PASSENGERS_PER_FLIGHT];
static uint16_t release_order_count;
static arrival_dispatch_t dispatcher;

static bool wait_until(tick_t target) {
	while (clock_get_tick_count() < target) {
		if (clock_set_alarm_until(target) != CLOCK_STATUS_OK) return false;
	}
	return true;
}

static void event_write(event_log_type_e type, tick_t tick, uint8_t flight_id,
		arrival_passenger_t* passenger, uint8_t lane) {
	const event_log_record_t record = {
		.tick = tick, .type = type, .passenger_id = passenger == NULL ? 0u : passenger->id,
		.flight_id = flight_id,
		.stage = (type == EVENT_LOG_ARRIVAL_PASSPORT_ENTRY
			|| type == EVENT_LOG_ARRIVAL_PASSPORT_SERVICE_START
			|| type == EVENT_LOG_ARRIVAL_PASSPORT_EXIT) ? EVENT_LOG_STAGE_ARRIVAL_PASSPORT : 0u,
		.lane = lane, .has_passenger = passenger != NULL,
	};
	(void)event_log_write(&record);
}

static void arrival_release_order_sort(void) {
	for (uint16_t i = 1u; i < release_order_count; i++) {
		const arrival_release_entry_t entry = release_order[i];
		uint16_t j = i;
		while ((j > 0u)
				&& ((release_order[j - 1u].passenger->release_tick
					> entry.passenger->release_tick)
				|| ((release_order[j - 1u].passenger->release_tick
					== entry.passenger->release_tick)
					&& (release_order[j - 1u].passenger->id > entry.passenger->id)))) {
			release_order[j] = release_order[j - 1u];
			j--;
		}
		release_order[j] = entry;
	}
}

static void* arrival_dispatch_worker(void* context) {
	arrival_dispatch_t* run = context;
	for (uint8_t i = 0u; i < run->flight_count; i++) {
		arrival_runtime_t* runtime = &runtimes[i];
		arrival_flight_t* flight = runtime->flight;
		event_write(EVENT_LOG_ARRIVAL_FLIGHT_CREATED, flight->touchdown_tick,
			flight->id, NULL, 0u);
		runtime->flight_event_logged = true;
		for (uint8_t p = 0u; p < flight->passenger_count; p++) {
			event_write(EVENT_LOG_ARRIVAL_PASSENGER_CREATED, flight->touchdown_tick,
				flight->id, &runtime->passengers[p], 0u);
			runtime->passengers[p].created_event_logged = true;
		}
		event_write(EVENT_LOG_ARRIVAL_BAGS_READY, flight->bags_ready_tick,
			flight->id, NULL, 0u);
	}

	for (uint16_t i = 0u; i < release_order_count; i++) {
		arrival_passenger_t* passenger = release_order[i].passenger;
		if (!wait_until(passenger->release_tick)) { run->ok = false; return NULL; }
		passenger->state = ARRIVAL_PASSENGER_RELEASED;
		event_write(EVENT_LOG_ARRIVAL_PASSENGER_RELEASED, passenger->release_tick,
			passenger->flight->id, passenger, 0u);
		if (passenger->flight->category == ARRIVAL_FLIGHT_INTERNATIONAL) {
			uint8_t lane = 0u;
			if (!arrival_passport_submit_at(run->passport, passenger,
					passenger->release_tick, &lane)) {
				run->ok = false;
				return NULL;
			}
		}
	}

	for (uint16_t i = 0u; i < release_order_count; i++) {
		arrival_passenger_t* passenger = release_order[i].passenger;
		if (passenger->flight->category == ARRIVAL_FLIGHT_INTERNATIONAL) {
			if (!wait_until(passenger->passport_exit_tick)
					|| !arrival_passport_wait_complete(run->passport, passenger)) {
				run->ok = false;
				return NULL;
			}
		}
	}

	for (uint8_t i = 0u; i < run->flight_count; i++) {
		arrival_runtime_t* runtime = &runtimes[i];
		arrival_flight_t* flight = runtime->flight;
		tick_t flight_exit = flight->touchdown_tick;
		for (uint8_t p = 0u; p < flight->passenger_count; p++) {
			arrival_passenger_t* passenger = &runtime->passengers[p];
			const tick_t processing_done = (flight->category == ARRIVAL_FLIGHT_INTERNATIONAL)
				? passenger->passport_exit_tick : passenger->release_tick;
			const tick_t exit_tick = (processing_done > flight->bags_ready_tick)
				? processing_done : flight->bags_ready_tick;
			if (!wait_until(exit_tick)) { run->ok = false; return NULL; }
			passenger->terminal_exit_tick = exit_tick;
			passenger->state = ARRIVAL_PASSENGER_EXITED;
			event_write(EVENT_LOG_ARRIVAL_PASSENGER_EXITED, exit_tick, flight->id,
				passenger, 0u);
			if (exit_tick > flight_exit) flight_exit = exit_tick;
		}
		event_write(EVENT_LOG_ARRIVAL_FLIGHT_FINISHED, flight_exit, flight->id, NULL, 0u);
		runtime->flight_finish_logged = true;
	}
	run->ok = (atomic_load_explicit(&run->passport->worker_error, memory_order_acquire)
		== false);
	return NULL;
}

void arrival_simulation_config_default(arrival_simulation_config_t* config) {
	if (config == NULL) return;
	arrival_flight_generator_config_default(&config->flights);
	arrival_passenger_generator_config_t passenger;
	arrival_passenger_generator_config_default(&passenger, config->flights.seed);
	config->release_delay_ticks = passenger.release_start_delay_ticks;
	config->release_window_ticks = passenger.release_window_ticks;
	config->passport = (arrival_passport_config_t){ .lane_count = 6u, .capacity = 60u,
		.mean_service_seconds = 180u, .seed = config->flights.seed };
}

static arrival_simulation_status_e arrival_simulation_run_schedule(
		const arrival_simulation_config_t* config) {
	if ((config == NULL) || (config->flights.flight_count == 0u)
			|| (config->flights.flight_count > ARRIVAL_SIMULATION_MAX_FLIGHTS))
		return ARRIVAL_SIMULATION_INVALID;
	release_order_count = 0u;
	for (uint8_t i = 0u; i < config->flights.flight_count; i++) {
		arrival_runtime_t* runtime = &runtimes[i];
		runtime->flight = &flights[i];
		runtime->flight_event_logged = false;
		runtime->flight_finish_logged = false;
		arrival_passenger_generator_config_t pg;
		arrival_passenger_generator_config_default(&pg, config->flights.seed);
		pg.flight = &flights[i]; pg.passengers = runtime->passengers;
		pg.release_start_delay_ticks = config->release_delay_ticks;
		pg.release_window_ticks = config->release_window_ticks;
		if (arrival_passenger_generator_init(&pg) != ARRIVAL_PASSENGER_GENERATOR_STATUS_OK)
			return ARRIVAL_SIMULATION_INVALID;
		for (uint8_t p = 0u; p < flights[i].passenger_count; p++)
			release_order[release_order_count++].passenger = &runtime->passengers[p];
	}
	arrival_release_order_sort();
	if (config->passport.mean_service_seconds == 0u) return ARRIVAL_SIMULATION_INVALID;
	uint64_t latest_release = 0u;
	uint64_t international_passengers = 0u;
	for (uint8_t i = 0u; i < config->flights.flight_count; i++) {
		const uint64_t release = (uint64_t)flights[i].touchdown_tick
			+ (uint64_t)config->release_delay_ticks
			+ (uint64_t)config->release_window_ticks - 1u;
		if (release > latest_release) latest_release = release;
		if (flights[i].category == ARRIVAL_FLIGHT_INTERNATIONAL)
			international_passengers += (uint64_t)flights[i].passenger_count;
	}
	const uint64_t service_ticks_per_passenger =
		((uint64_t)config->passport.mean_service_seconds * 10u) + 1u;
	if (latest_release + (international_passengers * service_ticks_per_passenger)
			> UINT32_MAX) return ARRIVAL_SIMULATION_INVALID;
	if (!arrival_passport_init(&shared_passport, &config->passport))
		return ARRIVAL_SIMULATION_INVALID;
	if (!arrival_passport_start(&shared_passport)) {
		arrival_passport_deinit(&shared_passport);
		return ARRIVAL_SIMULATION_INVALID;
	}
	dispatcher = (arrival_dispatch_t){
		.passport = &shared_passport, .flight_count = config->flights.flight_count, .ok = false,
	};
	bool ok = (pthread_create(&dispatcher_thread, NULL, arrival_dispatch_worker, &dispatcher) == 0);
	if (ok) {
		(void)pthread_join(dispatcher_thread, NULL);
		ok = dispatcher.ok;
	}
	arrival_passport_stop(&shared_passport);
	arrival_passport_deinit(&shared_passport);
	for (uint8_t i = 0u; i < config->flights.flight_count; i++) {
		arrival_runtime_t* runtime = &runtimes[i];
		if (!runtime->flight_event_logged) {
			event_write(EVENT_LOG_ARRIVAL_FLIGHT_CREATED, runtime->flight->touchdown_tick,
				runtime->flight->id, NULL, 0u);
			runtime->flight_event_logged = true;
		}
		for (uint8_t p = 0u; p < runtime->flight->passenger_count; p++) {
			arrival_passenger_t* passenger = &runtime->passengers[p];
			if (!passenger->created_event_logged) {
				event_write(EVENT_LOG_ARRIVAL_PASSENGER_CREATED,
					runtime->flight->touchdown_tick, runtime->flight->id, passenger, 0u);
				passenger->created_event_logged = true;
			}
			if (passenger->state != ARRIVAL_PASSENGER_EXITED) {
				passenger->state = ARRIVAL_PASSENGER_UNFINISHED;
				if (!passenger->unfinished_event_logged) {
					event_write(EVENT_LOG_ARRIVAL_PASSENGER_UNFINISHED, clock_get_tick_count(),
						runtime->flight->id, passenger, 0u);
					passenger->unfinished_event_logged = true;
				}
				ok = false;
			}
		}
		if (!runtime->flight_finish_logged)
			event_write(EVENT_LOG_ARRIVAL_FLIGHT_FINISHED, clock_get_tick_count(),
				runtime->flight->id, NULL, 0u);
	}
	return ok ? ARRIVAL_SIMULATION_OK : ARRIVAL_SIMULATION_THREAD_ERROR;
}

arrival_simulation_status_e arrival_simulation_run(const arrival_simulation_config_t* config) {
	if ((config == NULL) || (config->flights.flight_count == 0u)
			|| (config->flights.flight_count > ARRIVAL_SIMULATION_MAX_FLIGHTS))
		return ARRIVAL_SIMULATION_INVALID;
	if (arrival_flight_generator_generate(&config->flights, flights,
			ARRIVAL_SIMULATION_MAX_FLIGHTS) != ARRIVAL_FLIGHT_GENERATOR_STATUS_OK)
		return ARRIVAL_SIMULATION_SCHEDULE_ERROR;
	return arrival_simulation_run_schedule(config);
}

static void arrival_flights_sort(uint8_t count) {
	for (uint8_t i = 1u; i < count; i++) {
		const arrival_flight_t value = flights[i];
		uint8_t j = i;
		while ((j > 0u) && ((flights[j - 1u].touchdown_tick > value.touchdown_tick)
				|| ((flights[j - 1u].touchdown_tick == value.touchdown_tick)
					&& (flights[j - 1u].id > value.id)))) {
			flights[j] = flights[j - 1u];
			j--;
		}
		flights[j] = value;
	}
}

arrival_simulation_status_e arrival_simulation_run_on_blocks(
		const arrival_simulation_config_t* config, const on_block_event_t* events,
		uint8_t event_count) {
	if ((config == NULL) || (events == NULL) || (event_count == 0u)
			|| (event_count > ARRIVAL_SIMULATION_MAX_FLIGHTS))
		return ARRIVAL_SIMULATION_INVALID;

	arrival_simulation_config_t integrated = *config;
	integrated.flights.flight_count = event_count;
	if (arrival_flight_generator_generate(&integrated.flights, flights,
			ARRIVAL_SIMULATION_MAX_FLIGHTS) != ARRIVAL_FLIGHT_GENERATOR_STATUS_OK)
		return ARRIVAL_SIMULATION_SCHEDULE_ERROR;

	bool seen[UINT8_MAX + 1u] = {false};
	for (uint8_t i = 0u; i < event_count; i++) {
		const on_block_event_t* event = &events[i];
		if ((event->passenger_count == 0u)
				|| (event->passenger_count > ARRIVAL_MAX_PASSENGERS_PER_FLIGHT)
				|| seen[event->flight_id]) return ARRIVAL_SIMULATION_INVALID;
		seen[event->flight_id] = true;
		const uint64_t bags_ready = (uint64_t)event->tick
			+ (uint64_t)integrated.flights.bags_delay_ticks;
		if (bags_ready > UINT32_MAX) return ARRIVAL_SIMULATION_INVALID;
		flights[i].id = event->flight_id;
		flights[i].passenger_count = event->passenger_count;
		flights[i].touchdown_tick = event->tick;
		flights[i].bags_ready_tick = (tick_t)bags_ready;
	}
	arrival_flights_sort(event_count);
	return arrival_simulation_run_schedule(&integrated);
}
