#include <clog.hpp>

#include <cstdio>
#include <string>
#include <vector>

#define CHECK(cond, msg)                                                          \
	do {                                                                          \
		if (!(cond)) {                                                            \
			std::fprintf(stderr, "[FAIL] %s:%d: %s\n", __FILE__, __LINE__, (msg)); \
			return 1;                                                             \
		}                                                                         \
	} while (0)

int main()
{
	std::printf("=== clog C++17 RAII Wrapper Test ===\n");

	clog::setStdioEnabled(false);
	clog::setLevel(CLOG_WARNING);
	clog::setFlags(CLOG_FLAG_SOURCE_LOC);

	std::vector<std::string> captured;
	{
		clog::ScopedSink sink(
			[&](clog::Level lvl, std::string_view mod, std::string_view msg) {
				(void)lvl;
				(void)mod;
				captured.emplace_back(msg);
			},
			CLOG_DEBUG);

		CHECK(static_cast<bool>(sink), "ScopedSink registered");

		{
			clog::ScopedModuleLevel modScope("Shader", CLOG_DEBUG);
			CLOG_DEBUG_LOC("Shader", "compiled %d variants", 4);
		}
		/* After ScopedModuleLevel exits, Shader falls back to global WARNING */
		CLOG_DEBUG_LOC("Shader", "must be filtered now");
	}
	/* After ScopedSink exits, callback is unregistered */
	clog_error("Shader", "must not be captured after ScopedSink destroyed");

	CHECK(captured.size() == 1, "exactly 1 message captured");
	CHECK(captured[0].find("Debug (Shader): compiled 4 variants") != std::string::npos, "message text matches");
	CHECK(captured[0].find("(test_clog_cpp.cpp:") != std::string::npos, "source location present");

	/* Test ScopedFatalHandler */
	bool fatalCalled = false;
	clog::setFatalAbort(false);
	{
		clog::ScopedFatalHandler fh([&](std::string_view mod, std::string_view msg) {
			if (mod == "GPU" && msg == "device lost")
				fatalCalled = true;
		});
		clog_trigger_fatal("GPU", "%s", "device lost");
	}
	clog::setFatalAbort(true);
	CHECK(fatalCalled, "ScopedFatalHandler invoked");

	clog::setFlags(CLOG_FLAG_NONE);
	clog::setLevel(CLOG_DEBUG);
	clog::setStdioEnabled(true);
	std::printf("=== ALL C++17 CLOG TESTS PASSED ===\n");
	return 0;
}
