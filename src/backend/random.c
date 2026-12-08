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

/**
 * @brief Advances one xorshift32 state.
 */
static uint32_t random_xorshift_state(uint32_t* state) {
	uint32_t value = *state;

	value ^= value << 13;
	value ^= value >> 17;
	value ^= value << 5;
	*state = value;
	return value;
}


/* Public functions ------------------------------------------------------------------------------*/
void random_stream_init(random_stream_t* stream, uint32_t stream_seed) {
	assert(stream != NULL);
	stream->state = (stream_seed == 0u) ? 0x6D2B79F5u : stream_seed;
}

uint32_t random_stream_derive_seed(uint32_t master_seed, uint32_t domain_id,
		uint32_t item_id) {
	uint32_t value = master_seed ^ (domain_id * 0x9E3779B9u) ^ (item_id * 0x85EBCA6Bu);
	value ^= value >> 16;
	value *= 0x7FEB352Du;
	value ^= value >> 15;
	value *= 0x846CA68Bu;
	value ^= value >> 16;
	return (value == 0u) ? 0x6D2B79F5u : value;
}

uint32_t random_stream_next(random_stream_t* stream) {
	assert(stream != NULL);
	return random_xorshift_state(&stream->state);
}

uint32_t random_stream_uniform_uint(random_stream_t* stream, uint32_t upper_bound) {
	assert(stream != NULL);
	assert(upper_bound > 0u);
	return random_stream_next(stream) % upper_bound;
}

float random_stream_exp(random_stream_t* stream, float mean, float cap) {
	assert(stream != NULL);
	assert(mean > 0.0f);
	assert(cap > 0.0f);
	const uint32_t value = random_stream_next(stream);
	const float uniform = (float)(value - 1u) / (float)UINT32_MAX;
	const float sample = -mean * logf(1.0f - uniform);
	return (sample > cap) ? cap : sample;
}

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
