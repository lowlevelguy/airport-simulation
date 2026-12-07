#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <math.h>


/* Macros ----------------------------------------------------------------------------------------*/
#ifndef REALTIME_TO_SIMULATION_MULTIPLIER
#define REALTIME_TO_SIMULATION_MULTIPLIER	(80u)	// simulation seconds per realtime second
#endif /* REALTIME_TO_SIMULATION_MULTIPLIER */
#define SIMULATION_MS_PER_TICK				(500u)	// resolution of the clock
#define SIMULATION_MS_TO_TICKS(x) \
	((tick_t)ceil((double)(x) / (double)SIMULATION_MS_PER_TICK))


/* Types -----------------------------------------------------------------------------------------*/
typedef uint16_t tick_t;

typedef enum {
	CLOCK_STATUS_OK,
	CLOCK_STATUS_ALARMS_FULL,
} clock_status_e ;


/* Functions -------------------------------------------------------------------------------------*/
/**
 * @brief Initialises the clock: mutexes, conditions, and starts the clock thread.
 */
void clock_init(void);

/**
 * @brief Enables or disables the automatic shutdown when the tick reaches UINT16_MAX.
 *
 * The shutdown (enabled by default) protects a running simulation from the 16-bit tick
 * wrapping underneath its deadline comparisons. Callers disarm it once their run is over:
 * afterwards the tick may wrap harmlessly during process teardown.
 *
 * @param enabled: true to arm the tick-limit shutdown
 */
void clock_set_tick_limit_enabled(bool enabled);

/**
 * @brief Sets an alarm for the specified duration in ticks, and blocks the calling thread until
 * the alarm fires.
 *
 * @param duration: number of ticks to block for
 */
clock_status_e clock_set_alarm(tick_t duration);

/**
 * @brief Blocks until the absolute tick count reaches @p deadline.
 *
 * @param deadline: absolute tick at which to wake; returns immediately if it has passed
 */
clock_status_e clock_set_alarm_until(tick_t deadline);

/**
 * @brief Returns the current tick count, asynchronously.
 */
tick_t clock_get_tick_count(void);
