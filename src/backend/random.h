#pragma once

#include <stdint.h>


/* Types -----------------------------------------------------------------------------------------*/
typedef struct {
	uint32_t state;
} random_stream_t;


/* Stream functions ------------------------------------------------------------------------------*/
/**
 * @brief Initialises an independent deterministic random stream.
 *
 * A zero seed is mapped to a fixed non-zero state because xorshift32 cannot escape zero.
 */
void random_stream_init(random_stream_t* stream, uint32_t seed);

/**
 * @brief Returns the next 32-bit value from @p stream.
 */
uint32_t random_stream_next(random_stream_t* stream);

/**
 * @brief Derives a stable stream seed from a master seed and domain identifiers.
 */
uint32_t random_stream_derive_seed(uint32_t master_seed, uint32_t domain_id,
		uint32_t item_id);

/**
 * @brief Returns a uniform integer in [0, @p upper_bound) from @p stream.
 */
uint32_t random_stream_uniform_uint(random_stream_t* stream, uint32_t upper_bound);

/**
 * @brief Samples a capped exponential value using only @p stream.
 */
float random_stream_exp(random_stream_t* stream, float mean, float cap);

/**
 * @brief Returns a positive real sampled from an exponential distribution of mean @p mean, or
 * @p cap when the sampled value exceeds it.
 *
 * @param mean: mean of exponential distribution to sample from; 1/lambda
 * @param cap: the desired ceiling of values
 *
 * @warning Aborts on @c cap<=0.
 */
float random_exp(float mean, float cap);

/**
 * @brief Returns a uniform integer in [0, @p upper_bound) from the global generator.
 *
 * @param upper_bound exclusive upper bound; must be greater than zero
 */
uint32_t random_uniform_uint(uint32_t upper_bound);

/**
 * @brief Permutes @p buffer in place, interpreting it as an array of @p element_count many elements
 * of @p element_size size in bytes, using the Fisher-Yates algorithm.
 *
 * @param buffer: buffer to permute
 * @param element_size: size of the buffer's elements in bytes
 * @param element_count: number of elements the buffer holds
 */
void random_permute_fisher_yates(void* buffer, uint8_t element_size, uint8_t element_count);
