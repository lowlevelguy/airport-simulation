#include <stdint.h>

#include "unity.h"

#include "random.h"


/* Unit tests ------------------------------------------------------------------------------------*/
void test_equal_seeds_produce_equal_sequences(void) {
	random_stream_t left;
	random_stream_t right;
	random_stream_init(&left, 12345u);
	random_stream_init(&right, 12345u);

	for (uint8_t i = 0u; i < 32u; i++) {
		TEST_ASSERT_EQUAL_UINT32(random_stream_next(&left), random_stream_next(&right));
	}
}

void test_stream_interleaving_does_not_change_a_stream_sequence(void) {
	random_stream_t reference;
	random_stream_t first;
	random_stream_t second;
	random_stream_init(&reference, 77u);
	random_stream_init(&first, 77u);
	random_stream_init(&second, 991u);

	for (uint8_t i = 0u; i < 32u; i++) {
		const uint32_t expected = random_stream_next(&reference);
		(void)random_stream_next(&second);
		TEST_ASSERT_EQUAL_UINT32(expected, random_stream_next(&first));
	}
}

void test_distinct_seeds_have_distinct_initial_values(void) {
	random_stream_t first;
	random_stream_t second;
	random_stream_init(&first, 1u);
	random_stream_init(&second, 2u);

	TEST_ASSERT_NOT_EQUAL(random_stream_next(&first), random_stream_next(&second));
}

void test_zero_seed_is_mapped_to_nonzero_repeatable_state(void) {
	random_stream_t zero_seed;
	random_stream_t mapped_seed;
	random_stream_init(&zero_seed, 0u);
	random_stream_init(&mapped_seed, 0x6D2B79F5u);

	TEST_ASSERT_EQUAL_UINT32(random_stream_next(&zero_seed),
		random_stream_next(&mapped_seed));
}

void test_uniform_values_stay_below_upper_bound(void) {
	random_stream_t stream;
	random_stream_init(&stream, 123u);

	for (uint8_t i = 0u; i < 64u; i++) {
		TEST_ASSERT_LESS_THAN_UINT32(7u, random_stream_uniform_uint(&stream, 7u));
	}
}

void test_exponential_sample_is_positive_and_capped(void) {
	random_stream_t stream;
	random_stream_init(&stream, 456u);

	for (uint8_t i = 0u; i < 64u; i++) {
		const float sample = random_stream_exp(&stream, 180.0f, 900.0f);
		TEST_ASSERT_TRUE(sample > 0.0f);
		TEST_ASSERT_TRUE(sample <= 900.0f);
	}
}


/* Unity runner ----------------------------------------------------------------------------------*/
void setUp(void) {}
void tearDown(void) {}

int main(void) {
	UNITY_BEGIN();
	RUN_TEST(test_equal_seeds_produce_equal_sequences);
	RUN_TEST(test_stream_interleaving_does_not_change_a_stream_sequence);
	RUN_TEST(test_distinct_seeds_have_distinct_initial_values);
	RUN_TEST(test_zero_seed_is_mapped_to_nonzero_repeatable_state);
	RUN_TEST(test_uniform_values_stay_below_upper_bound);
	RUN_TEST(test_exponential_sample_is_positive_and_capped);
	return UNITY_END();
}
