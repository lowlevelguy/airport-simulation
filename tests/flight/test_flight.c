#include <pthread.h>
#include <sched.h>
#include <stdatomic.h>
#include <stdbool.h>

#include "unity.h"

#include "flight.h"
#include "passenger.h"


#define GATE_TEST_PRODUCER_COUNT	((uint8_t)4u)
#define ITEMS_PER_PRODUCER			((uint8_t)20u)
#define TOTAL_ADD_ATTEMPTS			(GATE_TEST_PRODUCER_COUNT * ITEMS_PER_PRODUCER)


/* Private variables -----------------------------------------------------------------------------*/
static flight_t flight;
static passenger_t passenger;
static passenger_t concurrent_passengers[TOTAL_ADD_ATTEMPTS];
static _Atomic uint8_t successful_adds;
static _Atomic uint8_t full_adds;
static _Atomic uint8_t unexpected_add_results;


/* Private types ---------------------------------------------------------------------------------*/
typedef struct {
	gate_waiting_area_t* area;
	uint8_t first_passenger_index;
} producer_params_t;


/* Private functions -----------------------------------------------------------------------------*/
/**
 * @brief Adds a distinct range of passengers to a shared gate waiting area.
 *
 * @param params: pointer to this producer's area and passenger range
 * @return NULL
 */
static void* gate_area_producer(void* params) {
	const producer_params_t* producer = params;

	for (uint8_t i = 0u; i < ITEMS_PER_PRODUCER; i++) {
		const uint8_t passenger_index = producer->first_passenger_index + i;
		gate_waiting_area_status_e status = gate_waiting_area_add(producer->area,
				&concurrent_passengers[passenger_index]);
		if (status == GATE_WAITING_AREA_STATUS_OK) {
			(void)atomic_fetch_add_explicit(&successful_adds, 1u, memory_order_relaxed);
		} else if (status == GATE_WAITING_AREA_STATUS_FULL) {
			(void)atomic_fetch_add_explicit(&full_adds, 1u, memory_order_relaxed);
		} else {
			(void)atomic_fetch_add_explicit(&unexpected_add_results, 1u,
					memory_order_relaxed);
		}
		(void)sched_yield();
	}

	return NULL;
}


/* Unit tests -------------------------------------------------------------------------------------*/
/**
 * @brief Initialises flight details and clears its gate waiting area.
 */
void test_flight_init_clears_gate_waiting_area(void) {
	flight.gate_waiting_area.passengers[0] = &passenger;
	flight.gate_waiting_area.passenger_count = 1u;

	flight_init(&flight, 7u, 60u, 123u, 17u);

	TEST_ASSERT_EQUAL_UINT8(7u, flight.id);
	TEST_ASSERT_EQUAL_UINT8(60u, flight.registrations_count);
	TEST_ASSERT_EQUAL_UINT16(123u, flight.departure_time);
	TEST_ASSERT_EQUAL_UINT8(0u, flight.gate_waiting_area.passenger_count);
	for (uint8_t i = 0u; i < GATE_WAITING_AREA_CAPACITY; i++) {
		TEST_ASSERT_NULL(flight.gate_waiting_area.passengers[i]);
	}
	flight_deinit(&flight);
}

/**
 * @brief Allows one valid gate slot assignment and release for a flight.
 */
void test_flight_gate_slot_assignment_lifecycle(void) {
	flight_t other_flight;
	flight_init(&flight, 7u, 1u, 123u, 17u);
	flight_init(&other_flight, 8u, 1u, 456u, 18u);

	TEST_ASSERT_EQUAL_UINT8(FLIGHT_GATE_SLOT_UNASSIGNED, flight.gate_slot);
	TEST_ASSERT_TRUE(flight_assign_gate_slot(&flight, 2u));
	TEST_ASSERT_EQUAL_UINT8(2u, flight.gate_slot);
	TEST_ASSERT_FALSE(flight_assign_gate_slot(&flight, 1u));
	TEST_ASSERT_FALSE(flight_assign_gate_slot(&flight,
			(uint8_t)FLIGHTS_CONCURRENT_DEPARTURES_MAX_COUNT));
	TEST_ASSERT_FALSE(flight_assign_gate_slot(&other_flight, 2u));
	TEST_ASSERT_EQUAL_UINT8(FLIGHT_GATE_SLOT_UNASSIGNED, other_flight.gate_slot);
	flight_release_gate_slot(&flight);
	TEST_ASSERT_EQUAL_UINT8(FLIGHT_GATE_SLOT_UNASSIGNED, flight.gate_slot);
	TEST_ASSERT_TRUE(flight_assign_gate_slot(&flight, 1u));
	flight_deinit(&flight);
	flight_deinit(&other_flight);
}

/**
 * @brief Verifies concurrent additions preserve every accepted passenger exactly once.
 */
