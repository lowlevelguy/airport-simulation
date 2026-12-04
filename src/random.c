#include <math.h>
#include <assert.h>
#include <pthread.h>

#include "random.h"


/* Private variables -----------------------------------------------------------------------------*/
static uint32_t seed = 0xDEADBEEF;
static pthread_mutex_t random_mutex = PTHREAD_MUTEX_INITIALIZER;


/* Private functions -----------------------------------------------------------------------------*/
/**
 * @brief Generates a pseudo-random number, emulating sampling from a uniform distribution on the
 * set of integers {1, 2, ..., @c UINT32_MAX}.
 */
static uint32_t xorshift32(void) {
	(void)pthread_mutex_lock(&random_mutex);
	uint32_t new = seed;

	new ^= new << 13;
	new ^= new >> 17;
	new ^= new << 5;

	seed = new;
	(void)pthread_mutex_unlock(&random_mutex);
	return new;
}


/* Public functions ------------------------------------------------------------------------------*/
float exponential_rand(float mean, float cap) {
	assert(cap > 0);

	float uniform = (float)(xorshift32() - 1) / (float)UINT32_MAX;
	float exp = -mean * logf(1.0f - uniform);

	if (exp > cap) {
		return cap;
	} else {
		return exp;
	}
}
