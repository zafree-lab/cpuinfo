#define _CRT_SECURE_NO_WARNINGS
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifdef _WIN32
	#ifndef WIN32_LEAN_AND_MEAN
		#define WIN32_LEAN_AND_MEAN
	#endif
	#include <windows.h>
#else
	#include <pthread.h>
	#include <sys/time.h>
	#include <unistd.h>
#endif

#ifdef __ANDROID__
	#include <android/log.h>
#endif
#ifdef __hexagon__
	#include <qurt_printf.h>
#endif

#ifndef CLOG_LOG_TO_STDIO
	#ifdef __ANDROID__
		#define CLOG_LOG_TO_STDIO 0
	#else
		#define CLOG_LOG_TO_STDIO 1
	#endif
#endif

#include <clog.h>

#define CLOG_STACK_BUFFER_SIZE 1024
#define CLOG_MODULE_NAME_MAX   64
#define CLOG_FILEPATH_MAX      512

/* =========================================================================
 * Platform Atomics, Locks & Monotonic Clock
 * ========================================================================= */
#ifdef _WIN32
static volatile LONG g_max_level = CLOG_DEBUG;
static volatile LONG g_stdio_enabled = CLOG_LOG_TO_STDIO ? 1 : 0;
static volatile LONG g_flags = CLOG_FLAG_NONE;
static volatile LONG g_fatal_abort = 1;
static SRWLOCK g_state_lock = SRWLOCK_INIT;

static inline int32_t atomic_load_i32(volatile LONG* p) {
	return (int32_t)InterlockedCompareExchange(p, 0, 0);
}
static inline void atomic_store_i32(volatile LONG* p, int32_t v) {
	InterlockedExchange(p, (LONG)v);
}
static inline void state_lock_shared(void) { AcquireSRWLockShared(&g_state_lock); }
static inline void state_unlock_shared(void) { ReleaseSRWLockShared(&g_state_lock); }
static inline void state_lock_exclusive(void) { AcquireSRWLockExclusive(&g_state_lock); }
static inline void state_unlock_exclusive(void) { ReleaseSRWLockExclusive(&g_state_lock); }

static uint64_t get_current_tid(void) {
	return (uint64_t)GetCurrentThreadId();
}

static int64_t get_monotonic_ms(void) {
	return (int64_t)GetTickCount64();
}
#else
static int32_t g_max_level = CLOG_DEBUG;
static int32_t g_stdio_enabled = CLOG_LOG_TO_STDIO ? 1 : 0;
static int32_t g_flags = CLOG_FLAG_NONE;
static int32_t g_fatal_abort = 1;
static pthread_mutex_t g_state_lock = PTHREAD_MUTEX_INITIALIZER;

static inline int32_t atomic_load_i32(int32_t* p) {
	return __atomic_load_n(p, __ATOMIC_ACQUIRE);
}
static inline void atomic_store_i32(int32_t* p, int32_t v) {
	__atomic_store_n(p, v, __ATOMIC_RELEASE);
}
static inline void state_lock_shared(void) { pthread_mutex_lock(&g_state_lock); }
static inline void state_unlock_shared(void) { pthread_mutex_unlock(&g_state_lock); }
static inline void state_lock_exclusive(void) { pthread_mutex_lock(&g_state_lock); }
static inline void state_unlock_exclusive(void) { pthread_mutex_unlock(&g_state_lock); }

static uint64_t get_current_tid(void) {
	return (uint64_t)(uintptr_t)pthread_self();
}

static int64_t get_monotonic_ms(void) {
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (int64_t)ts.tv_sec * 1000 + (int64_t)(ts.tv_nsec / 1000000);
}
#endif

/* =========================================================================
 * Sinks, Rotating File Sink, Module Filters & Fatal Handler State
 * ========================================================================= */
