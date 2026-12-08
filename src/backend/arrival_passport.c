#include <math.h>
#include <stddef.h>
#include <string.h>

#include "arrival_passport.h"
#include "arrival_random.h"
#include "clock.h"
#include "event_log.h"
#include "random.h"

static void arrival_passport_event(event_log_type_e type, arrival_passenger_t* passenger,
		uint8_t lane, tick_t tick) {
	const event_log_record_t record = {
		.tick = tick, .type = type, .passenger_id = passenger->id,
		.flight_id = passenger->flight->id, .stage = EVENT_LOG_STAGE_ARRIVAL_PASSPORT,
		.lane = lane, .has_passenger = true,
	};
	(void)event_log_write(&record);
}

static bool arrival_passport_wait_until(tick_t target) {
	while (clock_get_tick_count() < target) {
		if (clock_set_alarm_until(target) != CLOCK_STATUS_OK) return false;
	}
	return true;
}

static tick_t arrival_passport_service_ticks(const arrival_passport_lane_t* lane,
		const arrival_passenger_t* passenger) {
	const uint32_t seed = arrival_random_seed(lane->seed,
		ARRIVAL_RANDOM_DOMAIN_PASSPORT_SERVICE, passenger->flight->id, passenger->id);
	random_stream_t stream;
	random_stream_init(&stream, seed);
	const float mean_ticks = ((float)lane->mean_seconds * 1000.0f)
		/ (float)SIMULATION_MS_PER_TICK;
	const tick_t duration = (tick_t)ceilf(random_stream_exp(&stream, mean_ticks,
		mean_ticks * 5.0f));
	return (duration == 0u) ? 1u : duration;
}

static void* arrival_passport_server(void* context) {
	arrival_passport_lane_t* lane = context;
	for (;;) {
		pthread_mutex_lock(&lane->mutex);
		while ((QUEUE_SIZE(&lane->queue) == 0u) && (lane->stop == false)) {
			pthread_cond_wait(&lane->available, &lane->mutex);
		}
		if ((lane->stop == true) && (QUEUE_SIZE(&lane->queue) == 0u)) {
			pthread_mutex_unlock(&lane->mutex);
			break;
		}
		arrival_passenger_t* passenger = NULL;
		(void)queue_pop(&lane->queue, &passenger, (uint8_t)sizeof(passenger));
		pthread_cond_broadcast(&lane->available);
		pthread_mutex_unlock(&lane->mutex);

		if (!arrival_passport_wait_until(passenger->passport_service_start_tick)) {
			atomic_store_explicit(&lane->passport->worker_error, true, memory_order_release);
			pthread_mutex_lock(&lane->mutex);
			passenger->state = ARRIVAL_PASSENGER_UNFINISHED;
			pthread_cond_broadcast(&lane->available);
			pthread_mutex_unlock(&lane->mutex);
			continue;
		}
		pthread_mutex_lock(&lane->mutex);
		passenger->state = ARRIVAL_PASSENGER_SERVING;
		pthread_cond_broadcast(&lane->available);
		pthread_mutex_unlock(&lane->mutex);
		arrival_passport_event(EVENT_LOG_ARRIVAL_PASSPORT_SERVICE_START, passenger,
			lane->index, passenger->passport_service_start_tick);
		if (!arrival_passport_wait_until(passenger->passport_exit_tick)) {
			atomic_store_explicit(&lane->passport->worker_error, true, memory_order_release);
			pthread_mutex_lock(&lane->mutex);
			passenger->state = ARRIVAL_PASSENGER_UNFINISHED;
			pthread_cond_broadcast(&lane->available);
			pthread_mutex_unlock(&lane->mutex);
			continue;
		}
		pthread_mutex_lock(&lane->mutex);
		passenger->state = ARRIVAL_PASSENGER_PASSPORT_DONE;
		pthread_cond_broadcast(&lane->available);
		pthread_mutex_unlock(&lane->mutex);
		arrival_passport_event(EVENT_LOG_ARRIVAL_PASSPORT_EXIT, passenger, lane->index,
			passenger->passport_exit_tick);
	}
	return NULL;
}

