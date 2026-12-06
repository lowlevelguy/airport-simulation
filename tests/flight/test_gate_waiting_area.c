#include <pthread.h>
#include <stdbool.h>
#include <time.h>

#include "unity.h"

#include "flight.h"
#include "passenger.h"


#define TEST_PASSENGER_COUNT	((uint8_t)8u)


/* Private variables -----------------------------------------------------------------------------*/
static flight_t flight;
static passenger_t passengers[TEST_PASSENGER_COUNT];


/* Private types ---------------------------------------------------------------------------------*/
typedef struct {
	gate_waiting_area_t* area;
	random_generator_t* random_generator;
	pthread_mutex_t mutex;
	pthread_cond_t changed;
	const passenger_t* passenger;
	gate_waiting_area_status_e status;
	bool area_closed;
	bool started;
	bool done;
} waiter_params_t;


/* Private functions -----------------------------------------------------------------------------*/
/**
 * @brief Waits for one passenger and reports the result to the test thread.
 */
static void* gate_area_waiter(void* params) {
	waiter_params_t* waiter = params;

	(void)pthread_mutex_lock(&waiter->mutex);
	waiter->started = true;
	(void)pthread_cond_signal(&waiter->changed);
	(void)pthread_mutex_unlock(&waiter->mutex);

	waiter->status = gate_waiting_area_take_random(waiter->area,
			waiter->random_generator, &waiter->passenger, &waiter->area_closed);

	(void)pthread_mutex_lock(&waiter->mutex);
	waiter->done = true;
	(void)pthread_cond_signal(&waiter->changed);
	(void)pthread_mutex_unlock(&waiter->mutex);
	return NULL;
}

/**
 * @brief Waits until the worker has started its take operation.
 */
static void waiter_wait_until_started(waiter_params_t* waiter) {
	(void)pthread_mutex_lock(&waiter->mutex);
	while (waiter->started == false) {
		(void)pthread_cond_wait(&waiter->changed, &waiter->mutex);
	}
	(void)pthread_mutex_unlock(&waiter->mutex);
}

/**
 * @brief Gives a newly started worker time to enter its blocking take operation.
 */
static void waiter_allow_to_block(void) {
	const struct timespec delay = {
		.tv_sec = 0,
		.tv_nsec = 10000000L,
	};
	(void)nanosleep(&delay, NULL);
}

/**
 * @brief Reads the completion flag under the worker's mutex.
 */
static bool waiter_is_done(waiter_params_t* waiter) {
	(void)pthread_mutex_lock(&waiter->mutex);
	bool done = waiter->done;
	(void)pthread_mutex_unlock(&waiter->mutex);
	return done;
}

/**
 * @brief Initialises a waiter for one flight's gate area.
 */
static void waiter_init(waiter_params_t* waiter) {
	waiter->area = &flight.gate_waiting_area;
	waiter->random_generator = &flight.random_generator;
	waiter->passenger = NULL;
	waiter->status = GATE_WAITING_AREA_STATUS_FULL;
	waiter->area_closed = false;
	waiter->started = false;
	waiter->done = false;
	(void)pthread_mutex_init(&waiter->mutex, NULL);
	(void)pthread_cond_init(&waiter->changed, NULL);
}

/**
 * @brief Releases the waiter synchronization objects.
 */
static void waiter_deinit(waiter_params_t* waiter) {
	(void)pthread_cond_destroy(&waiter->changed);
	(void)pthread_mutex_destroy(&waiter->mutex);
}


/* Unit tests -------------------------------------------------------------------------------------*/
/**
 * @brief Blocks on an empty area and returns the passenger added afterward.
 */
void test_take_random_waits_until_passenger_is_added(void) {
	pthread_t thread;
	waiter_params_t waiter;
	bool remained_blocked;
	flight_init(&flight, 7u, 1u, 123u, 17u);
	waiter_init(&waiter);
	passengers[0].id = 0u;
	passengers[0].flight = &flight;

	TEST_ASSERT_EQUAL_INT(0, pthread_create(&thread, NULL, gate_area_waiter, &waiter));
	waiter_wait_until_started(&waiter);
	waiter_allow_to_block();
	remained_blocked = (waiter_is_done(&waiter) == false);

	TEST_ASSERT_EQUAL_INT(GATE_WAITING_AREA_STATUS_OK,
			gate_waiting_area_add(&flight.gate_waiting_area, &passengers[0]));
	TEST_ASSERT_EQUAL_INT(0, pthread_join(thread, NULL));
	TEST_ASSERT_TRUE(remained_blocked);
	TEST_ASSERT_TRUE(waiter.done);
	TEST_ASSERT_EQUAL_INT(GATE_WAITING_AREA_STATUS_OK, waiter.status);
	TEST_ASSERT_EQUAL_PTR(&passengers[0], waiter.passenger);
	TEST_ASSERT_FALSE(waiter.area_closed);
	TEST_ASSERT_EQUAL_UINT8(0u, flight.gate_waiting_area.passenger_count);

	waiter_deinit(&waiter);
	flight_deinit(&flight);
}

/**
 * @brief Closing an empty area wakes a blocked consumer and prevents future additions.
 */