typedef struct clog_file_sink_state {
	FILE* fp;
	char filepath[CLOG_FILEPATH_MAX];
	size_t max_file_bytes;
	size_t current_bytes;
	uint32_t max_backup_files;
} clog_file_sink_state_t;

typedef struct clog_sink_entry {
	bool active;
	bool is_file;
	clog_level_t max_level;
	clog_callback_fn callback;
	void* user_data;
	clog_file_sink_state_t file;
} clog_sink_entry_t;

typedef struct clog_module_filter {
	bool active;
	char name[CLOG_MODULE_NAME_MAX];
	clog_level_t max_level;
} clog_module_filter_t;

static clog_callback_fn g_legacy_callback = NULL;
static void* g_legacy_callback_ud = NULL;

static clog_sink_entry_t g_sinks[CLOG_MAX_SINKS];
static clog_module_filter_t g_module_filters[CLOG_MAX_MODULES];

static clog_fatal_handler_fn g_fatal_handler = NULL;
static void* g_fatal_handler_ud = NULL;

static clog_level_t clamp_level(clog_level_t level) {
	if (level < CLOG_NONE) return CLOG_NONE;
	if (level > CLOG_DEBUG) return CLOG_DEBUG;
	return level;
}

/* =========================================================================
 * Runtime Configuration API
 * ========================================================================= */
void clog_set_level(clog_level_t max_level) {
	atomic_store_i32(&g_max_level, clamp_level(max_level));
}

clog_level_t clog_get_level(void) {
	return (clog_level_t)atomic_load_i32(&g_max_level);
}

void clog_set_module_level(const char* module, clog_level_t max_level) {
	if (module == NULL || module[0] == '\0') return;
	max_level = clamp_level(max_level);

	state_lock_exclusive();
	int free_slot = -1;
	for (int i = 0; i < CLOG_MAX_MODULES; ++i) {
		if (g_module_filters[i].active) {
			if (strcmp(g_module_filters[i].name, module) == 0) {
				g_module_filters[i].max_level = max_level;
				state_unlock_exclusive();
				return;
			}
		} else if (free_slot < 0) {
			free_slot = i;
		}
	}
	if (free_slot >= 0) {
		g_module_filters[free_slot].active = true;
		snprintf(g_module_filters[free_slot].name, CLOG_MODULE_NAME_MAX, "%s", module);
		g_module_filters[free_slot].max_level = max_level;
	}
	state_unlock_exclusive();
}

void clog_clear_module_level(const char* module) {
	if (module == NULL || module[0] == '\0') return;
	state_lock_exclusive();
	for (int i = 0; i < CLOG_MAX_MODULES; ++i) {
		if (g_module_filters[i].active && strcmp(g_module_filters[i].name, module) == 0) {
			g_module_filters[i].active = false;
			g_module_filters[i].name[0] = '\0';
			break;
		}
	}
	state_unlock_exclusive();
}

void clog_clear_all_module_levels(void) {
	state_lock_exclusive();
	memset(g_module_filters, 0, sizeof(g_module_filters));
	state_unlock_exclusive();
}

clog_level_t clog_get_effective_level(const char* module) {
	clog_level_t effective = clog_get_level();
	if (module == NULL || module[0] == '\0') {
		return effective;
	}

	state_lock_shared();
	for (int i = 0; i < CLOG_MAX_MODULES; ++i) {
		if (g_module_filters[i].active && strcmp(g_module_filters[i].name, module) == 0) {
			effective = g_module_filters[i].max_level;
			break;
		}
	}
	state_unlock_shared();
	return effective;
}

void clog_set_stdio_enabled(bool enabled) {
	atomic_store_i32(&g_stdio_enabled, enabled ? 1 : 0);
}

bool clog_is_stdio_enabled(void) {
	return atomic_load_i32(&g_stdio_enabled) != 0;
}

void clog_set_flags(uint32_t flags) {
	atomic_store_i32(&g_flags, (int32_t)flags);
}

