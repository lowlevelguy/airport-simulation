#include "unity.h"

#include "flight.h"
#include "passenger.h"


/* Private variables -----------------------------------------------------------------------------*/
static flight_t flight;
static passenger_t passenger;


/* Unit tests -------------------------------------------------------------------------------------*/
/**
 * @brief Initialises flight details and clears its gate waiting area.
 */
void test_flight_init_clears_gate_waiting_area(void) {
	flight.gate_waiting_area.passengers[0] = &passenger;
	flight.gate_waiting_area.passenger_count = 1u;

	flight_init(&flight, 7u, 60u, 123u);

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
 * @brief Adds passengers up to capacity and reports full without overwriting.
 */
void test_gate_waiting_area_add_reports_full_without_overwriting(void) {
	flight_init(&flight, 7u, 60u, 123u);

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
	RUN_TEST(test_gate_waiting_area_add_reports_full_without_overwriting);
	return UNITY_END();
}
