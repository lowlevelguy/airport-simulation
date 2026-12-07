#include <assert.h>
#include <stdatomic.h>
#include <stddef.h>
#include <stdint.h>

#include "gate.h"
#include "log.h"
#include "random.h"
#include "telemetry.h"


/* Macros ----------------------------------------------------------------------------------------*/
#define STAGE_GATE_LANE_COUNT	(STAGE_GATES_COUNT)

#ifndef BUILD_TESTING
#define STATIC static
#else
#define STATIC
#endif


/* Private variables -----------------------------------------------------------------------------*/
static lane_t gate_lanes[STAGE_GATE_LANE_COUNT];

// Queues carry pointers so passenger objects are created once and never copied.
static passenger_t* gate_lane_buffers[STAGE_GATE_LANE_COUNT][STAGE_LANE_CAPACITY];

static gate_t gate_waiting_areas[STAGE_GATES_COUNT];
static pthread_t gate_feeder_threads[STAGE_GATES_COUNT];
static bool gate_feeder_started[STAGE_GATES_COUNT];


/* Private functions -----------------------------------------------------------------------------*/
/**
 * @brief Returns the gate waiting area assigned to a flight's group index.
 */
static gate_t* gate_area_for(const flight_t* flight) {
	assert(flight != NULL);
	assert(flight->lane_group_idx < STAGE_GATES_COUNT);

	return &gate_waiting_areas[flight->lane_group_idx];
}

/**
 * @brief Initialises an empty gate waiting area.
 */
static void gate_area_init(gate_t* gate) {
	assert(gate != NULL);

	queue_init(&gate->queue, gate->slots, sizeof(passenger_t*), GATE_CAPACITY);
	pthread_mutex_init(&gate->mutex, NULL);
}

#ifdef BUILD_TESTING
/**
 * @brief Releases @p gate's queue and mutex.
 */
static void gate_area_deinit(gate_t* gate) {
	assert(gate != NULL);

	queue_deinit(&gate->queue);
	pthread_mutex_destroy(&gate->mutex);
}
#endif /* BUILD_TESTING */

STATIC queue_status_e gate_take(flight_t* flight, passenger_t** passenger) {
	assert(flight != NULL);
	assert(passenger != NULL);

	gate_t* gate = gate_area_for(flight);
	pthread_mutex_lock(&gate->mutex);
	queue_status_e status = queue_pop(&gate->queue, passenger, sizeof(passenger_t*));
	pthread_mutex_unlock(&gate->mutex);

	return status;
}

#ifdef BUILD_TESTING
uint8_t gate_size(const flight_t* flight) {
	return QUEUE_SIZE(&gate_area_for(flight)->queue);
}
#endif /* BUILD_TESTING */

/**
 * @brief Shuffles @p flight's waiting passengers in place.
 *
 * @note The feeder is the only popper, but the live elements need not start at index 0 once the
 * waiting area has served an earlier flight, so the window is permuted across the ring wrap.
 */
STATIC void gate_shuffle(flight_t* flight) {
	assert(flight != NULL);

	gate_t* gate = gate_area_for(flight);
	pthread_mutex_lock(&gate->mutex);

	uint8_t count = QUEUE_SIZE(&gate->queue);
	if (count > 1u) {
		passenger_t** slots = gate->queue.ring_buffer;
		passenger_t* staging[GATE_CAPACITY];
		const uint8_t capacity = gate->queue.ring_capacity;

		for (uint8_t i = 0u; i < count; i++) {
			staging[i] = slots[(gate->queue.pop_idx + i) % capacity];
		}

		random_permute_fisher_yates(staging, sizeof(passenger_t*), count);

		for (uint8_t i = 0u; i < count; i++) {
			slots[(gate->queue.pop_idx + i) % capacity] = staging[i];
		}
	}

	pthread_mutex_unlock(&gate->mutex);
}

STATIC void gate_abandon(flight_t* flight) {
	assert(flight != NULL);

	passenger_t* passenger = NULL;
	while (gate_take(flight, &passenger) == QUEUE_STATUS_OK) {
		passenger_abandon(passenger, false);
	}
}

