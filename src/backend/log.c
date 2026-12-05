#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif /* _POSIX_C_SOURCE */


/* Includes --------------------------------------------------------------------------------------*/
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "clock.h"

#include "log.h"


/* Macros ----------------------------------------------------------------------------------------*/
#define LOG_NSEC_PER_USEC		1000L

#if (LOG_BUILD_LEVEL >= LOG_BUILD_LEVEL_DEBUG)
#define LOG_DEFAULT_LEVEL		LOG_LEVEL_DEBUG
#elif (LOG_BUILD_LEVEL >= LOG_BUILD_LEVEL_RELEASE)
#define LOG_DEFAULT_LEVEL		LOG_LEVEL_INFO
#else
#define LOG_DEFAULT_LEVEL		LOG_LEVEL_NONE
#endif /* LOG_BUILD_LEVEL */


/* Types -----------------------------------------------------------------------------------------*/
typedef struct {
	pthread_mutex_t mutex;
	uint64_t seq;
	FILE* file;
	log_config_t config;
	char msg_buf[LOG_LINE_MAX_BYTES];
	char line_buf[LOG_LINE_MAX_BYTES];
} log_state_t;


/* Private variables -----------------------------------------------------------------------------*/
static log_state_t logger = {
	.mutex = PTHREAD_MUTEX_INITIALIZER,
	.seq = 0u,
	.file = NULL,
	.config = {0},
	.msg_buf = {0},
	.line_buf = {0},
};


/* Private functions -----------------------------------------------------------------------------*/
/**
 * @brief Maps a log level to its short tag.
 */
static const char* log_level_tag(LogLevel_e level) {
	switch (level) {
		case LOG_LEVEL_ERROR:	return "ERR";
		case LOG_LEVEL_INFO:	return "INF";
		case LOG_LEVEL_DEBUG:	return "DBG";
		case LOG_LEVEL_NONE:	return "---";
		default:				return "UNK";
	}
}

/**
 * @brief Checks whether @p level passes the active @p threshold. Called under the lock.
 */
static bool log_is_enabled(LogLevel_e threshold, LogLevel_e level) {
	return (level > LOG_LEVEL_NONE) && (threshold >= level);
}

/**
 * @brief Formats and dispatches one entry. The caller holds @c logger.mutex.
 */
static LogStatus_e log_commit_locked(LogLevel_e level, const char* file, const char* func,
	uint32_t line, const char* fmt, va_list args) {
	log_record_t record;
	struct timespec now;
	struct tm local;
	LogStatus_e status = LOG_STATUS_OK;
	int length;

	if (clock_gettime(CLOCK_REALTIME, &now) != 0) {
		memset(&now, 0, sizeof(now));
	}

	if (localtime_r(&now.tv_sec, &local) == NULL) {
		memset(&local, 0, sizeof(local));
	}

	/* Capture ordering and both clocks under one lock so sinks see a total order. */
	record.seq = logger.seq++;
	record.realtime = now;
	record.sim_ticks = clock_get_tick_count();
	record.level = level;
	record.file = file;
	record.func = func;
	record.line = line;

	(void)vsnprintf(logger.msg_buf, sizeof(logger.msg_buf), fmt, args);
	record.message = logger.msg_buf;

	length = snprintf(logger.line_buf, sizeof(logger.line_buf),
		"[%llu] %02d:%02d:%02d.%06ld t=%u %s %s:%u %s: %s\n",
		(unsigned long long)record.seq, local.tm_hour, local.tm_min, local.tm_sec,
		(long)(now.tv_nsec / LOG_NSEC_PER_USEC), (unsigned int)record.sim_ticks,
		log_level_tag(level), file, (unsigned int)line, func, logger.msg_buf);

	if (length < 0) {
		status = LOG_STATUS_ERR_IO;
	}

	if ((logger.config.stream != NULL)
		&& (fputs(logger.line_buf, logger.config.stream) == EOF)) {
		status = LOG_STATUS_ERR_IO;
	}

	if ((logger.file != NULL) && (fputs(logger.line_buf, logger.file) == EOF)) {
		status = LOG_STATUS_ERR_IO;
	}

	if (logger.config.sink_cb != NULL) {
		logger.config.sink_cb(&record, logger.line_buf, logger.config.sink_user_data);
	}

	return status;
}


