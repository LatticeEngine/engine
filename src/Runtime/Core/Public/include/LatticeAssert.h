#pragma once

/// @file
/// LATTICE_ASSERT: checks an invariant in Debug builds, costs nothing in Release.

#include <format>

#include "Logging/Logger.h"

/// Stops in the debugger: a breakpoint when one is attached, a crash otherwise.
#if defined(_MSC_VER)
	#define LATTICE_DEBUG_BREAK() __debugbreak()
#elif defined(__clang__) || defined(__GNUC__)
	#define LATTICE_DEBUG_BREAK() __builtin_trap()
#else
	#include <cstdlib>
	#define LATTICE_DEBUG_BREAK() std::abort()
#endif

/// @def LATTICE_ASSERT(condition, cat, msg)
/// Checks `condition` in Debug builds; does nothing in Release.
///
/// When the condition is false, logs a Critical message with the condition, `msg`, the file
/// and the line, flushes the logger, then stops in the debugger (LATTICE_DEBUG_BREAK).
/// In Release the condition is **not evaluated**: it must have no side effect.
///
/// @param condition What must be true.
/// @param cat A logging::Category, as a bare name (`Core`, `Math`...), as in the LATTICE_LOG_* macros.
/// @param msg What went wrong, for the person reading the log.
///
/// ```cpp
/// LATTICE_ASSERT(ptr != nullptr, Renderer, "Texture must be loaded");
/// ```
///
/// LATTICE_DEBUG is defined for Debug builds by the Core module's CMakeLists.txt (ADR-0014).
#ifdef LATTICE_DEBUG
#define LATTICE_ASSERT(condition, cat, msg) \
	do { \
		if (!(condition)) { \
			::lattice::Logger::printMsg(::lattice::logging::Level::Critical, ::lattice::logging::Category::cat, \
				std::format("Assertion failed: ({}) - {} [{}:{}]", #condition, msg, __FILE__, __LINE__)); \
			::lattice::Logger::getInstance().flush(); \
			LATTICE_DEBUG_BREAK(); \
		} \
	} while (0)
#else
// sizeof keeps the condition "used" (no unused-variable warnings) without evaluating it.
#define LATTICE_ASSERT(condition, cat, msg) ((void)sizeof(!(condition)))
#endif
