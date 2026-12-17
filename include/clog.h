#pragma once

#include <inttypes.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>

/* =========================================================================
 * Version & Log Levels
 * ========================================================================= */
#define CLOG_VERSION_MAJOR 2
#define CLOG_VERSION_MINOR 1
#define CLOG_VERSION_PATCH 0

#define CLOG_NONE    0
#define CLOG_FATAL   1
#define CLOG_ERROR   2
#define CLOG_WARNING 3
#define CLOG_INFO    4
#define CLOG_DEBUG   5

typedef int clog_level_t;
typedef int clog_sink_id_t;

#define CLOG_INVALID_SINK (-1)
#define CLOG_MAX_SINKS    16
#define CLOG_MAX_MODULES  64

/* Optional formatting / output flags (combinable bitmask) */
#define CLOG_FLAG_NONE       0u
#define CLOG_FLAG_TIMESTAMP  (1u << 0) /* Prepend [HH:MM:SS.mmm] */
#define CLOG_FLAG_COLOR      (1u << 1) /* ANSI color codes on stdio output */
#define CLOG_FLAG_WIN_DEBUG  (1u << 2) /* Also send to OutputDebugStringA on Windows */
#define CLOG_FLAG_THREAD_ID  (1u << 3) /* Prepend [T:<tid>] */
#define CLOG_FLAG_SOURCE_LOC (1u << 4) /* Append (file:line) when provided via *_ex / *_LOC */

/* =========================================================================
 * Symbol Visibility & Format Checking
 * ========================================================================= */
#ifndef CLOG_VISIBILITY
	#if defined(CLOG_SHARED)
		#if defined(_WIN32)
			#if defined(CLOG_BUILD_DLL)
				#define CLOG_VISIBILITY __declspec(dllexport)
			#else
				#define CLOG_VISIBILITY __declspec(dllimport)
			#endif
		#elif defined(__GNUC__) || defined(__clang__)
			#define CLOG_VISIBILITY __attribute__((__visibility__("default")))
		#else
			#define CLOG_VISIBILITY
		#endif
	#else
		#if defined(__ELF__)
			#define CLOG_VISIBILITY __attribute__((__visibility__("internal")))
		#elif defined(__MACH__)
			#define CLOG_VISIBILITY __attribute__((__visibility__("hidden")))
		#else
			#define CLOG_VISIBILITY
		#endif
	#endif
#endif

#ifndef CLOG_API
	#define CLOG_API CLOG_VISIBILITY
#endif

#ifndef CLOG_PRINTF_FORMAT
	#if defined(__GNUC__) || defined(__clang__)
		#define CLOG_PRINTF_FORMAT(fmt_idx, arg_idx) __attribute__((__format__(__printf__, fmt_idx, arg_idx)))
	#else
		#define CLOG_PRINTF_FORMAT(fmt_idx, arg_idx)
	#endif
#endif

#ifndef CLOG_ARGUMENTS_FORMAT
	#define CLOG_ARGUMENTS_FORMAT CLOG_PRINTF_FORMAT(1, 2)
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* =========================================================================
 * Callbacks & Fatal Handler Types
 * ========================================================================= */

/**
 * Custom log sink callback.
 * @param level          Log severity (CLOG_FATAL .. CLOG_DEBUG).
 * @param module         Optional module/tag name (may be NULL).
 * @param message        Formatted message text (null-terminated, without trailing newline).
 * @param message_length Byte length of message (excluding null terminator).
 * @param user_data      Opaque pointer registered with the sink.
 */
typedef void (*clog_callback_fn)(
	clog_level_t level,
	const char* module,
	const char* message,
	size_t message_length,
	void* user_data);

/**
 * Custom fatal handler invoked by clog_trigger_fatal() / CLOG_DEFINE_LOG_FATAL
 * after logging and flushing file sinks, before abort().
 */
typedef void (*clog_fatal_handler_fn)(
	const char* module,
	const char* message,
	void* user_data);

/* =========================================================================
 * Runtime Configuration
 * ========================================================================= */
CLOG_API void clog_set_level(clog_level_t max_level);
CLOG_API clog_level_t clog_get_level(void);

/* Per-module log level overrides (e.g. enable DEBUG for "Renderer" only). */
CLOG_API void clog_set_module_level(const char* module, clog_level_t max_level);
CLOG_API void clog_clear_module_level(const char* module);
CLOG_API void clog_clear_all_module_levels(void);
CLOG_API clog_level_t clog_get_effective_level(const char* module);

