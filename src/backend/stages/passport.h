#pragma once

#include "stage.h"


/* Configuration ---------------------------------------------------------------------------------*/
#define STAGE_DEPARTURE_PASSPORT_LANE_COUNT			(6u)
#define STAGE_DEPARTURE_PASSPORT_MEAN_SERVICE_SECONDS	(180.0f)


/* Exported variables ----------------------------------------------------------------------------*/
extern stage_t departure_passport_stage;


/* Functions -------------------------------------------------------------------------------------*/
/**
 * @brief Initialises the passport-control lanes and starts their servers.
 */
void passport_init(void);

#ifdef BUILD_TESTING
/**
 * @brief Stops the passport-control servers and releases their lane resources.
 */
void passport_deinit(void);
#endif /* BUILD_TESTING */
