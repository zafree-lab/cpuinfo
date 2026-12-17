#define _CRT_SECURE_NO_WARNINGS
#include <clog.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(cond, msg)                                                      \
	do {                                                                      \
		if (!(cond)) {                                                        \
			fprintf(stderr, "[FAIL] %s:%d: %s\n", __FILE__, __LINE__, (msg)); \
			return 1;                                                         \
		}                                                                     \
	} while (0)

/* Backward-compatible compile-time macro loggers */
CLOG_DEFINE_LOG_DEBUG(named_log_debug, "UnitTest", CLOG_DEBUG)
CLOG_DEFINE_LOG_INFO(named_log_info, "UnitTest", CLOG_INFO)
CLOG_DEFINE_LOG_WARNING(named_log_warning, "UnitTest", CLOG_WARNING)
CLOG_DEFINE_LOG_ERROR(named_log_error, "UnitTest", CLOG_ERROR)
CLOG_DEFINE_LOG_DEBUG(nameless_log_debug, NULL, CLOG_DEBUG)
CLOG_DEFINE_LOG_DEBUG(suppressed_log_debug, "Suppressed", CLOG_INFO)

typedef struct CaptureState {
	int call_count;
	clog_level_t last_level;
	char last_module[128];
	char last_message[4096];
	size_t last_len;
	int expected_magic;
} CaptureState;

static void capture_callback(
	clog_level_t level,
	const char* module,
	const char* message,
	size_t message_length,
	void* user_data)
{
	CaptureState* st = (CaptureState*)user_data;
	if (!st || st->expected_magic != 0xC106) return;

	st->call_count++;
	st->last_level = level;
	st->last_len = message_length;

	if (module) {
		snprintf(st->last_module, sizeof(st->last_module), "%s", module);
	} else {
		st->last_module[0] = '\0';
	}

	size_t copy_len = message_length < sizeof(st->last_message) - 1
		? message_length
		: sizeof(st->last_message) - 1;
	memcpy(st->last_message, message, copy_len);
	st->last_message[copy_len] = '\0';
}

typedef struct FatalState {
	int count;
	char module[64];
	char message[256];
} FatalState;

static void test_fatal_handler(const char* module, const char* message, void* user_data) {
	FatalState* fs = (FatalState*)user_data;
	if (!fs) return;
	fs->count++;
	snprintf(fs->module, sizeof(fs->module), "%s", module ? module : "");
	snprintf(fs->message, sizeof(fs->message), "%s", message ? message : "");
}

static bool file_exists(const char* path) {
	FILE* f = fopen(path, "rb");
	if (!f) return false;
	fclose(f);
	return true;
}

