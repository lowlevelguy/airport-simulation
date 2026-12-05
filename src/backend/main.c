#include <stdio.h>
#include <pthread.h>
#include <time.h>

#include "clock.h"

void* thread_func(void* params) {
	(void)params;

	tick_t before_ticks, after_ticks;
	struct timespec before, after;
	for (int i = 40; i <= 320; i *= 2) {
		clock_gettime(CLOCK_MONOTONIC, &before);
		before_ticks = clock_get_tick_count();
		
		clock_set_alarm(i);

		after_ticks = clock_get_tick_count();
		clock_gettime(CLOCK_MONOTONIC, &after);

		long dur =
			(after.tv_sec - before.tv_sec) * (long)1e6 + (after.tv_nsec - before.tv_nsec) / 1000;

		printf("[i=%d] Waited: %d ticks. %s. And %ld us. %s.\n",
				i, after_ticks - before_ticks,
				(after_ticks - before_ticks == i) ? "As expected" : "Unexpected",
				dur, (dur == i * 6250) ? "As expected" : "Unexpected");
	}

	return NULL;
}


int main(void) {
	pthread_t th;

	clock_init();	
	pthread_create(&th, NULL, thread_func, NULL);
	pthread_join(th, NULL);

	return 0;
}
