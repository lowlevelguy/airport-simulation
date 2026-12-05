#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <time.h>

#include "clock.h"


/* Macros ----------------------------------------------------------------------------------------*/
#define LOG_BUILD_LEVEL_NONE		0
#define LOG_BUILD_LEVEL_RELEASE		1
#define LOG_BUILD_LEVEL_DEBUG		2

#ifndef LOG_BUILD_LEVEL
#ifdef NDEBUG
#define LOG_BUILD_LEVEL				LOG_BUILD_LEVEL_RELEASE
#else /* !defined(NDEBUG) */
#define LOG_BUILD_LEVEL				LOG_BUILD_LEVEL_DEBUG
#endif /* NDEBUG */
#endif /* LOG_BUILD_LEVEL */

#ifndef LOG_LINE_MAX_BYTES
#define LOG_LINE_MAX_BYTES			256u
#endif /* LOG_LINE_MAX_BYTES */

#if defined(__GNUC__) || defined(__clang__)
#define LOG_PRINTF_ATTR(fmt_idx, arg_idx) \
	__attribute__((format(printf, fmt_idx, arg_idx)))
#else /* !defined(__GNUC__) && !defined(__clang__) */
#define LOG_PRINTF_ATTR(fmt_idx, arg_idx)
#endif /* __GNUC__ || __clang__ */


/* Types -----------------------------------------------------------------------------------------*/
typedef enum {
	LOG_LEVEL_NONE = 0,
	LOG_LEVEL_ERROR,
	LOG_LEVEL_INFO,
	LOG_LEVEL_DEBUG,
} LogLevel_e;

typedef enum {
	LOG_STATUS_OK = 0,
	LOG_STATUS_FILTERED,
	LOG_STATUS_ERR_INVALID_ARG,
	LOG_STATUS_ERR_FILE_OPEN,
	LOG_STATUS_ERR_IO,
	LOG_STATUS_ERR_LOCK,
} LogStatus_e;

typedef struct {
	uint64_t seq;
	struct timespec realtime;
	tick_t sim_ticks;
	LogLevel_e level;
	const char* file;
	const char* func;
	uint32_t line;
	const char* message;
} log_record_t;

typedef void (*log_sink_fn)(const log_record_t* record, const char* formatted,
	void* user_data);

typedef struct {
	LogLevel_e level;
	FILE* stream;
	const char* file_path;
	bool append_file;
	log_sink_fn sink_cb;
	void* sink_user_data;
} log_config_t;


/* Function prototypes ---------------------------------------------------------------------------*/
/**
 * @brief Fills @p config with defaults: build level, @c stderr stream, no file, no sink.
 */
void log_config_default(log_config_t* config);

/**
 * @brief Applies @p config, or the defaults when @p config is @c NULL, and resets the sequence.
 */
LogStatus_e log_init(const log_config_t* config);

/**
 * @brief Flushes and closes the logger-owned file, then clears the logger state.
 */
LogStatus_e log_deinit(void);

/**
 * @brief Changes the active runtime threshold.
 */
LogStatus_e log_set_level(LogLevel_e level);

/**
 * @brief Emits one timestamped, source-traced entry to every configured sink.
 */
LogStatus_e log_write(LogLevel_e level, const char* file, const char* func, uint32_t line,
		const char* fmt, ...) LOG_PRINTF_ATTR(5, 6);


/* Convenience macros ----------------------------------------------------------------------------*/
/* Each macro takes only (fmt, ...): file, function and line come from the call site. */
#define LOG_EMIT(level, ...) \
	do { \
		(void)log_write((level), __FILE__, __func__, (uint32_t)__LINE__, __VA_ARGS__); \
	} while (false)

/* Keeps printf format checking in stripped builds without evaluating the arguments. */
#define LOG_STRIP(level, ...) \
	do { \
		if (false) { \
			(void)log_write((level), __FILE__, __func__, (uint32_t)__LINE__, __VA_ARGS__); \
		} \
	} while (false)

#if (LOG_BUILD_LEVEL > LOG_BUILD_LEVEL_NONE)
#define LOG_ERROR(...)		LOG_EMIT(LOG_LEVEL_ERROR, __VA_ARGS__)
#else
#define LOG_ERROR(...)		LOG_STRIP(LOG_LEVEL_ERROR, __VA_ARGS__)
#endif /* LOG_BUILD_LEVEL > LOG_BUILD_LEVEL_NONE */

#if (LOG_BUILD_LEVEL >= LOG_BUILD_LEVEL_RELEASE)
#define LOG_INFO(...)		LOG_EMIT(LOG_LEVEL_INFO, __VA_ARGS__)
#else
#define LOG_INFO(...)		LOG_STRIP(LOG_LEVEL_INFO, __VA_ARGS__)
#endif /* LOG_BUILD_LEVEL >= LOG_BUILD_LEVEL_RELEASE */

#if (LOG_BUILD_LEVEL >= LOG_BUILD_LEVEL_DEBUG)
#define LOG_DEBUG(...)		LOG_EMIT(LOG_LEVEL_DEBUG, __VA_ARGS__)
#else
#define LOG_DEBUG(...)		LOG_STRIP(LOG_LEVEL_DEBUG, __VA_ARGS__)
#endif /* LOG_BUILD_LEVEL >= LOG_BUILD_LEVEL_DEBUG */
