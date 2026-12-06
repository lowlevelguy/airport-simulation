#include <stdint.h>

#include "unity.h"
#include "mock_clock.h"
#include "stage.h"


#define LANE_CAPACITY                   ((uint8_t)4u)
#define TEST_LANE_COUNT                 ((uint8_t)3u)
#define PASSENGER_ID                    ((uint8_t)42u)
#define TEST_GATE_LANE_COUNT            (FLIGHTS_CONCURRENT_DEPARTURES_MAX_COUNT)


/* Types ---------------------------------------------------------------------*/
typedef struct {
        lane_t lanes[TEST_LANE_COUNT];
        passenger_t* buffers[TEST_LANE_COUNT][LANE_CAPACITY];
        stage_t stage;
} test_stage_fixture_t;


/* Private variables ---------------------------------------------------------*/
static test_stage_fixture_t fixture;
static flight_t flight;
static passenger_t passenger;
static lane_t gate_fixture_lanes[TEST_GATE_LANE_COUNT];
static passenger_t* gate_fixture_buffers[TEST_GATE_LANE_COUNT][LANE_CAPACITY];
static flight_t gate_fixture_flights[TEST_GATE_LANE_COUNT];
static passenger_t gate_fixture_passengers[TEST_GATE_LANE_COUNT];
static stage_t gate_fixture_stage = {
        .lanes = gate_fixture_lanes,
        .lane_count = TEST_GATE_LANE_COUNT,
        .router = NULL,
};


/* STATIC functions ----------------------------------------------------------*/
extern router_status_e router_policy_first_non_full_lane(stage_t* stage,
		const passenger_t* passenger, const router_params_t* params);
extern router_status_e router_policy_least_populated_lane(stage_t* stage,
		const passenger_t* passenger, const router_params_t* params);
extern router_status_e router_policy_least_expected_serving_time_lane(stage_t* stage,
		const passenger_t* passenger, const router_params_t* params);


/* Helper functions ----------------------------------------------------------*/
/**
 * @brief Builds a three-lane stage with freshly initialised queues.
 *
 * @note Mirrors the layout of the exported stages in src/stage.c: a lane array
 * over static per-lane buffers. Each test calls one of the router policies
 * directly, exercising them through the STATIC trick rather than via the
 * exported stages' router pointers.
 */
static void stage_fixture_init(void) {
        // stage_t::lane_count is const-qualified (production stages are
        // compile-time literals), so the fixture writes it through a cast
        fixture.stage.lanes = fixture.lanes;
        *((uint8_t*)&fixture.stage.lane_count) = TEST_LANE_COUNT;
        fixture.stage.lanes_per_flight = 0u;
        fixture.stage.router = NULL;

        for (uint8_t i = 0u; i < TEST_LANE_COUNT; i++) {
                queue_init(&fixture.lanes[i].queue, &fixture.buffers[i][0],
                                sizeof(passenger_t*), LANE_CAPACITY);
                pthread_mutex_init(&fixture.lanes[i].mutex, NULL);
                pthread_cond_init(&fixture.lanes[i].passenger_available, NULL);
                fixture.lanes[i].mean_serving_time = 1.0f;
                fixture.lanes[i].last_served_tick = 0u;
        }

        flight.id = 1u;
        flight.registrations_count = 0u;
        flight.departure_time = 0u;
        flight.gate_slot = FLIGHT_GATE_SLOT_UNASSIGNED;

        passenger.id = PASSENGER_ID;
        passenger.flight = &flight;
}

/**
 * @brief Releases the queues built by stage_fixture_init().
 */
static void stage_fixture_deinit(void) {
        for (uint8_t i = 0u; i < TEST_LANE_COUNT; i++) {
                queue_deinit(&fixture.lanes[i].queue);
                pthread_cond_destroy(&fixture.lanes[i].passenger_available);
                pthread_mutex_destroy(&fixture.lanes[i].mutex);
        }
}

/**
 * @brief Fills a lane up to the requested occupancy without going through a router.
 *
 * @param lane_idx index of the lane to fill
 * @param depth target occupancy; the lane is filled up to this depth
 */