uint32_t clog_get_flags(void) {
	return (uint32_t)atomic_load_i32(&g_flags);
}

void clog_set_callback(clog_callback_fn callback, void* user_data) {
	state_lock_exclusive();
	g_legacy_callback = callback;
	g_legacy_callback_ud = user_data;
	state_unlock_exclusive();
}

/* =========================================================================
 * Multi-Sink & Rotating File Sink API
 * ========================================================================= */
static void rotate_file_sink_locked(clog_file_sink_state_t* fs) {
	if (fs->fp != NULL) {
		fclose(fs->fp);
		fs->fp = NULL;
	}

	if (fs->max_backup_files > 0) {
		char src_path[CLOG_FILEPATH_MAX + 32];
		char dst_path[CLOG_FILEPATH_MAX + 32];

		/* Remove oldest backup if it exists */
		snprintf(dst_path, sizeof(dst_path), "%s.%u", fs->filepath, fs->max_backup_files);
		remove(dst_path);

		/* Shift .N-1 -> .N ... .1 -> .2 */
		for (uint32_t i = fs->max_backup_files; i > 1; --i) {
			snprintf(src_path, sizeof(src_path), "%s.%u", fs->filepath, i - 1);
			snprintf(dst_path, sizeof(dst_path), "%s.%u", fs->filepath, i);
			rename(src_path, dst_path);
		}

		/* Rename active file -> .1 */
		snprintf(dst_path, sizeof(dst_path), "%s.1", fs->filepath);
		rename(fs->filepath, dst_path);
	}

	fs->fp = fopen(fs->filepath, "wb");
	fs->current_bytes = 0;
}

clog_sink_id_t clog_add_sink(clog_callback_fn callback, void* user_data, clog_level_t max_level) {
	if (callback == NULL) return CLOG_INVALID_SINK;
	max_level = clamp_level(max_level);

	state_lock_exclusive();
	for (int i = 0; i < CLOG_MAX_SINKS; ++i) {
		if (!g_sinks[i].active) {
			memset(&g_sinks[i], 0, sizeof(g_sinks[i]));
			g_sinks[i].active = true;
			g_sinks[i].is_file = false;
			g_sinks[i].max_level = max_level;
			g_sinks[i].callback = callback;
			g_sinks[i].user_data = user_data;
			state_unlock_exclusive();
			return i;
		}
	}
	state_unlock_exclusive();
	return CLOG_INVALID_SINK;
}

clog_sink_id_t clog_add_file_sink(
	const char* filepath,
	clog_level_t max_level,
	size_t max_file_bytes,
	uint32_t max_backup_files)
{
	if (filepath == NULL || filepath[0] == '\0') return CLOG_INVALID_SINK;
	max_level = clamp_level(max_level);

	FILE* fp = fopen(filepath, "ab");
	if (fp == NULL) return CLOG_INVALID_SINK;

	fseek(fp, 0, SEEK_END);
	long cur_pos = ftell(fp);
	size_t cur_bytes = (cur_pos > 0) ? (size_t)cur_pos : 0;

	state_lock_exclusive();
	for (int i = 0; i < CLOG_MAX_SINKS; ++i) {
		if (!g_sinks[i].active) {
			memset(&g_sinks[i], 0, sizeof(g_sinks[i]));
			g_sinks[i].active = true;
			g_sinks[i].is_file = true;
			g_sinks[i].max_level = max_level;
			g_sinks[i].file.fp = fp;
			snprintf(g_sinks[i].file.filepath, CLOG_FILEPATH_MAX, "%s", filepath);
			g_sinks[i].file.max_file_bytes = max_file_bytes;
			g_sinks[i].file.current_bytes = cur_bytes;
			g_sinks[i].file.max_backup_files = max_backup_files;
			state_unlock_exclusive();
			return i;
		}
	}
	state_unlock_exclusive();
	fclose(fp);
	return CLOG_INVALID_SINK;
}