/**
 * @brief Gate server: waits for the T-40 boarding window, serves, then releases the passenger.
 */
static void* gate_server(void* params) {
	lane_t* lane = (lane_t*)params;
	assert(lane != NULL);

	passenger_t* passenger = NULL;
	while (lane_take_passenger(lane, &passenger) == true) {
		int64_t remaining = (int64_t)passenger->flight->departure_time -
			(int64_t)clock_get_tick_count();
		switch (stage_phase(remaining, STAGE_BOARDING_OPENS_T_MINUS_TICKS,
				STAGE_GATE_CLOSES_T_MINUS_TICKS)) {
			case STAGE_PHASE_BEFORE_WINDOW: {
				tick_t opens_at = (tick_t)((int64_t)passenger->flight->departure_time -
					(int64_t)STAGE_BOARDING_OPENS_T_MINUS_TICKS);
				clock_status_e status = clock_set_alarm_until(opens_at);
				assert(status == CLOCK_STATUS_OK);
				(void)status;
				break;
			}
			case STAGE_PHASE_AFTER_WINDOW:
				passenger_abandon(passenger, false);
				continue;
			case STAGE_PHASE_IN_WINDOW:
				break;
			default:
				assert(false);
				break;
		}

		const tick_t service = lane_serve(lane);
		telemetry_require_ok(telemetry_passenger_removed(passenger,
			EVENT_LOG_BOARDED), "passenger boarding");
		LOG_INFO("passenger %u boarded flight %u after %u ticks of service",
			(unsigned)passenger->id, (unsigned)passenger->flight->id, (unsigned)service);
	}

	return NULL;
}

/**
 * @brief Returns @p ticks before @p from, clamped at zero instead of wrapping @c tick_t.
 */
static tick_t deadline_before(tick_t from, tick_t ticks) {
	int64_t value = (int64_t)from - (int64_t)ticks;
	return (value > 0) ? (tick_t)value : 0u;
}

/**
 * @brief Gate feeder: shuffles the waiting area at T-50, then acts as an arrival generator until
 * T-15, sampling the §5.4 boarding rate to move the next waiting passenger into the gate lane.
 */
static void* gate_feeder_thread(void* params) {
	flight_t* flight = (flight_t*)params;
	assert(flight != NULL);

	tick_t departure = flight->departure_time;
	tick_t lineup_at = deadline_before(departure, STAGE_BOARDING_LINEUP_STARTS_T_MINUS_TICKS);
	if (lineup_at > clock_get_tick_count()) {
		clock_status_e status = clock_set_alarm_until(lineup_at);
		assert(status == CLOCK_STATUS_OK);
		(void)status;
	}

	gate_shuffle(flight);
	LOG_DEBUG("gate feeder: flight %u shuffled %u waiting passengers",
		(unsigned)flight->id, (unsigned)QUEUE_SIZE(&gate_area_for(flight)->queue));

	if (flight->registrations_count > 0u) {
		tick_t opens_at = deadline_before(departure, STAGE_BOARDING_OPENS_T_MINUS_TICKS);
		tick_t close_at = deadline_before(departure, STAGE_GATE_CLOSES_T_MINUS_TICKS);
		float registrations = (float)flight->registrations_count;
		const router_params_t gate_lane = {
			.lane_group_offset = flight->lane_group_idx,
			.lane_group_size = 1u,
		};

		tick_t now = clock_get_tick_count();
		while (now < close_at) {
			float rate = ((now < opens_at) ? STAGE_BOARDING_EARLY_RATE
				: STAGE_BOARDING_TRICKLE_RATE) * registrations;
			float mean_ms = (3600.0f * 1000.0f) / rate;

			float gap_ms = random_exp(mean_ms, 5.0f * mean_ms);
			tick_t gap = SIMULATION_MS_TO_TICKS(gap_ms);
			if (gap == 0u) {
				gap = 1u;
			}

			// Never sleep past gate close; a wrapped sum also collapses onto it.
			tick_t wake = (tick_t)(now + gap);
			if ((wake > close_at) || (wake < now)) {
				wake = close_at;
			}
			clock_status_e status = clock_set_alarm_until(wake);
			assert(status == CLOCK_STATUS_OK);
			(void)status;
			now = clock_get_tick_count();

			passenger_t* passenger = NULL;
			if (gate_take(flight, &passenger) == QUEUE_STATUS_OK) {
				LOG_DEBUG("gate feeder: flight %u moved passenger %u to the boarding lane",
					(unsigned)flight->id, (unsigned)passenger->id);
				lane_forward_passenger(&gate_stage, passenger, &gate_lane);
			}
			now = clock_get_tick_count();
		}
	}

	gate_abandon(flight);
	return NULL;
}

