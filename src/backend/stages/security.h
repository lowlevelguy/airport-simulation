#pragma once

#include "stage.h"


/* Configuration ---------------------------------------------------------------------------------*/
#define STAGE_DEPARTURE_SECURITY_LANE_COUNT			(4u)
#define STAGE_DEPARTURE_SECURITY_MEAN_SERVICE_SECONDS	(20.0f)


/* Exported variables ----------------------------------------------------------------------------*/
extern stage_t departure_security_stage;


/* Functions -------------------------------------------------------------------------------------*/
/**
 * @brief Initialises the security lanes and starts their servers.
 */
void security_init(void);

#ifdef BUILD_TESTING
/**
 * @brief Stops the security servers and releases their lane resources.
 */
void security_deinit(void);
#endif /* BUILD_TESTING */