void clog_remove_sink(clog_sink_id_t sink_id) {
	if (sink_id < 0 || sink_id >= CLOG_MAX_SINKS) return;

	state_lock_exclusive();
	if (g_sinks[sink_id].active) {
		if (g_sinks[sink_id].is_file && g_sinks[sink_id].file.fp != NULL) {
			fflush(g_sinks[sink_id].file.fp);
			fclose(g_sinks[sink_id].file.fp);
			g_sinks[sink_id].file.fp = NULL;
		}
		g_sinks[sink_id].active = false;
	}
	state_unlock_exclusive();
}

void clog_clear_sinks(void) {
	state_lock_exclusive();
	for (int i = 0; i < CLOG_MAX_SINKS; ++i) {
		if (g_sinks[i].active && g_sinks[i].is_file && g_sinks[i].file.fp != NULL) {
			fflush(g_sinks[i].file.fp);
			fclose(g_sinks[i].file.fp);
			g_sinks[i].file.fp = NULL;
		}
		g_sinks[i].active = false;
	}
	state_unlock_exclusive();
}

void clog_flush_files(void) {
	state_lock_exclusive();
	for (int i = 0; i < CLOG_MAX_SINKS; ++i) {
		if (g_sinks[i].active && g_sinks[i].is_file && g_sinks[i].file.fp != NULL) {
			fflush(g_sinks[i].file.fp);
		}
	}
	state_unlock_exclusive();
}

/* =========================================================================
 * Fatal Handler Configuration
 * ========================================================================= */
void clog_set_fatal_handler(clog_fatal_handler_fn handler, void* user_data) {
	state_lock_exclusive();
	g_fatal_handler = handler;
	g_fatal_handler_ud = user_data;
	state_unlock_exclusive();
}

void clog_set_fatal_abort(bool should_abort) {
	atomic_store_i32(&g_fatal_abort, should_abort ? 1 : 0);
}

bool clog_get_fatal_abort(void) {
	return atomic_load_i32(&g_fatal_abort) != 0;
}

/* =========================================================================
 * Game-Loop Anti-Spam Helpers
 * ========================================================================= */
bool clog_should_log_once(volatile int32_t* state) {
	if (state == NULL) return false;
#ifdef _WIN32
	return InterlockedCompareExchange((volatile LONG*)state, 1, 0) == 0;
#else
	int32_t expected = 0;
	return __atomic_compare_exchange_n(state, &expected, 1, false, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED);
#endif
}

bool clog_should_log_every_n(volatile int32_t* counter, int32_t n) {
	if (counter == NULL || n <= 0) return false;
#ifdef _WIN32
	int32_t prev = (int32_t)InterlockedExchangeAdd((volatile LONG*)counter, 1);
#else
	int32_t prev = __atomic_fetch_add(counter, 1, __ATOMIC_RELAXED);
#endif
	return (prev % n) == 0;
}

bool clog_should_log_throttle_ms(volatile int64_t* last_ms, int64_t interval_ms) {
	if (last_ms == NULL || interval_ms <= 0) return true;
	int64_t now = get_monotonic_ms();
	if (now == 0) now = 1; /* reserve 0 as "never logged" */

#ifdef _WIN32
	int64_t prev = InterlockedCompareExchange64((volatile LONG64*)last_ms, 0, 0);
	if (prev != 0 && (now - prev) < interval_ms) {
		return false;
	}
	return InterlockedCompareExchange64((volatile LONG64*)last_ms, now, prev) == prev;
#else
	int64_t prev = __atomic_load_n(last_ms, __ATOMIC_RELAXED);
	if (prev != 0 && (now - prev) < interval_ms) {
		return false;
	}
	return __atomic_compare_exchange_n(last_ms, &prev, now, false, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED);
#endif
}

/* =========================================================================
 * Level Metadata & Formatting Helpers
 * ========================================================================= */