/* Enable or disable default stdout/stderr output. */
CLOG_API void clog_set_stdio_enabled(bool enabled);
CLOG_API bool clog_is_stdio_enabled(void);

/* Configure optional CLOG_FLAG_* bitmask (default: CLOG_FLAG_NONE). */
CLOG_API void clog_set_flags(uint32_t flags);
CLOG_API uint32_t clog_get_flags(void);

/* Legacy single callback (kept for convenience; coexists with multi-sinks). */
CLOG_API void clog_set_callback(clog_callback_fn callback, void* user_data);

/* Multi-Sink API with per-sink level filtering. */
CLOG_API clog_sink_id_t clog_add_sink(clog_callback_fn callback, void* user_data, clog_level_t max_level);
CLOG_API void clog_remove_sink(clog_sink_id_t sink_id);
CLOG_API void clog_clear_sinks(void);

/**
 * Built-in rotating file sink.
 * @param filepath          Path to log file (created or appended).
 * @param max_level         Maximum level written to this file.
 * @param max_file_bytes    Rotate when file reaches this size (0 = no rotation).
 * @param max_backup_files  Number of rotated backups to keep (e.g. 3 -> .1, .2, .3).
 * @return Sink ID (>= 0) on success, or CLOG_INVALID_SINK (-1) on failure.
 */
CLOG_API clog_sink_id_t clog_add_file_sink(
	const char* filepath,
	clog_level_t max_level,
	size_t max_file_bytes,
	uint32_t max_backup_files);

CLOG_API void clog_flush_files(void);

/* Custom Fatal Handler & abort control (default abort = true). */
CLOG_API void clog_set_fatal_handler(clog_fatal_handler_fn handler, void* user_data);
CLOG_API void clog_set_fatal_abort(bool should_abort);
CLOG_API bool clog_get_fatal_abort(void);

/* =========================================================================
 * Core va_list Logging Functions (100% backward-compatible)
 * ========================================================================= */
CLOG_API void clog_vlog_ex(
	clog_level_t level,
	const char* module,
	const char* file,
	int line,
	const char* format,
	va_list args);

CLOG_API void clog_vlog(clog_level_t level, const char* module, const char* format, va_list args);
CLOG_API void clog_vlog_debug(const char* module, const char* format, va_list args);
CLOG_API void clog_vlog_info(const char* module, const char* format, va_list args);
CLOG_API void clog_vlog_warning(const char* module, const char* format, va_list args);
CLOG_API void clog_vlog_error(const char* module, const char* format, va_list args);
CLOG_API void clog_vlog_fatal(const char* module, const char* format, va_list args);

/* =========================================================================
 * Direct Variadic Logging Functions
 * ========================================================================= */
CLOG_API CLOG_PRINTF_FORMAT(5, 6)
void clog_log_ex(clog_level_t level, const char* module, const char* file, int line, const char* format, ...);

CLOG_API CLOG_PRINTF_FORMAT(3, 4)
void clog_log(clog_level_t level, const char* module, const char* format, ...);

CLOG_API CLOG_PRINTF_FORMAT(2, 3)
void clog_debug(const char* module, const char* format, ...);

CLOG_API CLOG_PRINTF_FORMAT(2, 3)
void clog_info(const char* module, const char* format, ...);

CLOG_API CLOG_PRINTF_FORMAT(2, 3)
void clog_warning(const char* module, const char* format, ...);

CLOG_API CLOG_PRINTF_FORMAT(2, 3)
void clog_error(const char* module, const char* format, ...);

CLOG_API CLOG_PRINTF_FORMAT(2, 3)
void clog_fatal(const char* module, const char* format, ...);

/* Logs at CLOG_FATAL, flushes files, invokes fatal handler, then aborts if enabled. */
CLOG_API CLOG_PRINTF_FORMAT(2, 3)
void clog_trigger_fatal(const char* module, const char* format, ...);

/* =========================================================================
 * Game-Loop Anti-Spam Helpers & Macros
 * ========================================================================= */
CLOG_API bool clog_should_log_once(volatile int32_t* state);
CLOG_API bool clog_should_log_every_n(volatile int32_t* counter, int32_t n);
CLOG_API bool clog_should_log_throttle_ms(volatile int64_t* last_ms, int64_t interval_ms);

#ifdef CLOG_STRIP_SOURCE_LOC
	#define CLOG_CURRENT_FILE NULL
	#define CLOG_CURRENT_LINE 0
