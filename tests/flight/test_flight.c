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
	return UNITY_END();
}