typedef struct clog_level_info {
	const char* prefix_plain;
	const char* prefix_fmt;
	const char* ansi_color;
	bool use_stderr;
#ifdef __ANDROID__
	int android_prio;
#endif
} clog_level_info_t;

static const clog_level_info_t* get_level_info(clog_level_t level) {
	static const clog_level_info_t k_fatal = {
		"Fatal error: ", "Fatal error in %s: ", "\x1b[1;31m", true
#ifdef __ANDROID__
		, ANDROID_LOG_FATAL
#endif
	};
	static const clog_level_info_t k_error = {
		"Error: ", "Error in %s: ", "\x1b[31m", true
#ifdef __ANDROID__
		, ANDROID_LOG_ERROR
#endif
	};
	static const clog_level_info_t k_warning = {
		"Warning: ", "Warning in %s: ", "\x1b[33m", true
#ifdef __ANDROID__
		, ANDROID_LOG_WARN
#endif
	};
	static const clog_level_info_t k_info = {
		"Note: ", "Note (%s): ", "\x1b[32m", false
#ifdef __ANDROID__
		, ANDROID_LOG_INFO
#endif
	};
	static const clog_level_info_t k_debug = {
		"Debug: ", "Debug (%s): ", "\x1b[36m", false
#ifdef __ANDROID__
		, ANDROID_LOG_DEBUG
#endif
	};

	switch (level) {
		case CLOG_FATAL:   return &k_fatal;
		case CLOG_ERROR:   return &k_error;
		case CLOG_WARNING: return &k_warning;
		case CLOG_INFO:    return &k_info;
		case CLOG_DEBUG:   return &k_debug;
		default:           return NULL;
	}
}

static const char* path_basename(const char* path) {
	if (path == NULL) return NULL;
	const char* last = path;
	for (const char* p = path; *p != '\0'; ++p) {
		if (*p == '/' || *p == '\\') {
			last = p + 1;
		}
	}
	return last;
}

static int format_timestamp(char* buf, size_t cap) {
#ifdef _WIN32
	SYSTEMTIME st;
	GetLocalTime(&st);
	return snprintf(buf, cap, "[%02u:%02u:%02u.%03u] ",
		(unsigned)st.wHour, (unsigned)st.wMinute, (unsigned)st.wSecond, (unsigned)st.wMilliseconds);
#else
	struct timeval tv;
	struct tm tm_buf;
	gettimeofday(&tv, NULL);
	localtime_r(&tv.tv_sec, &tm_buf);
	return snprintf(buf, cap, "[%02d:%02d:%02d.%03d] ",
		tm_buf.tm_hour, tm_buf.tm_min, tm_buf.tm_sec, (int)(tv.tv_usec / 1000));
#endif
}

static int format_prefix(
	char* buf,
	size_t cap,
	const clog_level_info_t* info,
	const char* module,
	uint32_t flags)
{
	char ts_buf[32];
	char tid_buf[32];
	const char* ts = "";
	const char* tid = "";

	if (flags & CLOG_FLAG_TIMESTAMP) {
		if (format_timestamp(ts_buf, sizeof(ts_buf)) > 0) {
			ts = ts_buf;
		}
	}
	if (flags & CLOG_FLAG_THREAD_ID) {
		if (snprintf(tid_buf, sizeof(tid_buf), "[T:%" PRIu64 "] ", get_current_tid()) > 0) {
			tid = tid_buf;
		}
	}

	const char* color_on = (flags & CLOG_FLAG_COLOR) ? info->ansi_color : "";
	const char* color_off = (flags & CLOG_FLAG_COLOR) ? "\x1b[0m" : "";

	if (module == NULL || module[0] == '\0') {
		return snprintf(buf, cap, "%s%s%s%s%s", ts, tid, color_on, info->prefix_plain, color_off);
	}

	if (color_on[0] == '\0' && ts[0] == '\0' && tid[0] == '\0') {
		return snprintf(buf, cap, info->prefix_fmt, module);
	}

	int written = 0;
	int n = snprintf(buf, cap, "%s%s%s", ts, tid, color_on);
	if (n < 0) return -1;
	written += n;

	size_t rem = ((size_t)written < cap) ? (cap - (size_t)written) : 0;
	char* dst = (rem > 0) ? (buf + written) : NULL;
	n = snprintf(dst, rem, info->prefix_fmt, module);
	if (n < 0) return -1;
	written += n;

	rem = ((size_t)written < cap) ? (cap - (size_t)written) : 0;
	dst = (rem > 0) ? (buf + written) : NULL;
	n = snprintf(dst, rem, "%s", color_off);
	if (n < 0) return -1;
	written += n;

	return written;
}

