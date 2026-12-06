#pragma once

#include "stage.h"


/* Configuration ---------------------------------------------------------------------------------*/
#define STAGE_CHECK_IN_LANE_COUNT_PER_FLIGHT	(3u)
#define STAGE_CHECK_IN_MEAN_SERVICE_SECONDS		(300.0f)
#define STAGE_CHECK_IN_OPENS_T_MINUS_TICKS		STAGE_MINUTES_TO_TICKS(180u)
#define STAGE_CHECK_IN_CLOSES_T_MINUS_TICKS		STAGE_MINUTES_TO_TICKS(60u)


/* Exported variables ----------------------------------------------------------------------------*/
extern stage_t check_in_stage;


/* Functions -------------------------------------------------------------------------------------*/
/**
 * @brief Initialises the check-in lanes and starts their servers.
 */
void check_in_init(void);

#ifdef BUILD_TESTING
/**
 * @brief Stops the check-in servers and releases their lane resources.
 */
void check_in_deinit(void);
#endif /* BUILD_TESTING */