static void fill_lane(uint8_t lane_idx, uint8_t depth) {
        TEST_ASSERT_TRUE(depth <= LANE_CAPACITY);

        while (fixture.lanes[lane_idx].queue.size < depth) {
                TEST_ASSERT_EQUAL_INT(QUEUE_STATUS_OK,
                                queue_push(&fixture.lanes[lane_idx].queue, &passenger,
                                                sizeof(passenger_t*)));
        }
}

/**
 * @brief Initialises one gate lane and assigned flight per active-flight slot.
 */
static void gate_fixture_init(void) {
        gate_fixture_stage.router = gate_stage.router;
        for (uint8_t i = 0u; i < TEST_GATE_LANE_COUNT; i++) {
                queue_init(&gate_fixture_lanes[i].queue, &gate_fixture_buffers[i][0],
                                sizeof(passenger_t*), LANE_CAPACITY);
                pthread_mutex_init(&gate_fixture_lanes[i].mutex, NULL);
                pthread_cond_init(&gate_fixture_lanes[i].passenger_available, NULL);
                flight_init(&gate_fixture_flights[i], i, 1u, 100u, (uint32_t)i + 1u);
                TEST_ASSERT_TRUE(flight_assign_gate_slot(&gate_fixture_flights[i], i));
                gate_fixture_passengers[i].id = i;
                gate_fixture_passengers[i].flight = &gate_fixture_flights[i];
        }
}

/**
 * @brief Releases the gate lanes and flight areas used by the fixture.
 */
static void gate_fixture_deinit(void) {
        for (uint8_t i = 0u; i < TEST_GATE_LANE_COUNT; i++) {
                flight_deinit(&gate_fixture_flights[i]);
                queue_deinit(&gate_fixture_lanes[i].queue);
                pthread_cond_destroy(&gate_fixture_lanes[i].passenger_available);
                pthread_mutex_destroy(&gate_fixture_lanes[i].mutex);
        }
}


/* Unit tests ----------------------------------------------------------------*/
/**
 * @brief Tests that the first-non-full policy joins the lowest-index lane with
 * spare capacity, skipping full lanes, and reports failure once every lane in
 * scope is full.
 */
void test_router_first_non_full_joins_lowest_index_lane_with_capacity(void) {
        router_status_e (*router)(stage_t*, const passenger_t*, const router_params_t*) =
                        router_policy_first_non_full_lane;

        // Default parameters: route across all lanes; lane 0 takes the passenger
        TEST_ASSERT_EQUAL_INT(ROUTER_STATUS_OK, router(&fixture.stage, &passenger, NULL));
        TEST_ASSERT_EQUAL_UINT8(1u, fixture.lanes[0].queue.size);
        TEST_ASSERT_EQUAL_UINT8(0u, fixture.lanes[1].queue.size);

        // Lane 0 full -> lane 1 takes the passenger
        fill_lane(0u, LANE_CAPACITY);
        TEST_ASSERT_EQUAL_INT(ROUTER_STATUS_OK, router(&fixture.stage, &passenger, NULL));
        TEST_ASSERT_EQUAL_UINT8(1u, fixture.lanes[1].queue.size);

        // Every lane full -> nothing is routed
        fill_lane(1u, LANE_CAPACITY);
        fill_lane(2u, LANE_CAPACITY);
        TEST_ASSERT_EQUAL_INT(ROUTER_STATUS_LANES_FULL,
                        router(&fixture.stage, &passenger, NULL));
        TEST_ASSERT_EQUAL_UINT8(LANE_CAPACITY, fixture.lanes[2].queue.size);
}

/**
 * @brief Tests that the least-populated policy joins the emptiest lane of the
 * routing scope, that a lane-group parameter restricts the scope, and that a
 * completely full group is reported as such even when lanes outside it have
 * room.
 */