static void write_stdio_output(bool use_stderr, const char* data, size_t len) {
#if defined(_WIN32)
	HANDLE handle = GetStdHandle(use_stderr ? STD_ERROR_HANDLE : STD_OUTPUT_HANDLE);
	if (handle != NULL && handle != INVALID_HANDLE_VALUE) {
		DWORD bytes_written = 0;
		WriteFile(handle, data, (DWORD)len, &bytes_written, NULL);
	}
#elif defined(__hexagon__)
	(void)use_stderr;
	(void)len;
	qurt_printf("%s", data);
#else
	int fd = use_stderr ? STDERR_FILENO : STDOUT_FILENO;
	const char* ptr = data;
	size_t remaining = len;
	while (remaining > 0) {
		ssize_t n = write(fd, ptr, remaining);
		if (n <= 0) break;
		ptr += (size_t)n;
		remaining -= (size_t)n;
	}
#endif
}

/* =========================================================================
 * Unified Core Implementation
 * ========================================================================= */
void clog_vlog_ex(
	clog_level_t level,
	const char* module,
	const char* file,
	int line,
	const char* format,
	va_list args)
{
	if (format == NULL) return;

	clog_level_t effective_level = clog_get_effective_level(module);
	if (level <= CLOG_NONE || level > effective_level) {
		return;
	}

	const clog_level_info_t* info = get_level_info(level);
	if (info == NULL) return;

	/* Snapshot callbacks under shared lock to avoid holding lock during user callbacks */
	clog_callback_fn legacy_cb = NULL;
	void* legacy_ud = NULL;
	clog_callback_fn cb_list[CLOG_MAX_SINKS];
	void* cb_uds[CLOG_MAX_SINKS];
	int cb_count = 0;
	bool has_file_sink = false;

	state_lock_shared();
	legacy_cb = g_legacy_callback;
	legacy_ud = g_legacy_callback_ud;
	for (int i = 0; i < CLOG_MAX_SINKS; ++i) {
		if (!g_sinks[i].active || level > g_sinks[i].max_level) continue;
		if (g_sinks[i].is_file) {
			has_file_sink = true;
		} else if (g_sinks[i].callback != NULL) {
			cb_list[cb_count] = g_sinks[i].callback;
			cb_uds[cb_count] = g_sinks[i].user_data;
			cb_count++;
		}
	}
	state_unlock_shared();

	bool stdio_enabled = clog_is_stdio_enabled();
	uint32_t flags = clog_get_flags();
	bool any_callback = (legacy_cb != NULL || cb_count > 0);

#if defined(__ANDROID__)
	if (!stdio_enabled && !any_callback && !has_file_sink) {
		__android_log_vprint(info->android_prio, module ? module : "clog", format, args);
		return;
	}
#endif

	if (!stdio_enabled && !any_callback && !has_file_sink && !(flags & CLOG_FLAG_WIN_DEBUG)) {
		return;
	}

	/* Optional source location suffix: " (file.c:123)" */
	char loc_buf[256];
	int loc_chars = 0;
	if ((flags & CLOG_FLAG_SOURCE_LOC) && file != NULL && line > 0) {
		const char* base = path_basename(file);
		loc_chars = snprintf(loc_buf, sizeof(loc_buf), " (%s:%d)", base, line);
		if (loc_chars < 0) loc_chars = 0;
		if ((size_t)loc_chars >= sizeof(loc_buf)) loc_chars = (int)(sizeof(loc_buf) - 1);
	}

	char stack_buffer[CLOG_STACK_BUFFER_SIZE];
	char* heap_buffer = NULL;
	char* out_buffer = stack_buffer;

	va_list args_copy;
	va_copy(args_copy, args);

	int prefix_chars = format_prefix(stack_buffer, CLOG_STACK_BUFFER_SIZE, info, module, flags);
	if (prefix_chars < 0) {
		prefix_chars = 0;
	}

	int format_chars;
	if (prefix_chars + loc_chars + 2 >= CLOG_STACK_BUFFER_SIZE) {
		format_chars = vsnprintf(NULL, 0, format, args);
	} else {
		format_chars = vsnprintf(
			stack_buffer + prefix_chars,
			(size_t)(CLOG_STACK_BUFFER_SIZE - prefix_chars - loc_chars - 1),
			format,
			args);
	}

	if (format_chars < 0) {
		goto cleanup;
	}

	size_t total_no_nl = (size_t)prefix_chars + (size_t)format_chars + (size_t)loc_chars;
	size_t required = total_no_nl + 2; /* '\n' + '\0' */

	if (required > CLOG_STACK_BUFFER_SIZE) {
		heap_buffer = (char*)malloc(required);
		if (heap_buffer == NULL) {
			goto cleanup;
		}
		if (prefix_chars >= CLOG_STACK_BUFFER_SIZE) {
			format_prefix(heap_buffer, (size_t)prefix_chars + 1, info, module, flags);
		} else if (prefix_chars > 0) {
			memcpy(heap_buffer, stack_buffer, (size_t)prefix_chars);
		}
		vsnprintf(heap_buffer + prefix_chars, (size_t)format_chars + 1, format, args_copy);
		out_buffer = heap_buffer;
	}

	if (loc_chars > 0) {
		memcpy(out_buffer + prefix_chars + format_chars, loc_buf, (size_t)loc_chars);
	}

	/* Invoke callbacks with null-terminated message (no trailing newline) */
	if (any_callback) {
		out_buffer[total_no_nl] = '\0';
		if (legacy_cb != NULL) {
			legacy_cb(level, module, out_buffer, total_no_nl, legacy_ud);
		}
		for (int i = 0; i < cb_count; ++i) {
			cb_list[i](level, module, out_buffer, total_no_nl, cb_uds[i]);
		}
	}

	/* Append '\n' + '\0' for stdio / file / OS debug sinks */
	out_buffer[total_no_nl] = '\n';
	out_buffer[total_no_nl + 1] = '\0';
	size_t total_with_nl = total_no_nl + 1;

	if (stdio_enabled) {
		write_stdio_output(info->use_stderr, out_buffer, total_with_nl);
	}

	if (has_file_sink) {
		state_lock_exclusive();
		for (int i = 0; i < CLOG_MAX_SINKS; ++i) {
			if (!g_sinks[i].active || !g_sinks[i].is_file || level > g_sinks[i].max_level) {
				continue;
			}
			clog_file_sink_state_t* fs = &g_sinks[i].file;
			if (fs->max_file_bytes > 0 && fs->current_bytes + total_with_nl > fs->max_file_bytes) {
				rotate_file_sink_locked(fs);
			}
			if (fs->fp != NULL) {
				size_t written = fwrite(out_buffer, 1, total_with_nl, fs->fp);
				fs->current_bytes += written;
				if (level <= CLOG_ERROR) {
					fflush(fs->fp);
				}
			}
		}
		state_unlock_exclusive();
	}

#if defined(__ANDROID__)
	if (!stdio_enabled && (any_callback || has_file_sink)) {
		__android_log_write(info->android_prio, module ? module : "clog", out_buffer);
	}
#endif

#if defined(_WIN32)
	if (flags & CLOG_FLAG_WIN_DEBUG) {
		OutputDebugStringA(out_buffer);
	}
#endif

cleanup:
	free(heap_buffer);
	va_end(args_copy);
}

