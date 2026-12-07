#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <pthread.h>
#include <stdatomic.h>

#include "arrival_passenger.h"
#include "queue.h"

#define ARRIVAL_PASSPORT_MAX_LANES (8u)
#define ARRIVAL_PASSPORT_MAX_CAPACITY (60u)

typedef struct arrival_passport arrival_passport_t;

typedef struct {
	uint8_t lane_count;
	uint8_t capacity;
	uint32_t mean_service_seconds;
	uint32_t seed;
} arrival_passport_config_t;

typedef struct {
	queue_t queue;
	arrival_passenger_t* items[ARRIVAL_PASSPORT_MAX_CAPACITY];
	pthread_mutex_t mutex;
	pthread_cond_t available;
	pthread_t server;
	uint8_t index;
	bool stop;
	bool started;
	uint32_t seed;
	uint32_t mean_seconds;
	arrival_passport_t* passport;
	tick_t tail_finish_tick;
	tick_t planned_wait_starts[ARRIVAL_PASSPORT_MAX_CAPACITY];
	uint8_t planned_wait_count;
} arrival_passport_lane_t;

struct arrival_passport {
	arrival_passport_config_t config;
	arrival_passport_lane_t lanes[ARRIVAL_PASSPORT_MAX_LANES];
	pthread_mutex_t routing_mutex;
	_Atomic bool worker_error;
	uint8_t initialized_lane_count;
	bool routing_mutex_initialized;
	bool initialized;
};

bool arrival_passport_init(arrival_passport_t* passport,
		const arrival_passport_config_t* config);
bool arrival_passport_start(arrival_passport_t* passport);
bool arrival_passport_submit(arrival_passport_t* passport, arrival_passenger_t* passenger,
		uint8_t* selected_lane);
bool arrival_passport_submit_at(arrival_passport_t* passport,
		arrival_passenger_t* passenger, tick_t requested_tick, uint8_t* selected_lane);
bool arrival_passport_wait_complete(arrival_passport_t* passport,
		arrival_passenger_t* passenger);
void arrival_passport_stop(arrival_passport_t* passport);
void arrival_passport_deinit(arrival_passport_t* passport);
