#pragma once

/**
 * @brief The macros for CPU zones and plots in Tracy.
 *
 * Every macro does nothing without VKM_PROFILER. GPU zones are in the backend.
 */

#ifndef VKM_PROFILER
    #define VKM_PROFILER 0
#endif

#if VKM_PROFILER

// Tracy's header calls vsnprintf but does not include <cstdio>.
#include <cstdio>

#include <tracy/Tracy.hpp>

// __LINE__ lets one block hold several scopes.
#define VKM_PROFILE_CONCAT_(a, b) a##b
#define VKM_PROFILE_CONCAT(a, b)  VKM_PROFILE_CONCAT_(a, b)

#define PROFILE_FRAME_MARK()              FrameMark
#define PROFILE_SCOPE(name_literal) \
    ZoneNamedN(VKM_PROFILE_CONCAT(vkmProfileZone_, __LINE__), name_literal, true)
#define PROFILE_SCOPE_NAMED(name_cstr) \
    ZoneTransientN(VKM_PROFILE_CONCAT(vkmProfileZone_, __LINE__), name_cstr, true)
#define PROFILE_PLOT(name_literal, value) TracyPlot(name_literal, value)

#else

// A sizeof does not evaluate its argument, and keeps a value that is only plotted from being unused.
#define PROFILE_FRAME_MARK()                ((void)0)
#define PROFILE_SCOPE(name_literal)         ((void)sizeof(name_literal))
#define PROFILE_SCOPE_NAMED(name_cstr)      ((void)sizeof(name_cstr))
#define PROFILE_PLOT(name_literal, value)   ((void)sizeof(name_literal), (void)sizeof(value))

#endif
