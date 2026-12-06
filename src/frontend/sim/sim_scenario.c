/* Includes ------------------------------------------------------------------*/
#include <stddef.h>

#include "sim_scenario.h"


/* Public functions ----------------------------------------------------------*/
// Skeleton stub: replaced by the module's implementation.
void sim_scenario_init(sim_scenario_t* scenario) {
	(void)scenario;
}

size_t sim_scenario_next(sim_scenario_t* scenario, uint32_t t_ms, uint8_t* out, size_t cap) {
	(void)scenario;
	(void)t_ms;
	(void)out;
	(void)cap;
	return (size_t)0;
}

bool sim_scenario_done(const sim_scenario_t* scenario) {
	(void)scenario;
	return false;
}

uint32_t sim_scenario_duration_ms(void) {
	return (uint32_t)0;
}
