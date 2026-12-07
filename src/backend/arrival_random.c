#include "arrival_random.h"
#include "random.h"


/* Public functions ------------------------------------------------------------------------------*/
uint32_t arrival_random_seed(uint32_t master_seed, arrival_random_domain_e domain,
		uint32_t flight_id, uint32_t item_id) {
	const uint32_t flight_seed = random_stream_derive_seed(master_seed,
		(uint32_t)domain, flight_id);
	return random_stream_derive_seed(flight_seed, (uint32_t)domain, item_id);
}
