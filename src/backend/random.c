#include <string.h>
#include <math.h>
#include <assert.h>
#include <pthread.h>

#include "random.h"

/* Macros ----------------------------------------------------------------------------------------*/
#define U8_PTR(x)	((uint8_t*)(x))


/* Private variables -----------------------------------------------------------------------------*/
static uint32_t seed = 0xDEADBEEF;
static pthread_mutex_t random_mutex = PTHREAD_MUTEX_INITIALIZER;


/* Private functions -----------------------------------------------------------------------------*/
/**
 * @brief Generates a pseudo-random number, emulating sampling from a uniform distribution on the
 * set of integers {1, 2, ..., @c UINT32_MAX}.
 */
static uint32_t xorshift32(void) {
	pthread_mutex_lock(&random_mutex);
	uint32_t new = seed;

	new ^= new << 13;
	new ^= new >> 17;
	new ^= new << 5;

	seed = new;
	pthread_mutex_unlock(&random_mutex);
	return new;
}


/* Public functions ------------------------------------------------------------------------------*/
float random_exp(float mean, float cap) {
	assert(cap > 0);

	float uniform = (float)(xorshift32() - 1) / (float)UINT32_MAX;
	float exp = -mean * logf(1.0f - uniform);

	return (exp > cap) ? cap : exp;
}

uint32_t random_uniform_uint(uint32_t upper_bound) {
	assert(upper_bound > 0u);

	// Modulo bias is negligible for the small bounds used here.
	return xorshift32() % upper_bound;
}

void random_permute_fisher_yates(void* buffer, uint8_t element_size, uint8_t element_count) {
	assert(buffer != NULL);
	assert(element_size > 0);
	assert(element_count > 0);

	uint8_t tmp[UINT8_MAX];
	for (uint8_t i = element_count-1; i >= 1; i--) {
		uint8_t j = (uint8_t)(xorshift32() % (uint32_t)(i + 1u));

		// Permute buffer[i] and buffer[j]
		memcpy(tmp, U8_PTR(buffer) + i * element_size, element_size);
		memcpy(U8_PTR(buffer) + i * element_size, U8_PTR(buffer) + j * element_size, element_size);
		memcpy(U8_PTR(buffer) + j * element_size, tmp, element_size);
	}
}