void test_router_least_populated_joins_shortest_line_in_group(void) {
        router_status_e (*router)(stage_t*, const passenger_t*, const router_params_t*) =
                        router_policy_least_populated_lane;

        fill_lane(0u, 3u);
        fill_lane(1u, 1u);

        // Default parameters: lane 2 is the shortest line
        TEST_ASSERT_EQUAL_INT(ROUTER_STATUS_OK, router(&fixture.stage, &passenger, NULL));
        TEST_ASSERT_EQUAL_UINT8(1u, fixture.lanes[2].queue.size);

        // Restricted to lanes 0 and 1: lane 1 is the shortest line of the group
        const router_params_t params = {
                .lane_group_offset = 0u,
                .lane_group_size = 2u,
        };
        TEST_ASSERT_EQUAL_INT(ROUTER_STATUS_OK,
                        router(&fixture.stage, &passenger, &params));
        TEST_ASSERT_EQUAL_UINT8(2u, fixture.lanes[1].queue.size);
        TEST_ASSERT_EQUAL_UINT8(1u, fixture.lanes[2].queue.size);

        // Group full -> rejected even though lane 2 has room
        fill_lane(0u, LANE_CAPACITY);
        fill_lane(1u, LANE_CAPACITY);
        TEST_ASSERT_EQUAL_INT(ROUTER_STATUS_LANES_FULL,
                        router(&fixture.stage, &passenger, &params));
        TEST_ASSERT_EQUAL_UINT8(1u, fixture.lanes[2].queue.size);
}

/**
 * @brief Tests that the least-expected-serving-time policy prefers the lane with
 * the smallest expected remaining service -- here the longest line served by the
 * fastest server -- reads the tick count from the clock, honours the lane-group
 * parameter, and rejects a full group.
 */
void test_router_least_expected_serving_time_accounts_for_service_rates(void) {
        router_status_e (*router)(stage_t*, const passenger_t*, const router_params_t*) =
                        router_policy_least_expected_serving_time_lane;

        // Remaining service at tick 10 (last served at tick 9 on every lane):
        //   lane 0: 2.0 s/passenger x 3 waiting - 1 tick elapsed = 5.0 s
        //   lane 1: 0.5 s/passenger x 3 waiting - 1 tick elapsed = 0.5 s
        //   lane 2: 1.0 s/passenger x 2 waiting - 1 tick elapsed = 1.0 s
        fixture.lanes[0].mean_serving_time = 2.0f;
        fixture.lanes[1].mean_serving_time = 0.5f;
        fixture.lanes[2].mean_serving_time = 1.0f;
        fixture.lanes[0].last_served_tick = 9u;
        fixture.lanes[1].last_served_tick = 9u;
        fixture.lanes[2].last_served_tick = 9u;
        fill_lane(0u, 3u);
        fill_lane(1u, 3u);
        fill_lane(2u, 2u);

        // Lane 1 wins despite having the second-longest line; the clock is
        // read once per routing call
        clock_get_tick_count_ExpectAndReturn(10u);
        TEST_ASSERT_EQUAL_INT(ROUTER_STATUS_OK, router(&fixture.stage, &passenger, NULL));
        TEST_ASSERT_EQUAL_UINT8(4u, fixture.lanes[1].queue.size);
        TEST_ASSERT_EQUAL_UINT8(3u, fixture.lanes[0].queue.size);
        TEST_ASSERT_EQUAL_UINT8(2u, fixture.lanes[2].queue.size);

        // Restricted to lane 0 alone, the only lane in scope and one with room;
        // the clock is read once per routing call
        const router_params_t params = {
                .lane_group_offset = 0u,
                .lane_group_size = 1u,
        };
        clock_get_tick_count_ExpectAndReturn(10u);
        TEST_ASSERT_EQUAL_INT(ROUTER_STATUS_OK,
                        router(&fixture.stage, &passenger, &params));
        TEST_ASSERT_EQUAL_UINT8(4u, fixture.lanes[0].queue.size);
        TEST_ASSERT_EQUAL_UINT8(4u, fixture.lanes[1].queue.size);

        // Group full -> rejected even though lane 2 has room
        clock_get_tick_count_ExpectAndReturn(10u);
        TEST_ASSERT_EQUAL_INT(ROUTER_STATUS_LANES_FULL,
                        router(&fixture.stage, &passenger, &params));
        TEST_ASSERT_EQUAL_UINT8(2u, fixture.lanes[2].queue.size);
}

/**
 * @brief Restricts check-in routing to the lane group assigned to the passenger's flight slot.
 */