void test_gate_waiting_area_concurrent_additions(void) {
	pthread_t threads[GATE_TEST_PRODUCER_COUNT];
	producer_params_t params[GATE_TEST_PRODUCER_COUNT];
	uint8_t threads_started = 0u;
	bool thread_creation_failed = false;
	bool entries_are_unique_and_valid = true;
	bool all_slots_were_filled = true;
	bool passenger_seen[TOTAL_ADD_ATTEMPTS] = {false};

	flight_init(&flight, 7u, GATE_WAITING_AREA_CAPACITY, 123u, 17u);
	atomic_store_explicit(&successful_adds, 0u, memory_order_relaxed);
	atomic_store_explicit(&full_adds, 0u, memory_order_relaxed);
	atomic_store_explicit(&unexpected_add_results, 0u, memory_order_relaxed);

	for (uint8_t i = 0u; i < TOTAL_ADD_ATTEMPTS; i++) {
		concurrent_passengers[i].id = i;
		concurrent_passengers[i].flight = &flight;
	}

	for (uint8_t i = 0u; i < GATE_TEST_PRODUCER_COUNT; i++) {
		params[i].area = &flight.gate_waiting_area;
		params[i].first_passenger_index = (uint8_t)(i * ITEMS_PER_PRODUCER);
		if (pthread_create(&threads[i], NULL, gate_area_producer, &params[i]) != 0) {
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

	const uint8_t stored_count = flight.gate_waiting_area.passenger_count;
	if (stored_count != GATE_WAITING_AREA_CAPACITY) {
		all_slots_were_filled = false;
	}

	const uint8_t slots_to_check = (stored_count < GATE_WAITING_AREA_CAPACITY)
			? stored_count : GATE_WAITING_AREA_CAPACITY;
	for (uint8_t i = 0u; i < slots_to_check; i++) {
		bool found = false;
		for (uint8_t j = 0u; j < TOTAL_ADD_ATTEMPTS; j++) {
			if (flight.gate_waiting_area.passengers[i] == &concurrent_passengers[j]) {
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

	flight_deinit(&flight);

	TEST_ASSERT_FALSE(thread_creation_failed);
	TEST_ASSERT_TRUE(all_slots_were_filled);
	TEST_ASSERT_TRUE(entries_are_unique_and_valid);
	TEST_ASSERT_EQUAL_UINT8(GATE_WAITING_AREA_CAPACITY,
			atomic_load_explicit(&successful_adds, memory_order_relaxed));
	TEST_ASSERT_EQUAL_UINT8(TOTAL_ADD_ATTEMPTS - GATE_WAITING_AREA_CAPACITY,
			atomic_load_explicit(&full_adds, memory_order_relaxed));
	TEST_ASSERT_EQUAL_UINT8(0u,
			atomic_load_explicit(&unexpected_add_results, memory_order_relaxed));
}

/**
 * @brief Adds passengers up to capacity and reports full without overwriting.
 */
void test_gate_waiting_area_add_reports_full_without_overwriting(void) {
	flight_init(&flight, 7u, 60u, 123u, 17u);

	for (uint8_t i = 0u; i < GATE_WAITING_AREA_CAPACITY; i++) {
		TEST_ASSERT_EQUAL_INT(GATE_WAITING_AREA_STATUS_OK,
				gate_waiting_area_add(&flight.gate_waiting_area, &passenger));
	}

	TEST_ASSERT_EQUAL_UINT8(GATE_WAITING_AREA_CAPACITY,
			flight.gate_waiting_area.passenger_count);
	TEST_ASSERT_EQUAL_INT(GATE_WAITING_AREA_STATUS_FULL,
			gate_waiting_area_add(&flight.gate_waiting_area, &passenger));
	TEST_ASSERT_EQUAL_UINT8(GATE_WAITING_AREA_CAPACITY,
			flight.gate_waiting_area.passenger_count);
	for (uint8_t i = 0u; i < GATE_WAITING_AREA_CAPACITY; i++) {
		TEST_ASSERT_EQUAL_PTR(&passenger, flight.gate_waiting_area.passengers[i]);
	}
	flight_deinit(&flight);
}


/* Unity harness ----------------------------------------------------------------------------------*/
/**
 * @brief Unity setup hook.
 */
void setUp(void) {
}

/**
 * @brief Unity teardown hook.
 */
void tearDown(void) {
}

int main(void) {
	UNITY_BEGIN();
	RUN_TEST(test_flight_init_clears_gate_waiting_area);
	RUN_TEST(test_flight_gate_slot_assignment_lifecycle);
	RUN_TEST(test_gate_waiting_area_concurrent_additions);
	RUN_TEST(test_gate_waiting_area_add_reports_full_without_overwriting);
	return UNITY_END();
}
