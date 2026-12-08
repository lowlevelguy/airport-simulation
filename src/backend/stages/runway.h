#pragma once

#include "stage.h"


/* Configuration ---------------------------------------------------------------------------------*/
#define STAGE_RUNWAY_LANE_COUNT					(1u)

/* Separations and occupancy in plan §4: grant-to-grant minima per runway direction, and mean /
 * cap occupancy durations in seconds (published ROT standards and measurements). */
#define STAGE_RUNWAY_LANDING_SEPARATION_TICKS \
	SIMULATION_MS_TO_TICKS(100u * 1000u)
#define STAGE_RUNWAY_TAKEOFF_SEPARATION_TICKS \
	SIMULATION_MS_TO_TICKS(120u * 1000u)
#define STAGE_RUNWAY_LANDING_MEAN_SERVICE_SECONDS		(55.0f)
#define STAGE_RUNWAY_LANDING_SERVICE_CAP_SECONDS		(120.0f)
#define STAGE_RUNWAY_TAKEOFF_MEAN_SERVICE_SECONDS		(90.0f)
#define STAGE_RUNWAY_TAKEOFF_SERVICE_CAP_SECONDS		(180.0f)


/* Exported variables ----------------------------------------------------------------------------*/
extern stage_t runway_landing_stage;
extern stage_t runway_takeoff_stage;


/* Functions -------------------------------------------------------------------------------------*/
/**
 * @brief Initialises the landing runway lane and starts its server (forwards completions to
 * taxi-in).
 */
void runway_landing_init(void);

/**
 * @brief Drains and stops the landing runway server and releases its lane resources.
 */
void runway_landing_deinit(void);

/**
 * @brief Initialises the takeoff runway lane and starts its server (completions leave the
 * system).
 */
void runway_takeoff_init(void);

/**
 * @brief Drains and stops the takeoff runway server and releases its lane resources.
 */
void runway_takeoff_deinit(void);
