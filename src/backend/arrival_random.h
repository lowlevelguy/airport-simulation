#pragma once

#include <stdint.h>


/* Random stream domains -------------------------------------------------------------------------*/
typedef enum {
	ARRIVAL_RANDOM_DOMAIN_TOUCHDOWN = 1u,
	ARRIVAL_RANDOM_DOMAIN_CATEGORY = 2u,
	ARRIVAL_RANDOM_DOMAIN_PASSENGER_COUNT = 3u,
	ARRIVAL_RANDOM_DOMAIN_PASSENGER_RELEASE = 4u,
	ARRIVAL_RANDOM_DOMAIN_PASSPORT_SERVICE = 5u,
} arrival_random_domain_e;

/**
 * @brief Derives a deterministic per-flight or per-passenger stream.
 */
uint32_t arrival_random_seed(uint32_t master_seed, arrival_random_domain_e domain,
		uint32_t flight_id, uint32_t item_id);
