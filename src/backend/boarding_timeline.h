#pragma once

#include <pthread.h>
#include <stdbool.h>
#include <stdatomic.h>
#include <stdint.h>

#include "flight.h"
#include "stage.h"


/* Types -----------------------------------------------------------------------------------------*/
typedef enum {
	BOARDING_TIMELINE_STATUS_OK,
	BOARDING_TIMELINE_STATUS_CLOSED,
	BOARDING_TIMELINE_STATUS_INVALID,
	BOARDING_TIMELINE_STATUS_CLOCK_ERROR,
	BOARDING_TIMELINE_STATUS_ROUTER_ERROR,
	BOARDING_TIMELINE_STATUS_THREAD_ERROR,
} boarding_timeline_status_e;

typedef struct {
	flight_t* flight;
	stage_t* gate_stage;
	tick_t join_times[GATE_WAITING_AREA_CAPACITY];
	uint8_t join_count;
	uint8_t joined_count;
	uint8_t missed_count;
	uint8_t cancelled_join_count;
	_Atomic bool close_requested;
	pthread_t thread;
	bool started;
	boarding_timeline_status_e result;
} boarding_timeline_t;


/* Functions -------------------------------------------------------------------------------------*/
/**
 * @brief Builds the flight's sorted boarding join schedule.
 *
 * Each registered passenger receives one join event. Two thirds of phase draws target T-50 to
 * T-40, and one third target T-40 to T-15. The end of each interval is exclusive.
 *
 * @return BOARDING_TIMELINE_STATUS_OK on success, otherwise INVALID
 */
boarding_timeline_status_e boarding_timeline_init(boarding_timeline_t* timeline,
		flight_t* flight, stage_t* target_stage);

/**
 * @brief Starts the per-flight timeline worker.
 *
 * The owner must close the flight's gate waiting area at T-15 (or during shutdown) so a worker
 * blocked waiting for a passenger can stop and account for remaining passengers.
 */
boarding_timeline_status_e boarding_timeline_start(boarding_timeline_t* timeline);

/**
 * @brief Closes the flight's waiting area and wakes a timeline waiting for a passenger.
 */
void boarding_timeline_close(boarding_timeline_t* timeline);

/**
 * @brief Joins the timeline worker and returns its completion status.
 */
boarding_timeline_status_e boarding_timeline_join(boarding_timeline_t* timeline);