/**
 * @brief Joins the gate feeder started for @p group, releasing the gate slot for reuse.
 *
 * @param group: gate slot / lane group index
 *
 * @return @c true if the slot is free, @c false if the join failed and the feeder may still run
 */
static bool gate_feeder_join_group(uint8_t group) {
	assert(group < STAGE_GATES_COUNT);

	if (gate_feeder_started[group] == false) {
		return true;
	}
	if (pthread_join(gate_feeder_threads[group], NULL) != 0) {
		return false;
	}
	gate_feeder_started[group] = false;
	return true;
}


/* Exported variables ----------------------------------------------------------------------------*/
stage_t gate_stage = {
	.lanes = gate_lanes,
	.lane_count = STAGE_GATE_LANE_COUNT,
	.telemetry_stage = GUI_STAGE_BOARDING,
	.router = router_policy_first_non_full_lane,
};


/* Public functions ------------------------------------------------------------------------------*/
queue_status_e gate_add(flight_t* flight, passenger_t* passenger) {
	assert(flight != NULL);
	assert(passenger != NULL);

	gate_t* gate = gate_area_for(flight);
	pthread_mutex_lock(&gate->mutex);
	queue_status_e status = queue_push(&gate->queue, &passenger, sizeof(passenger_t*));
	if (status == QUEUE_STATUS_OK) {
		telemetry_require_ok(telemetry_passenger_moved(passenger,
			GUI_STAGE_GATE_WAITING, flight->lane_group_idx), "gate waiting-area entry");
	}
	pthread_mutex_unlock(&gate->mutex);

	return status;
}

void gate_stage_init(void) {
	stage_init_lanes(gate_stage.lanes, gate_lane_buffers, gate_stage.lane_count,
		STAGE_GATE_MEAN_SERVICE_SECONDS * 1000.0f);
	for (uint8_t i = 0u; i < STAGE_GATES_COUNT; i++) {
		gate_area_init(&gate_waiting_areas[i]);
		gate_feeder_started[i] = false;
	}
	// The gate server starts once its waiting-area release path is driven by flights.
	stage_start_servers(&gate_stage, gate_server);
}

bool gate_feeder_start(flight_t* flight) {
	assert(flight != NULL);
	assert(flight->lane_group_idx < STAGE_GATES_COUNT);
	assert(gate_feeder_started[flight->lane_group_idx] == false);

	int status = pthread_create(&gate_feeder_threads[flight->lane_group_idx], NULL,
		gate_feeder_thread, flight);
	gate_feeder_started[flight->lane_group_idx] = (status == 0);
	return (status == 0);
}

bool gate_feeder_join(flight_t* flight) {
	assert(flight != NULL);
	assert(flight->lane_group_idx < STAGE_GATES_COUNT);

	return gate_feeder_join_group(flight->lane_group_idx);
}

#ifdef BUILD_TESTING
void gate_stage_deinit(void) {
	// Feeders push into the gate lanes, so they must finish before it stops.
	for (uint8_t i = 0u; i < STAGE_GATES_COUNT; i++) {
		gate_feeder_join_group(i);
	}
	stage_request_stop(&gate_stage);
	stage_join_servers(&gate_stage);
	stage_deinit_lanes(&gate_stage);
	for (uint8_t i = 0u; i < STAGE_GATES_COUNT; i++) {
		gate_area_deinit(&gate_waiting_areas[i]);
	}
}
#endif /* BUILD_TESTING */
