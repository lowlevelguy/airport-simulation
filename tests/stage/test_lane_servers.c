#include <stdbool.h>
#include <stdatomic.h>
#include <stdint.h>

#include "unity.h"
#include "clock.h"
#include "flight.h"
#include "passenger.h"
#include "stages/stages.h"


/* STATIC functions ------------------------------------------------------------------------------*/
// gate_take/gate_size are declared by gate.h under BUILD_TESTING.


#define TEST_PASSENGER_COUNT ((uint8_t)3u)


/* Private variables -----------------------------------------------------------------------------*/
static _Atomic uint32_t alarm_count;
static _Atomic tick_t fake_tick_count;
static flight_t flight;
static passenger_t passengers[TEST_PASSENGER_COUNT];


/* External functions ---------------------------------------------------------------------------*/
/**
 * @brief Test clock stub that completes every non-zero alarm immediately.
 *
 * @param duration requested alarm duration
 * @return CLOCK_STATUS_OK for non-zero durations
 */
clock_status_e clock_set_alarm(tick_t duration) {
	if (duration > 0u) {
		atomic_fetch_add_explicit(&alarm_count, 1u, memory_order_relaxed);
		atomic_fetch_add_explicit(&fake_tick_count, duration, memory_order_relaxed);
	}
	return CLOCK_STATUS_OK;
}

/**
 * @brief Test clock stub that returns its accumulated simulated tick count.
 *
 * @return accumulated ticks requested through clock_set_alarm()
 */
clock_status_e clock_set_alarm_until(tick_t deadline) {
	tick_t now = atomic_load_explicit(&fake_tick_count, memory_order_relaxed);

	if (deadline > now) {
		atomic_fetch_add_explicit(&fake_tick_count, (tick_t)(deadline - now),
			memory_order_relaxed);
	}
	return CLOCK_STATUS_OK;
}

tick_t clock_get_tick_count(void) {
	return atomic_load_explicit(&fake_tick_count, memory_order_relaxed);
}


/* Helper functions ------------------------------------------------------------------------------*/
/**
 * @brief Returns the passenger count in the flight's gate waiting area.
 */
static passenger_t* gate_area_staging[TEST_PASSENGER_COUNT];

static uint8_t gate_area_size(void) {
	return gate_size(&flight);
}

/**
 * @brief Checks whether the flight gate area contains @p passenger.
 */
static bool gate_waiting_area_contains(const passenger_t* passenger) {
	bool found = false;
	uint8_t count = 0u;

	while (gate_take(&flight, &gate_area_staging[count])
			== QUEUE_STATUS_OK) {
		if (gate_area_staging[count] == passenger) {
			found = true;
		}
		count++;
	}

	for (uint8_t i = 0u; i < count; i++) {
		gate_add(&flight, gate_area_staging[i]);
	}

	return found;
}


/* Unit tests -----------------------------------------------------------------------------------*/
/**
 * @brief Checks that check-in, passport and security servers hand passengers to the gate area.
 */
