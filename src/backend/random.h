#pragma once

#include <stdint.h>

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