int main(void) {
	printf("=== clog v%d.%d.%d C11 Test Suite ===\n",
		CLOG_VERSION_MAJOR, CLOG_VERSION_MINOR, CLOG_VERSION_PATCH);

	CaptureState cap;
	memset(&cap, 0, sizeof(cap));
	cap.expected_magic = 0xC106;

	clog_set_stdio_enabled(false);
	clog_set_callback(capture_callback, &cap);
	clog_set_level(CLOG_DEBUG);
	clog_set_flags(CLOG_FLAG_NONE);

	/* 1. Macro loggers & Direct API */
	named_log_debug("hello %d", 42);
	CHECK(cap.call_count == 1 && strcmp(cap.last_message, "Debug (UnitTest): hello 42") == 0, "named_log_debug");
	nameless_log_debug("no module");
	CHECK(cap.call_count == 2 && strcmp(cap.last_message, "Debug: no module") == 0, "nameless_log_debug");
	suppressed_log_debug("must not appear");
	CHECK(cap.call_count == 2, "compile-time suppressed macro");
	named_log_info("i");
	named_log_warning("w");
	named_log_error("e");
	CHECK(cap.call_count == 5, "info/warn/error macros");

	clog_info("Render", "frame=%u", 60u);
	CHECK(strcmp(cap.last_message, "Note (Render): frame=60") == 0, "direct clog_info");
	printf("[OK] Macro loggers & direct variadic API\n");

	/* 2. Per-Module Log Level Filtering */
	clog_set_level(CLOG_WARNING);
	clog_set_module_level("Vulkan", CLOG_DEBUG);
	clog_set_module_level("Physics", CLOG_ERROR);

	int before = cap.call_count;
	clog_debug("Audio", "filtered by global WARNING");
	CHECK(cap.call_count == before, "global WARNING filters Audio DEBUG");

	clog_debug("Vulkan", "allowed by module override");
	CHECK(cap.call_count == before + 1, "Vulkan DEBUG override works");

	clog_warning("Physics", "filtered by Physics ERROR override");
	CHECK(cap.call_count == before + 1, "Physics WARNING filtered by module ERROR");

	clog_error("Physics", "allowed by Physics ERROR");
	CHECK(cap.call_count == before + 2, "Physics ERROR allowed");

	clog_clear_all_module_levels();
	clog_set_level(CLOG_DEBUG);
	printf("[OK] Per-module log level filtering\n");

	/* 3. Multi-Sink with Per-Sink Level Filtering */
	CaptureState sink_err;
	memset(&sink_err, 0, sizeof(sink_err));
	sink_err.expected_magic = 0xC106;

	clog_sink_id_t s1 = clog_add_sink(capture_callback, &sink_err, CLOG_ERROR);
	CHECK(s1 >= 0, "add error-only sink");

	clog_info("Multi", "info only in main");
	CHECK(sink_err.call_count == 0, "error-only sink ignores INFO");

	clog_error("Multi", "boom");
	CHECK(sink_err.call_count == 1 && strcmp(sink_err.last_message, "Error in Multi: boom") == 0, "error-only sink receives ERROR");

	clog_remove_sink(s1);
	clog_error("Multi", "after remove");
	CHECK(sink_err.call_count == 1, "removed sink stops receiving");
	printf("[OK] Multi-sink with per-sink level filtering\n");

	/* 4. Built-in Rotating File Sink */
	const char* log_path = "test_clog_rotate.log";
	const char* rot1 = "test_clog_rotate.log.1";
	const char* rot2 = "test_clog_rotate.log.2";
	remove(log_path);
	remove(rot1);
	remove(rot2);

	clog_sink_id_t fsink = clog_add_file_sink(log_path, CLOG_INFO, 80, 2);
	CHECK(fsink >= 0, "add rotating file sink");
	for (int i = 0; i < 6; ++i) {
		clog_info("File", "rotating line number %02d payload 0123456789", i);
	}
	clog_flush_files();
	clog_remove_sink(fsink);

	CHECK(file_exists(log_path), "active log file exists");
	CHECK(file_exists(rot1), "rotated backup .1 exists");
	CHECK(file_exists(rot2), "rotated backup .2 exists");
	remove(log_path);
	remove(rot1);
	remove(rot2);
	printf("[OK] Built-in rotating file sink\n");

	/* 5. Thread ID + Source Location Flags */
	clog_set_flags(CLOG_FLAG_TIMESTAMP | CLOG_FLAG_THREAD_ID | CLOG_FLAG_SOURCE_LOC | CLOG_FLAG_COLOR);
	CLOG_WARN_LOC("Loc", "check location");
	CHECK(strstr(cap.last_message, "[T:") != NULL, "thread ID present");
	CHECK(strstr(cap.last_message, "(test_clog.c:") != NULL, "source file:line present");
	CHECK(strstr(cap.last_message, "\x1b[33m") != NULL, "ANSI color present");
	clog_set_flags(CLOG_FLAG_NONE);
	printf("[OK] Timestamp, Thread ID, Source Location & ANSI Color flags\n");

	/* 6. Game-Loop Anti-Spam Macros */
	before = cap.call_count;
	for (int i = 0; i < 10; ++i) {
		CLOG_ONCE(CLOG_INFO, "Loop", "only once %d", i);
	}
	CHECK(cap.call_count == before + 1, "CLOG_ONCE fired exactly once");

	before = cap.call_count;
	for (int i = 0; i < 10; ++i) {
		CLOG_EVERY_N(3, CLOG_INFO, "Loop", "every 3rd %d", i);
	}
	/* i = 0, 3, 6, 9 -> 4 times */
	CHECK(cap.call_count == before + 4, "CLOG_EVERY_N(3) fired 4 times in 10 iterations");

	before = cap.call_count;
	for (int i = 0; i < 5; ++i) {
		CLOG_THROTTLE_MS(10000, CLOG_INFO, "Loop", "throttled %d", i);
	}
	CHECK(cap.call_count == before + 1, "CLOG_THROTTLE_MS fired once within interval");
	printf("[OK] Game-loop anti-spam (CLOG_ONCE, CLOG_EVERY_N, CLOG_THROTTLE_MS)\n");

	/* 7. Custom Fatal Handler (with abort disabled for test) */
	FatalState fstate;
	memset(&fstate, 0, sizeof(fstate));
	clog_set_fatal_abort(false);
	clog_set_fatal_handler(test_fatal_handler, &fstate);
	clog_trigger_fatal("Crash", "code=%d", 99);
	CHECK(fstate.count == 1, "fatal handler called");
	CHECK(strcmp(fstate.module, "Crash") == 0, "fatal handler module");
	CHECK(strcmp(fstate.message, "code=99") == 0, "fatal handler message");
	clog_set_fatal_handler(NULL, NULL);
	clog_set_fatal_abort(true);
	printf("[OK] Custom fatal handler\n");

	/* 8. Heap buffer path (>1KB message & >1KB module) */
	char big_msg[2048];
	memset(big_msg, 'A', sizeof(big_msg) - 1);
	big_msg[sizeof(big_msg) - 1] = '\0';
	clog_info("Big", "%s", big_msg);
	CHECK(cap.last_len == strlen("Note (Big): ") + 2047, "heap message exact length");

	char big_mod[1200];
	memset(big_mod, 'M', sizeof(big_mod) - 1);
	big_mod[sizeof(big_mod) - 1] = '\0';
	clog_error(big_mod, "ok");
	CHECK(cap.last_len == strlen("Error in : ok") + 1199, "heap module exact length");
	printf("[OK] Heap buffer path (>1KB message & module)\n");

	clog_set_callback(NULL, NULL);
	clog_clear_sinks();
	clog_set_stdio_enabled(true);
	printf("=== ALL C11 CLOG TESTS PASSED ===\n");
	return 0;
}