#else
	#define CLOG_CURRENT_FILE __FILE__
	#define CLOG_CURRENT_LINE __LINE__
#endif

#define CLOG_LOG_LOC(level, mod, ...) \
	clog_log_ex((level), (mod), CLOG_CURRENT_FILE, CLOG_CURRENT_LINE, __VA_ARGS__)

#define CLOG_DEBUG_LOC(mod, ...) CLOG_LOG_LOC(CLOG_DEBUG, (mod), __VA_ARGS__)
#define CLOG_INFO_LOC(mod, ...)  CLOG_LOG_LOC(CLOG_INFO, (mod), __VA_ARGS__)
#define CLOG_WARN_LOC(mod, ...)  CLOG_LOG_LOC(CLOG_WARNING, (mod), __VA_ARGS__)
#define CLOG_ERROR_LOC(mod, ...) CLOG_LOG_LOC(CLOG_ERROR, (mod), __VA_ARGS__)
#define CLOG_FATAL_LOC(mod, ...) CLOG_LOG_LOC(CLOG_FATAL, (mod), __VA_ARGS__)

#define CLOG_ONCE(level, mod, ...)                                              \
	do {                                                                        \
		static volatile int32_t clog_once_state_ = 0;                           \
		if (clog_should_log_once(&clog_once_state_)) {                          \
			CLOG_LOG_LOC((level), (mod), __VA_ARGS__);                          \
		}                                                                       \
	} while (0)

#define CLOG_EVERY_N(n, level, mod, ...)                                        \
	do {                                                                        \
		static volatile int32_t clog_every_n_counter_ = 0;                      \
		if (clog_should_log_every_n(&clog_every_n_counter_, (n))) {             \
			CLOG_LOG_LOC((level), (mod), __VA_ARGS__);                          \
		}                                                                       \
	} while (0)

#define CLOG_THROTTLE_MS(ms, level, mod, ...)                                   \
	do {                                                                        \
		static volatile int64_t clog_throttle_last_ms_ = 0;                     \
		if (clog_should_log_throttle_ms(&clog_throttle_last_ms_, (ms))) {       \
			CLOG_LOG_LOC((level), (mod), __VA_ARGS__);                          \
		}                                                                       \
	} while (0)

/* =========================================================================
 * Compile-time Filtered Module Logger Macros (100% backward-compatible)
 * ========================================================================= */
#define CLOG_DEFINE_LOG_DEBUG(log_debug_function_name, module, level) \
	CLOG_ARGUMENTS_FORMAT \
	inline static void log_debug_function_name(const char* format, ...) { \
		if ((level) >= CLOG_DEBUG) { \
			va_list args; \
			va_start(args, format); \
			clog_vlog_debug((module), format, args); \
			va_end(args); \
		} \
	}

#define CLOG_DEFINE_LOG_INFO(log_info_function_name, module, level) \
	CLOG_ARGUMENTS_FORMAT \
	inline static void log_info_function_name(const char* format, ...) { \
		if ((level) >= CLOG_INFO) { \
			va_list args; \
			va_start(args, format); \
			clog_vlog_info((module), format, args); \
			va_end(args); \
		} \
	}

#define CLOG_DEFINE_LOG_WARNING(log_warning_function_name, module, level) \
	CLOG_ARGUMENTS_FORMAT \
	inline static void log_warning_function_name(const char* format, ...) { \
		if ((level) >= CLOG_WARNING) { \
			va_list args; \
			va_start(args, format); \
			clog_vlog_warning((module), format, args); \
			va_end(args); \
		} \
	}

#define CLOG_DEFINE_LOG_ERROR(log_error_function_name, module, level) \
	CLOG_ARGUMENTS_FORMAT \
	inline static void log_error_function_name(const char* format, ...) { \
		if ((level) >= CLOG_ERROR) { \
			va_list args; \
			va_start(args, format); \
			clog_vlog_error((module), format, args); \
			va_end(args); \
		} \
	}

#define CLOG_DEFINE_LOG_FATAL(log_fatal_function_name, module, level) \
	CLOG_ARGUMENTS_FORMAT \
	inline static void log_fatal_function_name(const char* format, ...) { \
		if ((level) >= CLOG_FATAL) { \
			va_list args; \
			va_start(args, format); \
			clog_vlog_fatal((module), format, args); \
			va_end(args); \
		} \
		clog_flush_files(); \
		if (clog_get_fatal_abort()) { \
			abort(); \
		} \
	}

#ifdef __cplusplus
} /* extern "C" */
#endif
