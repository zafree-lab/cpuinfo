# clog

Zero-dependency C11 logging library + C++17 RAII wrapper (standalone v2.1.0).

## Features
- Pure C11 (`include/clog.h`, `src/clog.c`) + header-only C++17 (`include/clog.hpp`), Static & Shared (DLL)
- Multi-sink & built-in rotating file sink (`clog_add_sink`, `clog_add_file_sink`)
- Per-module log levels (`clog_set_module_level`) & runtime/compile-time filtering
- Game-loop anti-spam (`CLOG_ONCE`, `CLOG_EVERY_N`, `CLOG_THROTTLE_MS`)
- Optional timestamp, thread ID, `file:line`, ANSI color, Windows debug output & custom fatal handler

## Build & Test
```bash
cmake -S . -B build
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```
Options: `-DCLOG_BUILD_SHARED=ON`, `-DCLOG_BUILD_TESTS=OFF`, `-DCLOG_LOG_TO_STDIO=OFF`.