/* Public functions ------------------------------------------------------------------------------*/
void log_config_default(log_config_t* config) {
	if (config == NULL) {
		return;
	}

	config->level = LOG_DEFAULT_LEVEL;
	config->stream = stderr;
	config->file_path = NULL;
	config->append_file = false;
	config->sink_cb = NULL;
	config->sink_user_data = NULL;
}

LogStatus_e log_init(const log_config_t* config) {
	log_config_t defaults;
	LogStatus_e status = LOG_STATUS_OK;

	if (pthread_mutex_lock(&logger.mutex) != 0) {
		return LOG_STATUS_ERR_LOCK;
	}

	if (logger.file != NULL) {
		(void)fclose(logger.file);
		logger.file = NULL;
	}

	if (config == NULL) {
		log_config_default(&defaults);
		config = &defaults;
	}

	if (config->file_path != NULL) {
		logger.file = fopen(config->file_path, config->append_file ? "a" : "w");
		if (logger.file == NULL) {
			status = LOG_STATUS_ERR_FILE_OPEN;
		}
	}

	if (status == LOG_STATUS_OK) {
		logger.config = *config;
		logger.seq = 0u;
	}

	(void)pthread_mutex_unlock(&logger.mutex);

	return status;
}

LogStatus_e log_deinit(void) {
	LogStatus_e status = LOG_STATUS_OK;

	if (pthread_mutex_lock(&logger.mutex) != 0) {
		return LOG_STATUS_ERR_LOCK;
	}

	if (logger.file != NULL) {
		if ((fflush(logger.file) != 0) || (fclose(logger.file) != 0)) {
			status = LOG_STATUS_ERR_IO;
		}
		logger.file = NULL;
	}

	memset(&logger.config, 0, sizeof(logger.config));
	logger.seq = 0u;

	(void)pthread_mutex_unlock(&logger.mutex);

	return status;
}

LogStatus_e log_set_level(LogLevel_e level) {
	switch (level) {
		case LOG_LEVEL_NONE:
		case LOG_LEVEL_ERROR:
		case LOG_LEVEL_INFO:
		case LOG_LEVEL_DEBUG:
			break;
		default:
			return LOG_STATUS_ERR_INVALID_ARG;
	}

	if (pthread_mutex_lock(&logger.mutex) != 0) {
		return LOG_STATUS_ERR_LOCK;
	}

	logger.config.level = level;
	(void)pthread_mutex_unlock(&logger.mutex);

	return LOG_STATUS_OK;
}

LogStatus_e log_write(LogLevel_e level, const char* file, const char* func,
	uint32_t line, const char* fmt, ...) {
	LogStatus_e status;
	va_list args;

	switch (level) {
		case LOG_LEVEL_ERROR:
		case LOG_LEVEL_INFO:
		case LOG_LEVEL_DEBUG:
			break;
		case LOG_LEVEL_NONE:
		default:
			return LOG_STATUS_ERR_INVALID_ARG;
	}

	if ((file == NULL) || (func == NULL) || (fmt == NULL)) {
		return LOG_STATUS_ERR_INVALID_ARG;
	}

	if (pthread_mutex_lock(&logger.mutex) != 0) {
		return LOG_STATUS_ERR_LOCK;
	}

	if (log_is_enabled(logger.config.level, level) == false) {
		status = LOG_STATUS_FILTERED;
	} else {
		va_start(args, fmt);
		status = log_commit_locked(level, file, func, line, fmt, args);
		va_end(args);
	}

	(void)pthread_mutex_unlock(&logger.mutex);

	return status;
}