void clog_vlog(clog_level_t level, const char* module, const char* format, va_list args) {
	clog_vlog_ex(level, module, NULL, 0, format, args);
}

void clog_vlog_fatal(const char* module, const char* format, va_list args) {
	clog_vlog_ex(CLOG_FATAL, module, NULL, 0, format, args);
}

void clog_vlog_error(const char* module, const char* format, va_list args) {
	clog_vlog_ex(CLOG_ERROR, module, NULL, 0, format, args);
}

void clog_vlog_warning(const char* module, const char* format, va_list args) {
	clog_vlog_ex(CLOG_WARNING, module, NULL, 0, format, args);
}

void clog_vlog_info(const char* module, const char* format, va_list args) {
	clog_vlog_ex(CLOG_INFO, module, NULL, 0, format, args);
}

void clog_vlog_debug(const char* module, const char* format, va_list args) {
	clog_vlog_ex(CLOG_DEBUG, module, NULL, 0, format, args);
}

/* =========================================================================
 * Direct Variadic Logging & Fatal Trigger
 * ========================================================================= */
void clog_log_ex(clog_level_t level, const char* module, const char* file, int line, const char* format, ...) {
	va_list args;
	va_start(args, format);
	clog_vlog_ex(level, module, file, line, format, args);
	va_end(args);
}

