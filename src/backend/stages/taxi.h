#pragma once

#include "stage.h"


/* Configuration ---------------------------------------------------------------------------------*/
#define STAGE_TAXI_LANE_COUNT						(1u)

/* Mean and cap taxi durations in seconds: plan §4 (EUROCONTROL CODA 2019 taxi means, caps are
 * the truncations of the exponential draws). One server per direction, as drawn. Taxi-out is
 * split at the stand: a pushback segment, then the taxi itself; the means sum to the §4
 * taxi-out mean (2 min + 8 min = 10 min). */
#define STAGE_TAXI_IN_MEAN_SERVICE_SECONDS		(372.0f)
#define STAGE_TAXI_IN_SERVICE_CAP_SECONDS			(1200.0f)
#define STAGE_TAXI_PUSHBACK_MEAN_SERVICE_SECONDS	(120.0f)
#define STAGE_TAXI_PUSHBACK_SERVICE_CAP_SECONDS	(600.0f)
#define STAGE_TAXI_OUT_MEAN_SERVICE_SECONDS		(480.0f)
#define STAGE_TAXI_OUT_SERVICE_CAP_SECONDS		(1800.0f)


/* Exported variables ----------------------------------------------------------------------------*/
extern stage_t taxi_in_stage;
extern stage_t taxi_out_stage;


/* Functions -------------------------------------------------------------------------------------*/
/**
 * @brief Initialises the taxi-in lane and starts its server (forwards completions to on-block).
 */
void taxi_in_init(void);

/**
 * @brief Drains and stops the taxi-in server and releases its lane resources.
 */
void taxi_in_deinit(void);

/**
 * @brief Initialises the taxi-out lane and starts its server (forwards completions to the
 * takeoff runway).
 */
void taxi_out_init(void);

/**
 * @brief Drains and stops the taxi-out server and releases its lane resources.
 */
void taxi_out_deinit(void);
