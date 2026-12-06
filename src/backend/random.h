#pragma once

#include <stdint.h>

typedef struct {
	uint32_t state;
} random_generator_t;

/**
 * @brief Initialises an independent pseudo-random generator.
 *
 * A zero seed is mapped to a fixed non-zero state because xorshift32 cannot advance from zero.
 *
 * @param generator generator state to initialise
 * @param seed initial seed
 */
void random_generator_init(random_generator_t* generator, uint32_t seed);

/**
 * @brief Returns a uniform integer in [0, @p upper_bound).
 *
 * @param generator generator state
 * @param upper_bound exclusive upper bound; must be greater than zero
 */
uint32_t random_generator_bounded(random_generator_t* generator, uint32_t upper_bound);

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
 * @brief Permutes @p buffer in place, interpreting it as an array of @p element_count many elements
 * of @p element_size size in bytes, using the Fisher-Yates algorithm.
 *
 * @param buffer: buffer to permute
 * @param element_size: size of the buffer's elements in bytes
 * @param element_count: number of elements the buffer holds
 */
void random_permute_fisher_yates(void* buffer, uint8_t element_size, uint8_t element_count);