void clog_log(clog_level_t level, const char* module, const char* format, ...) {
	va_list args;
	va_start(args, format);
	clog_vlog_ex(level, module, NULL, 0, format, args);
	va_end(args);
}

void clog_debug(const char* module, const char* format, ...) {
	va_list args;
	va_start(args, format);
	clog_vlog_ex(CLOG_DEBUG, module, NULL, 0, format, args);
	va_end(args);
}

void clog_info(const char* module, const char* format, ...) {
	va_list args;
	va_start(args, format);
	clog_vlog_ex(CLOG_INFO, module, NULL, 0, format, args);
	va_end(args);
}

void clog_warning(const char* module, const char* format, ...) {
	va_list args;
	va_start(args, format);
	clog_vlog_ex(CLOG_WARNING, module, NULL, 0, format, args);
	va_end(args);
}

void clog_error(const char* module, const char* format, ...) {
	va_list args;
	va_start(args, format);
	clog_vlog_ex(CLOG_ERROR, module, NULL, 0, format, args);
	va_end(args);
}

void clog_fatal(const char* module, const char* format, ...) {
	va_list args;
	va_start(args, format);
	clog_vlog_ex(CLOG_FATAL, module, NULL, 0, format, args);
	va_end(args);
}

void clog_trigger_fatal(const char* module, const char* format, ...) {
	char msg_buf[CLOG_STACK_BUFFER_SIZE];
	msg_buf[0] = '\0';

	va_list args;
	va_start(args, format);
	va_list args_copy;
	va_copy(args_copy, args);
	clog_vlog_ex(CLOG_FATAL, module, NULL, 0, format, args);
	if (format != NULL) {
		vsnprintf(msg_buf, sizeof(msg_buf), format, args_copy);
	}
	va_end(args_copy);
	va_end(args);

	clog_flush_files();

	state_lock_shared();
	clog_fatal_handler_fn handler = g_fatal_handler;
	void* ud = g_fatal_handler_ud;
	state_unlock_shared();

	if (handler != NULL) {
		handler(module, msg_buf, ud);
	}

	if (clog_get_fatal_abort()) {
		abort();
	}
}