bool arrival_passport_init(arrival_passport_t* passport,
		const arrival_passport_config_t* config) {
	if ((passport == NULL) || (config == NULL) || (config->lane_count == 0u)
			|| (config->lane_count > ARRIVAL_PASSPORT_MAX_LANES) || (config->capacity == 0u)
			|| (config->capacity > ARRIVAL_PASSPORT_MAX_CAPACITY)
			|| (config->mean_service_seconds == 0u)) return false;
	(void)memset(passport, 0, sizeof(*passport));
	atomic_init(&passport->worker_error, false);
	passport->config = *config;
	if (pthread_mutex_init(&passport->routing_mutex, NULL) != 0) return false;
	passport->routing_mutex_initialized = true;
	for (uint8_t i = 0u; i < config->lane_count; i++) {
		arrival_passport_lane_t* lane = &passport->lanes[i];
		lane->index = i; lane->seed = config->seed;
		lane->mean_seconds = config->mean_service_seconds;
		lane->passport = passport;
		if (pthread_mutex_init(&lane->mutex, NULL) != 0) goto init_failed;
		if (pthread_cond_init(&lane->available, NULL) != 0) {
			pthread_mutex_destroy(&lane->mutex);
			goto init_failed;
		}
		queue_init(&lane->queue, lane->items, (uint8_t)sizeof(arrival_passenger_t*),
			config->capacity);
		passport->initialized_lane_count++;
	}
	passport->initialized = true;
	return true;

init_failed:
	for (uint8_t i = 0u; i < passport->initialized_lane_count; i++) {
		queue_deinit(&passport->lanes[i].queue);
		pthread_cond_destroy(&passport->lanes[i].available);
		pthread_mutex_destroy(&passport->lanes[i].mutex);
	}
	passport->initialized_lane_count = 0u;
	pthread_mutex_destroy(&passport->routing_mutex);
	passport->routing_mutex_initialized = false;
	return false;
}

bool arrival_passport_start(arrival_passport_t* passport) {
	if ((passport == NULL) || (passport->initialized == false)) return false;
	for (uint8_t i = 0u; i < passport->initialized_lane_count; i++) {
		arrival_passport_lane_t* lane = &passport->lanes[i];
		if (pthread_create(&lane->server, NULL, arrival_passport_server, lane) != 0) {
			arrival_passport_stop(passport); return false;
		}
		lane->started = true;
	}
	return true;
}

bool arrival_passport_submit(arrival_passport_t* passport, arrival_passenger_t* passenger,
		uint8_t* selected_lane) {
	return arrival_passport_submit_at(passport, passenger, clock_get_tick_count(), selected_lane);
}

