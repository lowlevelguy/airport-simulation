#include <stdbool.h>
#include <stddef.h>
#include <pthread.h>

#include "aircraft.h"
#include "arrival_random.h"
#include "arrival_simulation.h"
#include "clock.h"
#include "event_log.h"
#include "log.h"
#include "telemetry.h"
#include "random.h"

typedef struct {
	arrival_flight_t* flight;
	arrival_passenger_t passengers[ARRIVAL_MAX_PASSENGERS_PER_FLIGHT];
	bool flight_event_logged;
	bool flight_finish_logged;
	uint8_t gate;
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

/* Integrated consumer state (exclusive with the standalone run above). */
static const flight_t* consumer_arrivals;
static uint8_t consumer_expected;
static uint8_t consumer_flights_created;
static uint16_t consumer_total_passengers;
static uint16_t consumer_exited_passengers;
static arrival_dispatch_t consumer_dispatch;
static pthread_t consumer_thread;
static bool consumer_started;
static arrival_simulation_status_e consumer_result;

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

arrival_simulation_status_e arrival_simulation_run(const arrival_simulation_config_t* config) {
	if ((config == NULL) || (config->flights.flight_count == 0u)
			|| (config->flights.flight_count > ARRIVAL_SIMULATION_MAX_FLIGHTS))
		return ARRIVAL_SIMULATION_INVALID;
	release_order_count = 0u;
	if (arrival_flight_generator_generate(&config->flights, flights,
			ARRIVAL_SIMULATION_MAX_FLIGHTS) != ARRIVAL_FLIGHT_GENERATOR_STATUS_OK)
		return ARRIVAL_SIMULATION_SCHEDULE_ERROR;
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
	/* Workload estimate in 64-bit ticks (not a tick_t value): total passport service work,
	 * so the uint32 bound from the original design stands. */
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


/* Integrated consumer: arriving passengers driven by aircraft on-block events --------------*/
static pthread_mutex_t consumer_abort_mutex = PTHREAD_MUTEX_INITIALIZER;
static bool consumer_abort_requested;

static arrival_runtime_t* consumer_runtime_of(const arrival_flight_t* flight) {
	for (uint8_t i = 0u; i < consumer_flights_created; i++) {
		if (runtimes[i].flight == flight) {
			return &runtimes[i];
		}
	}
	return NULL;
}

static bool consumer_insert_release(arrival_passenger_t* passenger) {
	if (release_order_count >= ARRIVAL_SIMULATION_MAX_FLIGHTS
			* ARRIVAL_MAX_PASSENGERS_PER_FLIGHT) {
		return false;
	}
	uint16_t i = release_order_count;

	while ((i > 0u) && ((release_order[i - 1u].passenger->release_tick
			> passenger->release_tick)
			|| ((release_order[i - 1u].passenger->release_tick == passenger->release_tick)
				&& (release_order[i - 1u].passenger->id > passenger->id)))) {
		release_order[i] = release_order[i - 1u];
		i--;
	}
	release_order[i] = (arrival_release_entry_t){.passenger = passenger};
	release_order_count++;
	return true;
}

static void consumer_telemetry(telemetry_status_e status) {
	if (status != TELEMETRY_STATUS_OK) {
		LOG_ERROR("arriving passenger telemetry not recorded (status %u)", (unsigned)status);
	}
}

static bool consumer_init_flight(const on_block_event_t* event) {
	uint8_t passenger_count = 0u;
	uint8_t gate = 0u;
	tick_t scheduled_touchdown = 0u;

	for (uint8_t i = 0u; i < consumer_expected; i++) {
		if (consumer_arrivals[i].id == event->flight_id) {
			passenger_count = consumer_arrivals[i].registrations_count;
			scheduled_touchdown = consumer_arrivals[i].departure_time;
			gate = consumer_arrivals[i].lane_group_idx;
		}
	}
	if ((passenger_count == 0u) || (consumer_flights_created >= consumer_expected)) {
		return false;
	}

	random_stream_t category_stream;
	random_stream_init(&category_stream, arrival_random_seed(1u,
		ARRIVAL_RANDOM_DOMAIN_CATEGORY, event->flight_id, 0u));
	/* Anchor the passenger timeline to the scheduled landing tick, not the publish tick:
	 * releases and bags are planned from the schedule (as in the standalone mode), while
	 * creation still waits for the actual on-block event. The publish tick can be far ahead
	 * of the schedule under a substituted clock, which must not overflow these guards. */
	const tick_t bags_ready = (tick_t)((uint64_t)scheduled_touchdown
		+ (uint64_t)SIMULATION_MS_TO_TICKS(
			ARRIVAL_DEFAULT_BAGS_DELAY_MINUTES * 60u * 1000u));
	if (bags_ready < scheduled_touchdown) {
		return false;
	}

	arrival_runtime_t* runtime = &runtimes[consumer_flights_created];
	arrival_flight_t* flight = &flights[consumer_flights_created];

	*flight = (arrival_flight_t){
		.id = event->flight_id,
		.passenger_count = passenger_count,
		.category = (random_stream_uniform_uint(&category_stream, 100u)
			< ARRIVAL_DEFAULT_INTERNATIONAL_PERCENT)
			? ARRIVAL_FLIGHT_INTERNATIONAL : ARRIVAL_FLIGHT_DOMESTIC,
		.touchdown_tick = scheduled_touchdown,
		.bags_ready_tick = bags_ready,
	};
	runtime->flight = flight;
	runtime->gate = gate;
	runtime->flight_event_logged = false;
	runtime->flight_finish_logged = false;

	arrival_passenger_generator_config_t pg;
	arrival_passenger_generator_config_default(&pg, 1u);
	pg.flight = flight;
	pg.passengers = runtime->passengers;
	if (arrival_passenger_generator_init(&pg) != ARRIVAL_PASSENGER_GENERATOR_STATUS_OK) {
		return false;
	}

	event_write(EVENT_LOG_ARRIVAL_FLIGHT_CREATED, flight->touchdown_tick, flight->id, NULL, 0u);
	runtime->flight_event_logged = true;
	for (uint8_t p = 0u; p < flight->passenger_count; p++) {
		event_write(EVENT_LOG_ARRIVAL_PASSENGER_CREATED, flight->touchdown_tick, flight->id,
			&runtime->passengers[p], 0u);
		runtime->passengers[p].created_event_logged = true;
		consumer_telemetry(telemetry_arrival_passenger_created(&runtime->passengers[p]));
		if (consumer_insert_release(&runtime->passengers[p]) == false) {
			return false;
		}
	}
	consumer_total_passengers = (uint16_t)(consumer_total_passengers + passenger_count);
	consumer_flights_created++;
	return true;
}

static void* arrival_consumer_worker(void* context) {
	(void)context;
	arrival_dispatch_t* run = &consumer_dispatch;
	bool ok = true;
	arrival_simulation_status_e result = ARRIVAL_SIMULATION_OK;

	while ((ok == true)
			&& !((consumer_flights_created == consumer_expected)
				&& (consumer_exited_passengers == consumer_total_passengers))) {
		pthread_mutex_lock(&consumer_abort_mutex);
		const bool abort_requested = consumer_abort_requested;
		pthread_mutex_unlock(&consumer_abort_mutex);
		if (abort_requested == true) {
			ok = false;
			result = ARRIVAL_SIMULATION_THREAD_ERROR;
			break;
		}

		on_block_event_t event = {0};
		while (aircraft_on_block_next(&event) == true) {
			if (consumer_init_flight(&event) == false) {
				ok = false;
				result = ARRIVAL_SIMULATION_THREAD_ERROR;
				break;
			}
		}
		if (ok == false) {
			break;
		}

		const tick_t now = clock_get_tick_count();
		/* State-driven, not index-driven: passengers are inserted into the sorted release
		 * array as flights land, possibly behind entries already processed, so an index
		 * pointer would skip them. CREATED is the unprocessed marker. */
		for (uint16_t i = 0u; i < release_order_count; i++) {
			arrival_passenger_t* passenger = release_order[i].passenger;

			if (passenger->state != ARRIVAL_PASSENGER_CREATED) {
				continue;
			}
			if (passenger->release_tick > now) {
				break;
			}
			passenger->state = ARRIVAL_PASSENGER_RELEASED;
			event_write(EVENT_LOG_ARRIVAL_PASSENGER_RELEASED, passenger->release_tick,
				passenger->flight->id, passenger, 0u);
			{
				arrival_runtime_t* runtime = consumer_runtime_of(passenger->flight);

				consumer_telemetry(telemetry_arrival_passenger_moved(passenger,
					GUI_STAGE_DEPLANE, (runtime != NULL) ? runtime->gate : 0u));
			}
			if (passenger->flight->category == ARRIVAL_FLIGHT_INTERNATIONAL) {
				uint8_t lane = 0u;

				if (arrival_passport_submit_at(&shared_passport, passenger,
						passenger->release_tick, &lane) == false) {
					ok = false;
					result = ARRIVAL_SIMULATION_THREAD_ERROR;
					break;
				}
				consumer_telemetry(telemetry_arrival_passenger_moved(passenger,
					GUI_STAGE_PASSPORT, lane));
			}
		}
		if (ok == false) {
			break;
		}

		for (uint16_t i = 0u; i < release_order_count; i++) {
			arrival_passenger_t* passenger = release_order[i].passenger;
			bool due = false;
			tick_t exit_tick = passenger->flight->bags_ready_tick;

			if (passenger->state == ARRIVAL_PASSENGER_EXITED) {
				continue;
			}
			if (passenger->flight->category == ARRIVAL_FLIGHT_INTERNATIONAL) {
				if ((passenger->state == ARRIVAL_PASSENGER_QUEUED)
						|| (passenger->state == ARRIVAL_PASSENGER_SERVING)
						|| (passenger->state == ARRIVAL_PASSENGER_PASSPORT_DONE)) {
					exit_tick = (passenger->passport_exit_tick
							> passenger->flight->bags_ready_tick)
						? passenger->passport_exit_tick
						: passenger->flight->bags_ready_tick;
					due = (now >= exit_tick);
				}
			} else {
				due = (now >= exit_tick);
			}
			if (due == false) {
				continue;
			}
			if ((passenger->flight->category == ARRIVAL_FLIGHT_INTERNATIONAL)
					&& (arrival_passport_wait_complete(&shared_passport, passenger)
						== false)) {
				ok = false;
				result = ARRIVAL_SIMULATION_THREAD_ERROR;
				break;
			}

			passenger->terminal_exit_tick = exit_tick;
			passenger->state = ARRIVAL_PASSENGER_EXITED;
			event_write(EVENT_LOG_ARRIVAL_PASSENGER_EXITED, exit_tick,
				passenger->flight->id, passenger, 0u);
			consumer_telemetry(telemetry_arrival_passenger_removed(passenger));
			consumer_exited_passengers++;

			arrival_runtime_t* runtime = consumer_runtime_of(passenger->flight);
			bool flight_done = (runtime != NULL);

			for (uint8_t p = 0u; (runtime != NULL) && (p < passenger->flight->passenger_count);
					p++) {
				if (runtime->passengers[p].state != ARRIVAL_PASSENGER_EXITED) {
					flight_done = false;
				}
			}
			if ((flight_done == true) && (runtime->flight_finish_logged == false)) {
				tick_t flight_exit = passenger->flight->touchdown_tick;

				for (uint8_t p = 0u; p < passenger->flight->passenger_count; p++) {
					if (runtime->passengers[p].terminal_exit_tick > flight_exit) {
						flight_exit = runtime->passengers[p].terminal_exit_tick;
					}
				}
				event_write(EVENT_LOG_ARRIVAL_FLIGHT_FINISHED, flight_exit,
					passenger->flight->id, NULL, 0u);
				runtime->flight_finish_logged = true;
			}
		}
		if (ok == false) {
			break;
		}
		if ((consumer_flights_created == consumer_expected)
				&& (consumer_exited_passengers == consumer_total_passengers)) {
			break;
		}
		/* Wait until the next due tick (release or exit), not one tick at a time: polling
		 * per tick rescans every passenger per tick. With nothing pending, poll on a short
		 * stride for the next on-block event. All waits are absolute deadlines, since due
		 * times are tick values and a duration alarm need not advance a substituted clock. */
		tick_t wake = (tick_t)UINT16_MAX;
		bool have_due = false;

		for (uint16_t i = 0u; i < release_order_count; i++) {
			const arrival_passenger_t* pending = release_order[i].passenger;
			tick_t due = 0u;
			bool has_due = true;

			if (pending->state == ARRIVAL_PASSENGER_CREATED) {
				due = pending->release_tick;
			} else if (pending->state == ARRIVAL_PASSENGER_EXITED) {
				has_due = false;
			} else if (pending->flight->category == ARRIVAL_FLIGHT_INTERNATIONAL) {
				due = (pending->passport_exit_tick > pending->flight->bags_ready_tick)
					? pending->passport_exit_tick : pending->flight->bags_ready_tick;
			} else {
				due = pending->flight->bags_ready_tick;
			}
			if ((has_due == true) && ((have_due == false) || (due < wake))) {
				wake = due;
				have_due = true;
			}
		}
		if (have_due == false) {
			const uint32_t idle_wake = (uint32_t)now + 100u;

			wake = (idle_wake > (uint32_t)UINT16_MAX) ? (tick_t)UINT16_MAX : (tick_t)idle_wake;
		} else if (wake <= now) {
			wake = (now < (tick_t)UINT16_MAX) ? (tick_t)(now + 1u) : now;
		}

		if (clock_set_alarm_until(wake) != CLOCK_STATUS_OK) {
			ok = false;
			result = ARRIVAL_SIMULATION_CLOCK_ERROR;
		}
	}

	run->ok = ok && (atomic_load_explicit(&shared_passport.worker_error,
		memory_order_acquire) == false);
	if ((run->ok == false) && (result == ARRIVAL_SIMULATION_OK)) {
		result = ARRIVAL_SIMULATION_THREAD_ERROR;
	}
	consumer_result = result;
	return NULL;
}

arrival_simulation_status_e arrival_simulation_consumer_start(const flight_t* arrivals,
		uint8_t expected_flights) {
	if ((arrivals == NULL) || (expected_flights == 0u)
			|| (expected_flights > ARRIVAL_SIMULATION_MAX_FLIGHTS)) {
		return ARRIVAL_SIMULATION_INVALID;
	}

	consumer_arrivals = arrivals;
	consumer_expected = expected_flights;
	consumer_flights_created = 0u;
	consumer_total_passengers = 0u;
	consumer_exited_passengers = 0u;
	release_order_count = 0u;
	consumer_result = ARRIVAL_SIMULATION_OK;
	consumer_abort_requested = false;

	arrival_simulation_config_t config;
	arrival_simulation_config_default(&config);
	if (arrival_passport_init(&shared_passport, &config.passport) == false) {
		return ARRIVAL_SIMULATION_THREAD_ERROR;
	}
	if (arrival_passport_start(&shared_passport) == false) {
		arrival_passport_deinit(&shared_passport);
		return ARRIVAL_SIMULATION_THREAD_ERROR;
	}

	consumer_dispatch = (arrival_dispatch_t){
		.passport = &shared_passport, .flight_count = expected_flights, .ok = false,
	};
	if (pthread_create(&consumer_thread, NULL, arrival_consumer_worker,
			&consumer_dispatch) != 0) {
		arrival_passport_stop(&shared_passport);
		arrival_passport_deinit(&shared_passport);
		return ARRIVAL_SIMULATION_THREAD_ERROR;
	}
	consumer_started = true;
	return ARRIVAL_SIMULATION_OK;
}

arrival_simulation_status_e arrival_simulation_consumer_join(void) {
	if (consumer_started == false) {
		return ARRIVAL_SIMULATION_OK;
	}
	(void)pthread_join(consumer_thread, NULL);
	consumer_started = false;
	arrival_passport_stop(&shared_passport);
	arrival_passport_deinit(&shared_passport);
	return consumer_result;
}

void arrival_simulation_consumer_abort(void) {
	pthread_mutex_lock(&consumer_abort_mutex);
	consumer_abort_requested = true;
	pthread_mutex_unlock(&consumer_abort_mutex);
}
