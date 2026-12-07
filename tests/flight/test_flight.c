#include "unity.h"

#include "flight.h"
#include "clock.h"


/* Private variables -----------------------------------------------------------------------------*/
static flight_t flight;

tick_t clock_get_tick_count(void) {
	return 0u;
}


/* Unit tests -----------------------------------------------------------------------------------*/
/**
 * @brief flight_init() records identity, group index, registrations and departure time.
 */
void test_flight_init_sets_fields(void) {
	flight_init(&flight, 7u, 2u, 60u, 123u);

	TEST_ASSERT_EQUAL_UINT8(7u, flight.id);
	TEST_ASSERT_EQUAL_UINT8(2u, flight.lane_group_idx);
	TEST_ASSERT_EQUAL_UINT8(60u, flight.registrations_count);
	TEST_ASSERT_EQUAL_UINT16(123u, flight.departure_time);
}


/* Unity harness ----------------------------------------------------------------------------------*/
void setUp(void) {
}

void tearDown(void) {
}

int main(void) {
	UNITY_BEGIN();
	RUN_TEST(test_flight_init_sets_fields);
	return UNITY_END();
}
