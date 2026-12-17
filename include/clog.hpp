#pragma once

#include "clog.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <utility>

namespace clog
{

using Level = clog_level_t;
using SinkId = clog_sink_id_t;
using SinkCallback = std::function<void(Level level, std::string_view module, std::string_view message)>;
using FatalCallback = std::function<void(std::string_view module, std::string_view message)>;

inline void setLevel(Level maxLevel) { clog_set_level(maxLevel); }
inline Level getLevel() { return clog_get_level(); }

inline void setModuleLevel(const char* module, Level maxLevel) { clog_set_module_level(module, maxLevel); }
inline void clearModuleLevel(const char* module) { clog_clear_module_level(module); }
inline void clearAllModuleLevels() { clog_clear_all_module_levels(); }
inline Level getEffectiveLevel(const char* module) { return clog_get_effective_level(module); }

inline void setStdioEnabled(bool enabled) { clog_set_stdio_enabled(enabled); }
inline bool isStdioEnabled() { return clog_is_stdio_enabled(); }

inline void setFlags(uint32_t flags) { clog_set_flags(flags); }
inline uint32_t getFlags() { return clog_get_flags(); }
inline void flushFiles() { clog_flush_files(); }
inline void setFatalAbort(bool shouldAbort) { clog_set_fatal_abort(shouldAbort); }

/**
 * RAII move-only custom lambda sink. Automatically unregisters on destruction.
 */
class ScopedSink
{
public:
	ScopedSink() = default;

	explicit ScopedSink(SinkCallback fn, Level maxLevel = CLOG_DEBUG)
		: m_fn(std::make_unique<SinkCallback>(std::move(fn)))
	{
		if (m_fn && *m_fn)
		{
			m_id = clog_add_sink(&ScopedSink::trampoline, m_fn.get(), maxLevel);
		}
	}

	~ScopedSink() { reset(); }

	ScopedSink(const ScopedSink&) = delete;
	ScopedSink& operator=(const ScopedSink&) = delete;

	ScopedSink(ScopedSink&& other) noexcept
		: m_fn(std::move(other.m_fn)), m_id(other.m_id)
	{
		other.m_id = CLOG_INVALID_SINK;
	}

	ScopedSink& operator=(ScopedSink&& other) noexcept
	{
		if (this != &other)
		{
			reset();
			m_fn = std::move(other.m_fn);
			m_id = other.m_id;
			other.m_id = CLOG_INVALID_SINK;
		}
		return *this;
	}

	void reset()
	{
		if (m_id != CLOG_INVALID_SINK)
		{
			clog_remove_sink(m_id);
			m_id = CLOG_INVALID_SINK;
		}
		m_fn.reset();
	}

	explicit operator bool() const noexcept { return m_id != CLOG_INVALID_SINK; }
	SinkId id() const noexcept { return m_id; }

private:
	static void trampoline(
		clog_level_t level,
		const char* module,
		const char* message,
		size_t messageLen,
		void* userData)
	{
		auto* fn = static_cast<SinkCallback*>(userData);
		if (fn && *fn)
		{
			(*fn)(level, module ? std::string_view(module) : std::string_view(), std::string_view(message, messageLen));
		}
	}

	std::unique_ptr<SinkCallback> m_fn;
	SinkId m_id = CLOG_INVALID_SINK;
};

/**
 * RAII move-only rotating file sink. Flushes & closes file on destruction.
 */
class ScopedFileSink
{
public:
	ScopedFileSink() = default;

	explicit ScopedFileSink(
		const char* filepath,
		Level maxLevel = CLOG_DEBUG,
		size_t maxFileBytes = 0,
		uint32_t maxBackupFiles = 0)
	{
		m_id = clog_add_file_sink(filepath, maxLevel, maxFileBytes, maxBackupFiles);
	}

	~ScopedFileSink() { reset(); }

	ScopedFileSink(const ScopedFileSink&) = delete;
	ScopedFileSink& operator=(const ScopedFileSink&) = delete;

	ScopedFileSink(ScopedFileSink&& other) noexcept : m_id(other.m_id)
	{
		other.m_id = CLOG_INVALID_SINK;
	}

	ScopedFileSink& operator=(ScopedFileSink&& other) noexcept
	{
		if (this != &other)
		{
			reset();
			m_id = other.m_id;
			other.m_id = CLOG_INVALID_SINK;
		}
		return *this;
	}

	void reset()
	{
		if (m_id != CLOG_INVALID_SINK)
		{
			clog_remove_sink(m_id);
			m_id = CLOG_INVALID_SINK;
		}
	}

	explicit operator bool() const noexcept { return m_id != CLOG_INVALID_SINK; }
	SinkId id() const noexcept { return m_id; }

private:
	SinkId m_id = CLOG_INVALID_SINK;
};

/**
 * RAII per-module level override. Clears the module override on destruction.
 */
class ScopedModuleLevel
{
public:
	ScopedModuleLevel(const char* module, Level maxLevel)
		: m_module(module ? module : "")
	{
		if (!m_module.empty())
		{
			clog_set_module_level(m_module.c_str(), maxLevel);
		}
	}

	~ScopedModuleLevel()
	{
		if (!m_module.empty())
		{
			clog_clear_module_level(m_module.c_str());
		}
	}

	ScopedModuleLevel(const ScopedModuleLevel&) = delete;
	ScopedModuleLevel& operator=(const ScopedModuleLevel&) = delete;

private:
	std::string m_module;
};

/**
 * RAII custom fatal handler. Clears handler on destruction.
 */
class ScopedFatalHandler
{
public:
	explicit ScopedFatalHandler(FatalCallback fn)
		: m_fn(std::make_unique<FatalCallback>(std::move(fn)))
	{
		if (m_fn && *m_fn)
		{
			clog_set_fatal_handler(&ScopedFatalHandler::trampoline, m_fn.get());
		}
	}

	~ScopedFatalHandler()
	{
		clog_set_fatal_handler(nullptr, nullptr);
	}

	ScopedFatalHandler(const ScopedFatalHandler&) = delete;
	ScopedFatalHandler& operator=(const ScopedFatalHandler&) = delete;

private:
	static void trampoline(const char* module, const char* message, void* userData)
	{
		auto* fn = static_cast<FatalCallback*>(userData);
		if (fn && *fn)
		{
			(*fn)(module ? std::string_view(module) : std::string_view(),
			      message ? std::string_view(message) : std::string_view());
		}
	}

	std::unique_ptr<FatalCallback> m_fn;
};

} // namespace clog
