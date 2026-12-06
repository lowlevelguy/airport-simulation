#include <assert.h>

#include "boarding_timeline.h"
#include "clock.h"
#include "gate_waiting_area.h"


/* Private functions -----------------------------------------------------------------------------*/
/**
 * @brief Returns ticks from @p now to @p target within the configured simulation horizon.
 */
static int32_t boarding_ticks_until(tick_t target, tick_t now) {
	return (int32_t)target - (int32_t)now;
}

/**
 * @brief Sorts the small fixed-capacity join schedule in ascending tick order.
 */
static void boarding_sort_join_times(boarding_timeline_t* timeline) {
	for (uint8_t i = 1u; i < timeline->join_count; i++) {
		const tick_t join_time = timeline->join_times[i];
		uint8_t j = i;
		while ((j > 0u) && (timeline->join_times[j - 1u] > join_time)) {
			timeline->join_times[j] = timeline->join_times[j - 1u];
			j--;
		}
		timeline->join_times[j] = join_time;
	}
}

/**
 * @brief Waits until @p target_tick, returning false if the clock rejects an alarm.
 */
static bool boarding_wait_until(tick_t target_tick) {
	for (;;) {
		const int32_t ticks = boarding_ticks_until(target_tick, clock_get_tick_count());
		if (ticks <= 0) {
			return true;
		}

		if (clock_set_alarm((tick_t)ticks) != CLOCK_STATUS_OK) {
			return false;
		}
	}
}

/**
 * @brief Returns true once the scheduled gate-close tick has been reached.
 */
static bool boarding_gate_is_closed(const boarding_timeline_t* timeline) {
	const tick_t close_tick = (tick_t)(timeline->flight->departure_time -
			STAGE_GATE_CLOSES_T_MINUS_TICKS);
	return boarding_ticks_until(close_tick, clock_get_tick_count()) <= 0;
}

/**
 * @brief Marks one passenger missed at the gate and updates the timeline's result count.
 */
static void boarding_mark_missed(boarding_timeline_t* timeline) {
	flight_record_missed_at_gate(timeline->flight);
	timeline->missed_count++;
}

/**
 * @brief Removes all passengers remaining in a closed area and records each as gate-missed.
 */
static bool boarding_drain_closed_area(boarding_timeline_t* timeline) {
	for (;;) {
		const passenger_t* passenger = NULL;
		bool area_closed = false;
		const gate_waiting_area_status_e status = gate_waiting_area_take_random(
				&timeline->flight->gate_waiting_area,
				&timeline->flight->random_generator, &passenger, &area_closed);
		if (status == GATE_WAITING_AREA_STATUS_CLOSED) {
			return true;
		}
		if ((status != GATE_WAITING_AREA_STATUS_OK) || (area_closed == false)
				|| (passenger == NULL)) {
			return false;
		}
		boarding_mark_missed(timeline);
	}
}

/**
 * @brief Cancels pending joins, closes the area and accounts for its remaining passengers.
 */
static boarding_timeline_status_e boarding_cancel(boarding_timeline_t* timeline,
		uint8_t first_cancelled_join, const passenger_t* current_passenger) {
	atomic_store_explicit(&timeline->close_requested, true, memory_order_relaxed);
	if (current_passenger != NULL) {
		boarding_mark_missed(timeline);
	}
	timeline->cancelled_join_count = (uint8_t)(timeline->join_count -
			first_cancelled_join);
	gate_waiting_area_close(&timeline->flight->gate_waiting_area);
	if (boarding_drain_closed_area(timeline) == false) {
		return BOARDING_TIMELINE_STATUS_INVALID;
	}
	return BOARDING_TIMELINE_STATUS_CLOSED;
}

/**
 * @brief Puts a removed passenger back if routing cannot complete for a non-close error.
 */
static bool boarding_return_passenger(boarding_timeline_t* timeline,
		const passenger_t* passenger) {
	const gate_waiting_area_status_e status = gate_waiting_area_add(
			&timeline->flight->gate_waiting_area, passenger);
	if (status == GATE_WAITING_AREA_STATUS_CLOSED) {
		boarding_mark_missed(timeline);
		return true;
	}
	return status == GATE_WAITING_AREA_STATUS_OK;
}

/**
 * @brief Runs the prebuilt join schedule on the timeline worker thread.
 */
