#include <stdatomic.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <pthread.h>

#include "clock.h"


/* Macros ----------------------------------------------------------------------------------------*/
#define REALTIME_NS_PER_TICK	(SIMULATION_MS_PER_TICK * 1000000L \
								/ REALTIME_TO_SIMULATION_MULTIPLIER)
#ifndef ALARM_COUNT
#define ALARM_COUNT				(64)
#endif /* ALARM_COUNT */

#ifndef BUILD_TESTING
#define STATIC static
#else
#define STATIC
#endif


/* Private types ---------------------------------------------------------------------------------*/
typedef struct {
	tick_t remaining_ticks;
	pthread_mutex_t mutex;
	pthread_cond_t elapsed_condition;
} alarm_t;


/* Private variables -----------------------------------------------------------------------------*/
STATIC _Atomic tick_t tick_count = 0;
static _Atomic bool tick_limit_enabled = true;
static alarm_t alarms[ALARM_COUNT] = {0};


/* Private functions -----------------------------------------------------------------------------*/
/**
 * @brief Systick ISR-like thread. Increments clock tick, decrements remaining alarm ticks, and
 * broadcasts expired alarms.
 *
 * @param params: unused
 * @return unused; NULL
 */
// Not STATIC; it is not exported to any test.
static void* clock_thread(void* params) {
	(void)params;
	
	struct timespec timer = {
		.tv_sec = 0,
		.tv_nsec = REALTIME_NS_PER_TICK,
	};


	while (true) {
		const tick_t now = (tick_t)(atomic_fetch_add_explicit(&tick_count, 1u,
			memory_order_relaxed) + 1u);

		if ((now == (tick_t)UINT16_MAX)
				&& (atomic_load_explicit(&tick_limit_enabled, memory_order_relaxed)
					== true)) {
			/* Overflow safety: the next increment would wrap the 16-bit tick to 0 and
			 * silently corrupt every deadline comparison in the system. Shut the process
			 * down loudly instead (the run must fit the tick window, SAD-06). Buffered
			 * event-log rows are flushed by exit(); in-memory arrival records are lost,
			 * which is acceptable for a run that has already overrun its window. */
			(void)fprintf(stderr,
				"simulation tick limit reached (UINT16_MAX): shutting down before wrap\n");
			exit(1);
		}

		for (int i = 0; i < ALARM_COUNT; i++) {
			pthread_mutex_lock(&alarms[i].mutex);

			if (alarms[i].remaining_ticks > 0) {
				alarms[i].remaining_ticks--;

				if (alarms[i].remaining_ticks == 0) {
					pthread_cond_broadcast(&alarms[i].elapsed_condition);
				}
			}
			
			pthread_mutex_unlock(&alarms[i].mutex);
		}

		nanosleep(&timer, NULL);
	}

	return NULL;
}


/* Public functions ------------------------------------------------------------------------------*/
void clock_set_tick_limit_enabled(bool enabled) {
	atomic_store_explicit(&tick_limit_enabled, enabled, memory_order_relaxed);
}

void clock_init(void) {
	pthread_attr_t thread_attr;
	pthread_attr_init(&thread_attr);
	pthread_attr_setdetachstate(&thread_attr, PTHREAD_CREATE_DETACHED);

	for (int i = 0; i < ALARM_COUNT; i++) {
		pthread_mutex_init(&alarms[i].mutex, NULL);
		pthread_cond_init(&alarms[i].elapsed_condition, NULL);
	}

	pthread_t clock_thread_id;
	pthread_create(&clock_thread_id, &thread_attr, clock_thread, NULL);
}

clock_status_e clock_set_alarm(tick_t duration) {
	if (duration == 0) {
		return CLOCK_STATUS_OK;
	}

	for (int i = 0; i < ALARM_COUNT; i++) {
		pthread_mutex_lock(&alarms[i].mutex);

		// Alarm slot is free iff remaining_ticks == 0
		if (alarms[i].remaining_ticks == 0) {
			alarms[i].remaining_ticks = duration;
			
			pthread_cond_wait(&alarms[i].elapsed_condition, &alarms[i].mutex);
			pthread_mutex_unlock(&alarms[i].mutex);

			return CLOCK_STATUS_OK;
		}

		pthread_mutex_unlock(&alarms[i].mutex);
	}

	// No free alarm slots
	return CLOCK_STATUS_ALARMS_FULL;
}

clock_status_e clock_set_alarm_until(tick_t deadline) {
	tick_t now = clock_get_tick_count();

	if (deadline <= now) {
		return CLOCK_STATUS_OK;
	}

	return clock_set_alarm((tick_t)(deadline - now));
}

tick_t clock_get_tick_count(void) {
	return atomic_load_explicit(&tick_count, memory_order_relaxed);
}
