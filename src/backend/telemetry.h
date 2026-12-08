#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "arrival_passenger.h"
#include "event_log.h"
#include "flight.h"
#include "passenger.h"


/* Types -----------------------------------------------------------------------------------------*/
typedef enum {
	TELEMETRY_STATUS_OK,
	TELEMETRY_STATUS_INVALID,
	TELEMETRY_STATUS_ALREADY_INITIALISED,
	TELEMETRY_STATUS_NOT_INITIALISED,
	TELEMETRY_STATUS_THREAD_ERROR,
	TELEMETRY_STATUS_EVENT_LOG_ERROR,
	TELEMETRY_STATUS_STATE_FULL,
	TELEMETRY_STATUS_STATE_ERROR,
} telemetry_status_e;

typedef struct {
	const char* socket_path;
	const char* event_log_path;
	uint16_t snapshot_period_ms;
	uint16_t heartbeat_period_ms;
} telemetry_config_t;


/* Functions -------------------------------------------------------------------------------------*/
/**
 * @brief Fills @p config with the local GUI socket and CSV event-log defaults.
 */
void telemetry_config_default(telemetry_config_t* config);

/**
 * @brief Opens the event log and telemetry socket destination.
 *
 * Initialise telemetry before creating flights or passengers.
 */
telemetry_status_e telemetry_init(const telemetry_config_t* config);

/**
 * @brief Starts the telemetry sender thread.
 */
telemetry_status_e telemetry_start(void);

/**
 * @brief Stops and joins the sender thread after draining pending updates.
 */
telemetry_status_e telemetry_stop(void);

/**
 * @brief Flushes the event log and closes telemetry resources after the sender has stopped.
 */
telemetry_status_e telemetry_deinit(void);

/**
 * @brief Marks a flight live and reports its creation and assigned gate.
 */
telemetry_status_e telemetry_flight_created(const flight_t* flight);

/**
 * @brief Removes a completed flight from snapshots.
 */
telemetry_status_e telemetry_flight_finished(const flight_t* flight);

/**
 * @brief Adds a passenger to the observer state before its check-in arrival.
 */
telemetry_status_e telemetry_passenger_created(const passenger_t* passenger);

/**
 * @brief Records a passenger entering or moving to a lane or the gate waiting area.
 */
telemetry_status_e telemetry_passenger_moved(const passenger_t* passenger,
		uint8_t stage, uint8_t lane);

/**
 * @brief Records passenger departure, deadline miss or boarding completion.
 */
telemetry_status_e telemetry_passenger_removed(const passenger_t* passenger,
		event_log_type_e reason);

/**
 * @brief Records an aircraft phase change for @p flight (wire only; no CSV row — the aircraft
 * stages write those separately).
 *
 * @param flight: flight whose aircraft changed phase (departure or arrival record)
 * @param aircraft_phase: a gui_aircraft_phase_e value
 * @param planned_ticks: planned duration of the phase in ticks, or 0 when unknown; quantised
 * to the wire duration code (GUI_AIRCRAFT_DURATION_TICKS_PER_CODE ticks per code)
 *
 * @note The phase and its duration code are remembered for snapshots. A no-op returning OK
 * before telemetry_init(), like the other observers.
 */
telemetry_status_e telemetry_aircraft_moved(const flight_t* flight, uint8_t aircraft_phase,
		tick_t planned_ticks);

/**
 * @brief Adds an arriving passenger to the observer state (wire only; no CSV row — the
 * arriving consumer writes those itself).
 */
telemetry_status_e telemetry_arrival_passenger_created(const arrival_passenger_t* passenger);

/**
 * @brief Records an arriving passenger entering a lane (DEPLANE by gate, or PASSPORT).
 */
telemetry_status_e telemetry_arrival_passenger_moved(const arrival_passenger_t* passenger,
		uint8_t stage, uint8_t lane);

/**
 * @brief Records an arriving passenger leaving the system (exited landside).
 */
telemetry_status_e telemetry_arrival_passenger_removed(const arrival_passenger_t* passenger);

/**
 * @brief Logs a telemetry failure and aborts when an observation was not recorded.
 */
void telemetry_require_ok(telemetry_status_e status, const char* operation);