static void* boarding_timeline_worker(void* params) {
	boarding_timeline_t* timeline = params;
	assert(timeline != NULL);

	timeline->result = BOARDING_TIMELINE_STATUS_OK;
	for (uint8_t i = 0u; i < timeline->join_count; i++) {
		if ((atomic_load_explicit(&timeline->close_requested, memory_order_relaxed) == true)
				|| (boarding_gate_is_closed(timeline) == true)) {
			timeline->result = boarding_cancel(timeline, i, NULL);
			return NULL;
		}
		if (boarding_wait_until(timeline->join_times[i]) == false) {
			timeline->result = BOARDING_TIMELINE_STATUS_CLOCK_ERROR;
			return NULL;
		}
		if ((atomic_load_explicit(&timeline->close_requested, memory_order_relaxed) == true)
				|| (boarding_gate_is_closed(timeline) == true)) {
			timeline->result = boarding_cancel(timeline, i, NULL);
			return NULL;
		}

		const passenger_t* passenger = NULL;
		bool area_closed = false;
		gate_waiting_area_status_e take_status = gate_waiting_area_take_random(
				&timeline->flight->gate_waiting_area,
				&timeline->flight->random_generator, &passenger, &area_closed);
		if (take_status == GATE_WAITING_AREA_STATUS_CLOSED) {
			timeline->result = boarding_cancel(timeline, i, NULL);
			return NULL;
		}
		if ((take_status != GATE_WAITING_AREA_STATUS_OK) || (passenger == NULL)) {
			timeline->result = BOARDING_TIMELINE_STATUS_INVALID;
			return NULL;
		}
		if ((area_closed == true) || (boarding_gate_is_closed(timeline) == true)) {
			timeline->result = boarding_cancel(timeline, i, passenger);
			return NULL;
		}

		for (;;) {
			const router_status_e route_status = timeline->gate_stage->router(
					timeline->gate_stage, passenger, NULL);
			if (route_status == ROUTER_STATUS_OK) {
				timeline->joined_count++;
				break;
			}
			if (route_status == ROUTER_STATUS_INVALID) {
				if (boarding_return_passenger(timeline, passenger) == false) {
					timeline->result = BOARDING_TIMELINE_STATUS_INVALID;
					return NULL;
				}
				timeline->result = BOARDING_TIMELINE_STATUS_ROUTER_ERROR;
				return NULL;
			}

			if ((atomic_load_explicit(&timeline->close_requested,
						memory_order_relaxed) == true)
					|| (boarding_gate_is_closed(timeline) == true)) {
				timeline->result = boarding_cancel(timeline, i, passenger);
				return NULL;
			}
			if (clock_set_alarm(1u) != CLOCK_STATUS_OK) {
				if (boarding_return_passenger(timeline, passenger) == false) {
					timeline->result = BOARDING_TIMELINE_STATUS_INVALID;
					return NULL;
				}
				timeline->result = BOARDING_TIMELINE_STATUS_CLOCK_ERROR;
				return NULL;
			}
		}
	}

	return NULL;
}


/* Public functions ------------------------------------------------------------------------------*/
boarding_timeline_status_e boarding_timeline_init(boarding_timeline_t* timeline,
		flight_t* flight, stage_t* target_stage) {
	if ((timeline == NULL) || (flight == NULL) || (target_stage == NULL)
			|| (target_stage->router == NULL)
			|| (flight->gate_slot >= target_stage->lane_count)
			|| (flight->registrations_count > GATE_WAITING_AREA_CAPACITY)
			|| (flight->departure_time < STAGE_BOARDING_ARRIVALS_OPEN_T_MINUS_TICKS)) {
		return BOARDING_TIMELINE_STATUS_INVALID;
	}

	timeline->flight = flight;
	timeline->gate_stage = target_stage;
	timeline->join_count = flight->registrations_count;
	timeline->joined_count = 0u;
	timeline->missed_count = 0u;
	timeline->cancelled_join_count = 0u;
	atomic_init(&timeline->close_requested, false);
	timeline->started = false;
	timeline->result = BOARDING_TIMELINE_STATUS_OK;

	const tick_t early_start = (tick_t)(flight->departure_time -
			STAGE_BOARDING_ARRIVALS_OPEN_T_MINUS_TICKS);
	const tick_t early_span = (tick_t)(STAGE_BOARDING_ARRIVALS_OPEN_T_MINUS_TICKS -
			STAGE_BOARDING_OPENS_T_MINUS_TICKS);
	const tick_t trickle_start = (tick_t)(flight->departure_time -
			STAGE_BOARDING_OPENS_T_MINUS_TICKS);
	const tick_t trickle_span = (tick_t)(STAGE_BOARDING_OPENS_T_MINUS_TICKS -
			STAGE_GATE_CLOSES_T_MINUS_TICKS);

	for (uint8_t i = 0u; i < timeline->join_count; i++) {
		const bool early_lineup = random_generator_bounded(&flight->random_generator, 3u) < 2u;
		if (early_lineup == true) {
			timeline->join_times[i] = (tick_t)(early_start +
					random_generator_bounded(&flight->random_generator, early_span));
		} else {
			timeline->join_times[i] = (tick_t)(trickle_start +
					random_generator_bounded(&flight->random_generator, trickle_span));
		}
	}
	boarding_sort_join_times(timeline);
	return BOARDING_TIMELINE_STATUS_OK;
}

boarding_timeline_status_e boarding_timeline_start(boarding_timeline_t* timeline) {
	if ((timeline == NULL) || (timeline->flight == NULL) || (timeline->started == true)) {
		return BOARDING_TIMELINE_STATUS_INVALID;
	}

	if (pthread_create(&timeline->thread, NULL, boarding_timeline_worker, timeline) != 0) {
		return BOARDING_TIMELINE_STATUS_THREAD_ERROR;
	}
	timeline->started = true;
	return BOARDING_TIMELINE_STATUS_OK;
}

void boarding_timeline_close(boarding_timeline_t* timeline) {
	assert(timeline != NULL);
	assert(timeline->flight != NULL);

	atomic_store_explicit(&timeline->close_requested, true, memory_order_relaxed);
	gate_waiting_area_close(&timeline->flight->gate_waiting_area);
}

boarding_timeline_status_e boarding_timeline_join(boarding_timeline_t* timeline) {
	if ((timeline == NULL) || (timeline->started == false)) {
		return BOARDING_TIMELINE_STATUS_INVALID;
	}

	if (pthread_join(timeline->thread, NULL) != 0) {
		return BOARDING_TIMELINE_STATUS_THREAD_ERROR;
	}
	timeline->started = false;
	return timeline->result;
}