void test_close_wakes_waiter_and_rejects_additions(void) {
	pthread_t thread;
	waiter_params_t waiter;
	bool remained_blocked;
	flight_init(&flight, 7u, 1u, 123u, 17u);
	waiter_init(&waiter);

	TEST_ASSERT_EQUAL_INT(0, pthread_create(&thread, NULL, gate_area_waiter, &waiter));
	waiter_wait_until_started(&waiter);
	waiter_allow_to_block();
	remained_blocked = (waiter_is_done(&waiter) == false);
	gate_waiting_area_close(&flight.gate_waiting_area);

	TEST_ASSERT_EQUAL_INT(0, pthread_join(thread, NULL));
	TEST_ASSERT_TRUE(remained_blocked);
	TEST_ASSERT_TRUE(waiter.done);
	TEST_ASSERT_EQUAL_INT(GATE_WAITING_AREA_STATUS_CLOSED, waiter.status);
	TEST_ASSERT_NULL(waiter.passenger);
	TEST_ASSERT_TRUE(waiter.area_closed);
	TEST_ASSERT_EQUAL_INT(GATE_WAITING_AREA_STATUS_CLOSED,
			gate_waiting_area_add(&flight.gate_waiting_area, &passengers[0]));

	waiter_deinit(&waiter);
	flight_deinit(&flight);
}

/**
 * @brief Removes all waiting passengers once each using the flight's random generator.
 */
void test_take_random_removes_each_passenger_once(void) {
	const passenger_t* taken = NULL;
	bool area_closed = false;
	bool seen[TEST_PASSENGER_COUNT] = {false};
	uint8_t selected_ids[TEST_PASSENGER_COUNT];
	flight_init(&flight, 7u, TEST_PASSENGER_COUNT, 123u, 17u);

	for (uint8_t i = 0u; i < TEST_PASSENGER_COUNT; i++) {
		passengers[i].id = i;
		passengers[i].flight = &flight;
		TEST_ASSERT_EQUAL_INT(GATE_WAITING_AREA_STATUS_OK,
				gate_waiting_area_add(&flight.gate_waiting_area, &passengers[i]));
	}

	for (uint8_t i = 0u; i < TEST_PASSENGER_COUNT; i++) {
		TEST_ASSERT_EQUAL_INT(GATE_WAITING_AREA_STATUS_OK,
				gate_waiting_area_take_random(&flight.gate_waiting_area,
					&flight.random_generator, &taken, &area_closed));
		TEST_ASSERT_FALSE(area_closed);
		bool found = false;
		for (uint8_t j = 0u; j < TEST_PASSENGER_COUNT; j++) {
			if (taken == &passengers[j]) {
				TEST_ASSERT_FALSE(seen[j]);
				seen[j] = true;
				found = true;
				break;
			}
		}
		TEST_ASSERT_TRUE(found);
		selected_ids[i] = taken->id;
	}

	TEST_ASSERT_EQUAL_UINT8(0u, flight.gate_waiting_area.passenger_count);
	gate_waiting_area_close(&flight.gate_waiting_area);
	TEST_ASSERT_EQUAL_INT(GATE_WAITING_AREA_STATUS_CLOSED,
			gate_waiting_area_take_random(&flight.gate_waiting_area,
				&flight.random_generator, &taken, &area_closed));
	TEST_ASSERT_NULL(taken);
	TEST_ASSERT_TRUE(area_closed);
	flight_deinit(&flight);

	flight_init(&flight, 7u, TEST_PASSENGER_COUNT, 123u, 17u);
	for (uint8_t i = 0u; i < TEST_PASSENGER_COUNT; i++) {
		passengers[i].flight = &flight;
		TEST_ASSERT_EQUAL_INT(GATE_WAITING_AREA_STATUS_OK,
				gate_waiting_area_add(&flight.gate_waiting_area, &passengers[i]));
	}
	for (uint8_t i = 0u; i < TEST_PASSENGER_COUNT; i++) {
		TEST_ASSERT_EQUAL_INT(GATE_WAITING_AREA_STATUS_OK,
				gate_waiting_area_take_random(&flight.gate_waiting_area,
					&flight.random_generator, &taken, &area_closed));
		TEST_ASSERT_EQUAL_UINT8(selected_ids[i], taken->id);
	}
	flight_deinit(&flight);
}

/**
 * @brief Drains existing passengers as closed and then reports the closed empty state.
 */
void test_closed_area_allows_remaining_passengers_to_be_drained(void) {
	const passenger_t* taken = NULL;
	bool area_closed = false;
	flight_init(&flight, 7u, 2u, 123u, 17u);
	for (uint8_t i = 0u; i < 2u; i++) {
		passengers[i].id = i;
		passengers[i].flight = &flight;
		TEST_ASSERT_EQUAL_INT(GATE_WAITING_AREA_STATUS_OK,
				gate_waiting_area_add(&flight.gate_waiting_area, &passengers[i]));
	}
	gate_waiting_area_close(&flight.gate_waiting_area);

	for (uint8_t i = 0u; i < 2u; i++) {
		TEST_ASSERT_EQUAL_INT(GATE_WAITING_AREA_STATUS_OK,
				gate_waiting_area_take_random(&flight.gate_waiting_area,
					&flight.random_generator, &taken, &area_closed));
		TEST_ASSERT_NOT_NULL(taken);
		TEST_ASSERT_TRUE(area_closed);
	}
	TEST_ASSERT_EQUAL_INT(GATE_WAITING_AREA_STATUS_CLOSED,
			gate_waiting_area_take_random(&flight.gate_waiting_area,
				&flight.random_generator, &taken, &area_closed));
	TEST_ASSERT_NULL(taken);
	TEST_ASSERT_TRUE(area_closed);
	flight_deinit(&flight);
}


/* Unity harness ----------------------------------------------------------------------------------*/
void setUp(void) {
}

void tearDown(void) {
}

int main(void) {
	UNITY_BEGIN();
	RUN_TEST(test_take_random_waits_until_passenger_is_added);
	RUN_TEST(test_close_wakes_waiter_and_rejects_additions);
	RUN_TEST(test_take_random_removes_each_passenger_once);
	RUN_TEST(test_closed_area_allows_remaining_passengers_to_be_drained);
	return UNITY_END();
}