bool arrival_passport_submit_at(arrival_passport_t* passport,
		arrival_passenger_t* passenger, tick_t requested_tick, uint8_t* selected_lane) {
	if ((passport == NULL) || (passenger == NULL) || (selected_lane == NULL)
			|| (passport->initialized == false)) return false;
	pthread_mutex_lock(&passport->routing_mutex);
	tick_t admission_tick = requested_tick;
	uint8_t best = 0u;
	for (;;) {
		uint8_t smallest = UINT8_MAX;
		for (uint8_t i = 0u; i < passport->config.lane_count; i++) {
			arrival_passport_lane_t* lane = &passport->lanes[i];
			while ((lane->planned_wait_count > 0u)
					&& (lane->planned_wait_starts[0] <= admission_tick)) {
				for (uint8_t j = 1u; j < lane->planned_wait_count; j++)
					lane->planned_wait_starts[j - 1u] = lane->planned_wait_starts[j];
				lane->planned_wait_count--;
			}
			if (lane->planned_wait_count < smallest) {
				smallest = lane->planned_wait_count;
				best = i;
			}
		}
		if (smallest < passport->config.capacity) break;
		if (admission_tick == UINT16_MAX) {
			pthread_mutex_unlock(&passport->routing_mutex);
			return false;
		}
		admission_tick++;
		if (!arrival_passport_wait_until(admission_tick)) {
			pthread_mutex_unlock(&passport->routing_mutex);
			return false;
		}
	}

	arrival_passport_lane_t* lane = &passport->lanes[best];
	const uint64_t start_wide = (lane->tail_finish_tick > admission_tick)
		? lane->tail_finish_tick : admission_tick;
	const uint64_t finish_wide = start_wide
		+ (uint64_t)arrival_passport_service_ticks(lane, passenger);
	if ((finish_wide > UINT16_MAX) || ((start_wide > admission_tick)
			&& (lane->planned_wait_count >= passport->config.capacity))) {
		pthread_mutex_unlock(&passport->routing_mutex);
		return false;
	}
	const tick_t service_start = (tick_t)start_wide;
	const tick_t service_finish = (tick_t)finish_wide;
	if (service_start > admission_tick)
		lane->planned_wait_starts[lane->planned_wait_count++] = service_start;
	lane->tail_finish_tick = service_finish;
	passenger->state = ARRIVAL_PASSENGER_QUEUED;
	passenger->passport_entry_tick = admission_tick;
	passenger->passport_service_start_tick = service_start;
	passenger->passport_exit_tick = service_finish;
	passenger->passport_lane = best;

	pthread_mutex_lock(&lane->mutex);
	while ((QUEUE_SIZE(&lane->queue) >= passport->config.capacity) && (lane->stop == false))
		pthread_cond_wait(&lane->available, &lane->mutex);
	if (lane->stop) {
		pthread_mutex_unlock(&lane->mutex);
		pthread_mutex_unlock(&passport->routing_mutex);
		return false;
	}
	(void)queue_push(&lane->queue, &passenger, (uint8_t)sizeof(passenger));
	arrival_passport_event(EVENT_LOG_ARRIVAL_PASSPORT_ENTRY, passenger, best, admission_tick);
	pthread_cond_signal(&lane->available);
	pthread_mutex_unlock(&lane->mutex);
	pthread_mutex_unlock(&passport->routing_mutex);
	*selected_lane = best;
	return true;
}

bool arrival_passport_wait_complete(arrival_passport_t* passport,
		arrival_passenger_t* passenger) {
	if ((passport == NULL) || (passenger == NULL)
			|| (passenger->passport_lane >= passport->config.lane_count)) return false;
	arrival_passport_lane_t* lane = &passport->lanes[passenger->passport_lane];
	pthread_mutex_lock(&lane->mutex);
	while ((passenger->state != ARRIVAL_PASSENGER_PASSPORT_DONE)
			&& (atomic_load_explicit(&passport->worker_error, memory_order_acquire) == false))
		pthread_cond_wait(&lane->available, &lane->mutex);
	const bool completed = (passenger->state == ARRIVAL_PASSENGER_PASSPORT_DONE);
	pthread_mutex_unlock(&lane->mutex);
	return completed;
}

void arrival_passport_stop(arrival_passport_t* passport) {
	if ((passport == NULL) || (passport->initialized == false)) return;
	for (uint8_t i = 0u; i < passport->initialized_lane_count; i++) {
		arrival_passport_lane_t* lane = &passport->lanes[i];
		pthread_mutex_lock(&lane->mutex); lane->stop = true;
		pthread_cond_broadcast(&lane->available); pthread_mutex_unlock(&lane->mutex);
	}
	for (uint8_t i = 0u; i < passport->config.lane_count; i++) {
		arrival_passport_lane_t* lane = &passport->lanes[i];
		if (lane->started) { (void)pthread_join(lane->server, NULL); lane->started = false; }
	}
}

void arrival_passport_deinit(arrival_passport_t* passport) {
	if ((passport == NULL) || (passport->initialized == false)) return;
	arrival_passport_stop(passport);
	for (uint8_t i = 0u; i < passport->config.lane_count; i++) {
		queue_deinit(&passport->lanes[i].queue);
		pthread_cond_destroy(&passport->lanes[i].available);
		pthread_mutex_destroy(&passport->lanes[i].mutex);
	}
	if (passport->routing_mutex_initialized) {
		pthread_mutex_destroy(&passport->routing_mutex);
		passport->routing_mutex_initialized = false;
	}
	passport->initialized_lane_count = 0u;
	passport->initialized = false;
}