void test_stage_route_passenger_restricts_check_in_to_flight_group(void) {
	fixture.stage.lanes_per_flight = 1u;
	fixture.stage.router = router_policy_least_populated_lane;
	flight.gate_slot = 1u;

	TEST_ASSERT_EQUAL_INT(ROUTER_STATUS_OK,
			stage_route_passenger(&fixture.stage, &passenger));
	TEST_ASSERT_EQUAL_UINT8(0u, fixture.lanes[0].queue.size);
	TEST_ASSERT_EQUAL_UINT8(1u, fixture.lanes[1].queue.size);
	TEST_ASSERT_EQUAL_UINT8(0u, fixture.lanes[2].queue.size);

	fill_lane(1u, LANE_CAPACITY);
	TEST_ASSERT_EQUAL_INT(ROUTER_STATUS_LANES_FULL,
			stage_route_passenger(&fixture.stage, &passenger));
	TEST_ASSERT_EQUAL_UINT8(0u, fixture.lanes[0].queue.size);
	TEST_ASSERT_EQUAL_UINT8(0u, fixture.lanes[2].queue.size);

	flight.gate_slot = FLIGHT_GATE_SLOT_UNASSIGNED;
	TEST_ASSERT_EQUAL_INT(ROUTER_STATUS_INVALID,
			stage_route_passenger(&fixture.stage, &passenger));
}

/**
 * @brief Routes every flight only to its assigned gate lane and never spills into another lane.
 */
void test_gate_router_uses_assigned_slot_and_does_not_spill(void) {
        gate_fixture_init();

        for (uint8_t i = 0u; i < TEST_GATE_LANE_COUNT; i++) {
                TEST_ASSERT_EQUAL_INT(ROUTER_STATUS_OK,
                                gate_fixture_stage.router(&gate_fixture_stage,
                                        &gate_fixture_passengers[i], NULL));
                for (uint8_t lane = 0u; lane < TEST_GATE_LANE_COUNT; lane++) {
                        TEST_ASSERT_EQUAL_UINT8((lane <= i) ? 1u : 0u,
                                        gate_fixture_lanes[lane].queue.size);
                }
        }

        while (gate_fixture_lanes[0].queue.size < LANE_CAPACITY) {
                TEST_ASSERT_EQUAL_INT(QUEUE_STATUS_OK,
                                queue_push(&gate_fixture_lanes[0].queue,
                                        &gate_fixture_passengers[0],
                                        sizeof(passenger_t*)));
        }
        TEST_ASSERT_EQUAL_INT(ROUTER_STATUS_LANES_FULL,
                        gate_fixture_stage.router(&gate_fixture_stage,
                                &gate_fixture_passengers[0], NULL));
        for (uint8_t lane = 1u; lane < TEST_GATE_LANE_COUNT; lane++) {
                TEST_ASSERT_EQUAL_UINT8(1u, gate_fixture_lanes[lane].queue.size);
        }

        gate_fixture_deinit();
}

/**
 * @brief Rejects a flight without an assigned gate slot.
 */
void test_gate_router_rejects_unassigned_flight(void) {
        gate_fixture_init();
        flight_release_gate_slot(&gate_fixture_flights[0]);

        TEST_ASSERT_EQUAL_INT(ROUTER_STATUS_INVALID,
                        gate_fixture_stage.router(&gate_fixture_stage,
                                &gate_fixture_passengers[0], NULL));
        for (uint8_t lane = 0u; lane < TEST_GATE_LANE_COUNT; lane++) {
                TEST_ASSERT_EQUAL_UINT8(0u, gate_fixture_lanes[lane].queue.size);
        }

        gate_fixture_deinit();
}


/* Unity harness -------------------------------------------------------------*/
void setUp(void) {
	stage_fixture_init();
}

void tearDown(void) {
	stage_fixture_deinit();
}

int main(void) {
        UNITY_BEGIN();

        RUN_TEST(test_router_first_non_full_joins_lowest_index_lane_with_capacity);
        RUN_TEST(test_router_least_populated_joins_shortest_line_in_group);
        RUN_TEST(test_router_least_expected_serving_time_accounts_for_service_rates);
        RUN_TEST(test_stage_route_passenger_restricts_check_in_to_flight_group);
        RUN_TEST(test_gate_router_uses_assigned_slot_and_does_not_spill);
        RUN_TEST(test_gate_router_rejects_unassigned_flight);

        return UNITY_END();
}
