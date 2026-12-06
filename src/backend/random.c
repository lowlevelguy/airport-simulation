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
 * @brief Advances a xorshift32 state.
 */
static uint32_t xorshift32_state(uint32_t* state) {
	uint32_t value = *state;
	value ^= value << 13;
	value ^= value >> 17;
	value ^= value << 5;
	*state = value;
	return value;
}

/**
 * @brief Generates a pseudo-random number, emulating sampling from a uniform distribution on the
 * set of integers {1, 2, ..., @c UINT32_MAX}.
 */
static uint32_t xorshift32(void) {
	pthread_mutex_lock(&random_mutex);
	uint32_t value = xorshift32_state(&seed);
	pthread_mutex_unlock(&random_mutex);
	return value;
}


/* Public functions ------------------------------------------------------------------------------*/
void random_generator_init(random_generator_t* generator, uint32_t initial_seed) {
	assert(generator != NULL);

	generator->state = (initial_seed == 0u) ? 0xDEADBEEFu : initial_seed;
}

uint32_t random_generator_bounded(random_generator_t* generator, uint32_t upper_bound) {
	assert(generator != NULL);
	assert(upper_bound > 0u);

	const uint32_t threshold = (uint32_t)(0u - upper_bound) % upper_bound;
	uint32_t value;
	do {
		value = xorshift32_state(&generator->state);
	} while (value < threshold);

	return value % upper_bound;
}

float random_exp(float mean, float cap) {
	assert(cap > 0);

	float uniform = (float)(xorshift32() - 1) / (float)UINT32_MAX;
	float exp = -mean * logf(1.0f - uniform);

	if (exp > cap) {
		return cap;
	} else {
		return exp;
	}
}

void random_permute_fisher_yates(void* buffer, uint8_t element_size, uint8_t element_count) {
	assert(buffer != NULL);
	assert(element_size > 0);
	assert(element_count > 0);

	uint8_t tmp[UINT8_MAX];
	for (uint8_t i = element_count-1; i >= 1; i--) {
		uint8_t j = xorshift32() % i;

		// Permute buffer[i] and buffer[j]
		memcpy(tmp, U8_PTR(buffer) + i * element_size, element_size);
		memcpy(U8_PTR(buffer) + i * element_size, U8_PTR(buffer) + j * element_size, element_size);
		memcpy(U8_PTR(buffer) + j * element_size, tmp, element_size);
	}
}