void test_all_stage_servers_forward_passengers_to_gate_area(void) {
	const router_params_t check_in_groups[TEST_PASSENGER_COUNT] = {
		{.lane_group_offset = 0u, .lane_group_size = 1u},
		{.lane_group_offset = 1u, .lane_group_size = 1u},
		{.lane_group_offset = 2u, .lane_group_size = 1u},
	};
	router_status_e route_status = ROUTER_STATUS_OK;

	// Keep the passengers inside the check-in window (T-180 to T-60).
	flight_init(&flight, 1u, 0u, TEST_PASSENGER_COUNT, STAGE_MINUTES_TO_TICKS(120u));
	for (uint8_t i = 0u; i < TEST_PASSENGER_COUNT; i++) {
		passengers[i].id = i;
		passengers[i].flight = &flight;
	}
	atomic_store_explicit(&alarm_count, 0u, memory_order_relaxed);
	atomic_store_explicit(&fake_tick_count, 0u, memory_order_relaxed);

	stages_init();
	for (uint8_t i = 0u; i < TEST_PASSENGER_COUNT; i++) {
		route_status = check_in_stage.router(&check_in_stage, &passengers[i],
			&check_in_groups[i]);
		if (route_status != ROUTER_STATUS_OK) {
			break;
		}
	}

	uint32_t spins = 0u;
	while ((gate_area_size() < TEST_PASSENGER_COUNT) && (spins < 100000u)) {
		sched_yield();
		spins++;
	}

	bool all_passengers_reached_gate = gate_area_size() == TEST_PASSENGER_COUNT;
	for (uint8_t i = 0u; i < TEST_PASSENGER_COUNT; i++) {
		if (gate_waiting_area_contains(&passengers[i]) == false) {
			all_passengers_reached_gate = false;
		}
	}
	stages_deinit();

	const uint32_t alarms_observed = atomic_load_explicit(&alarm_count, memory_order_relaxed);
	const tick_t ticks_observed = atomic_load_explicit(&fake_tick_count, memory_order_relaxed);

	TEST_ASSERT_EQUAL_INT(ROUTER_STATUS_OK, route_status);
	TEST_ASSERT_TRUE(all_passengers_reached_gate);
	TEST_ASSERT_EQUAL_UINT32(3u * TEST_PASSENGER_COUNT, alarms_observed);
	TEST_ASSERT_TRUE(ticks_observed > 0u);
}


/* Gate waiting area tests -----------------------------------------------------------------------*/
#define GATE_TEST_PRODUCER_COUNT	((uint8_t)4u)
#define ITEMS_PER_PRODUCER			((uint8_t)20u)
#define TOTAL_ADD_ATTEMPTS			(GATE_TEST_PRODUCER_COUNT * ITEMS_PER_PRODUCER)

typedef struct {
	flight_t* flight;
	uint8_t first_passenger_index;
} gate_producer_params_t;

static passenger_t gate_passenger;
static passenger_t gate_passengers[TOTAL_ADD_ATTEMPTS];
static passenger_t* gate_drained[GATE_CAPACITY];
static _Atomic uint8_t gate_successful_adds;
static _Atomic uint8_t gate_full_adds;
static _Atomic uint8_t gate_unexpected_adds;

static void* gate_producer(void* params) {
	const gate_producer_params_t* producer = params;

	for (uint8_t i = 0u; i < ITEMS_PER_PRODUCER; i++) {
		const uint8_t index = (uint8_t)(producer->first_passenger_index + i);
		queue_status_e status = gate_add(producer->flight,
			&gate_passengers[index]);
		if (status == QUEUE_STATUS_OK) {
			atomic_fetch_add_explicit(&gate_successful_adds, 1u, memory_order_relaxed);
		} else if (status == QUEUE_STATUS_FULL) {
			atomic_fetch_add_explicit(&gate_full_adds, 1u, memory_order_relaxed);
		} else {
			atomic_fetch_add_explicit(&gate_unexpected_adds, 1u, memory_order_relaxed);
		}
		sched_yield();
	}

	return NULL;
}

/**
 * @brief Concurrent additions preserve every accepted passenger exactly once.
 */
void test_gate_waiting_area_concurrent_additions(void) {
	pthread_t threads[GATE_TEST_PRODUCER_COUNT];
	gate_producer_params_t params[GATE_TEST_PRODUCER_COUNT];
	uint8_t threads_started = 0u;
	bool thread_creation_failed = false;
	bool entries_are_unique_and_valid = true;
	bool all_slots_were_filled = true;
	bool passenger_seen[TOTAL_ADD_ATTEMPTS] = {false};

	flight.lane_group_idx = 0u;
	stages_init();
	atomic_store_explicit(&gate_successful_adds, 0u, memory_order_relaxed);
	atomic_store_explicit(&gate_full_adds, 0u, memory_order_relaxed);
	atomic_store_explicit(&gate_unexpected_adds, 0u, memory_order_relaxed);

	for (uint8_t i = 0u; i < TOTAL_ADD_ATTEMPTS; i++) {
		gate_passengers[i].id = i;
		gate_passengers[i].flight = &flight;
	}

	for (uint8_t i = 0u; i < GATE_TEST_PRODUCER_COUNT; i++) {
		params[i].flight = &flight;
		params[i].first_passenger_index = (uint8_t)(i * ITEMS_PER_PRODUCER);
		if (pthread_create(&threads[i], NULL, gate_producer, &params[i]) != 0) {
			thread_creation_failed = true;
			break;
		}
		threads_started++;
	}

	for (uint8_t i = 0u; i < threads_started; i++) {
		if (pthread_join(threads[i], NULL) != 0) {
			thread_creation_failed = true;
		}
	}

	uint8_t stored_count = gate_size(&flight);
	if (stored_count != GATE_CAPACITY) {
		all_slots_were_filled = false;
	}

	for (uint8_t i = 0u; i < stored_count; i++) {
		passenger_t* candidate = NULL;
		if (gate_take(&flight, &candidate) != QUEUE_STATUS_OK) {
			entries_are_unique_and_valid = false;
			break;
		}
		bool found = false;
		for (uint8_t j = 0u; j < TOTAL_ADD_ATTEMPTS; j++) {
			if (candidate == &gate_passengers[j]) {
				if (passenger_seen[j] == true) {
					entries_are_unique_and_valid = false;
				}
				passenger_seen[j] = true;
				found = true;
				break;
			}
		}
		if (found == false) {
			entries_are_unique_and_valid = false;
		}
	}

	stages_deinit();

	TEST_ASSERT_FALSE(thread_creation_failed);
	TEST_ASSERT_TRUE(all_slots_were_filled);
	TEST_ASSERT_TRUE(entries_are_unique_and_valid);
	TEST_ASSERT_EQUAL_UINT8(GATE_CAPACITY,
		atomic_load_explicit(&gate_successful_adds, memory_order_relaxed));
	TEST_ASSERT_EQUAL_UINT8(TOTAL_ADD_ATTEMPTS - GATE_CAPACITY,
		atomic_load_explicit(&gate_full_adds, memory_order_relaxed));
	TEST_ASSERT_EQUAL_UINT8(0u,
		atomic_load_explicit(&gate_unexpected_adds, memory_order_relaxed));
}

/**
 * @brief Adds up to capacity and reports full without overwriting.
 */
void test_gate_waiting_area_add_reports_full_without_overwriting(void) {
	flight.lane_group_idx = 0u;
	stages_init();

	for (uint8_t i = 0u; i < GATE_CAPACITY; i++) {
		TEST_ASSERT_EQUAL_INT(QUEUE_STATUS_OK,
			gate_add(&flight, &gate_passenger));
	}

	TEST_ASSERT_EQUAL_UINT8(GATE_CAPACITY, gate_size(&flight));
	TEST_ASSERT_EQUAL_INT(QUEUE_STATUS_FULL,
		gate_add(&flight, &gate_passenger));
	TEST_ASSERT_EQUAL_UINT8(GATE_CAPACITY, gate_size(&flight));

	for (uint8_t i = 0u; i < GATE_CAPACITY; i++) {
		TEST_ASSERT_EQUAL_INT(QUEUE_STATUS_OK,
			gate_take(&flight, &gate_drained[i]));
		TEST_ASSERT_EQUAL_PTR(&gate_passenger, gate_drained[i]);
	}
	TEST_ASSERT_EQUAL_UINT8(0u, gate_size(&flight));

	stages_deinit();
}


/* Unity harness ---------------------------------------------------------------------------------*/
void setUp(void) {
}

void tearDown(void) {
}

int main(void) {
	UNITY_BEGIN();

	RUN_TEST(test_all_stage_servers_forward_passengers_to_gate_area);
	RUN_TEST(test_gate_waiting_area_concurrent_additions);
	RUN_TEST(test_gate_waiting_area_add_reports_full_without_overwriting);

	return UNITY_END();
}
