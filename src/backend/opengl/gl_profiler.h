#pragma once

/**
 * @brief GPU profiler macros over Tracy, with the CPU macros of profiler.h.
 *
 * TracyOpenGL.hpp inlines GL timer queries without a loader, so this includes vkm_opengl/core/gl.h first: a target without OpenGL fails to compile, not silently.
 *
 *   PROFILE_GPU_CONTEXT();   // once, on the GL thread, after the GL context exists
 *   PROFILE_GPU_COLLECT();   // once per frame, after GPU work has been submitted
 *   PROFILE_GPU_SCOPE("Shadow");                // string literal
 *   PROFILE_GPU_SCOPE_NAMED(passName.c_str());  // dynamic name
 */

#include "base/profiler.h"

#if VKM_PROFILER

#include "vkm_opengl/core/gl.h"
#include <tracy/TracyOpenGL.hpp>

#define PROFILE_GPU_CONTEXT()               TracyGpuContext
#define PROFILE_GPU_COLLECT()               TracyGpuCollect
#define PROFILE_GPU_SCOPE(name_literal) \
    TracyGpuNamedZone(VKM_PROFILE_CONCAT(vkmProfileGpuZone_, __LINE__), name_literal, true)
#define PROFILE_GPU_SCOPE_NAMED(name_cstr) \
    TracyGpuZoneTransient(VKM_PROFILE_CONCAT(vkmProfileGpuZone_, __LINE__), name_cstr, true)

#else

#define PROFILE_GPU_CONTEXT()               ((void)0)
#define PROFILE_GPU_COLLECT()               ((void)0)
#define PROFILE_GPU_SCOPE(name_literal)     ((void)0)
#define PROFILE_GPU_SCOPE_NAMED(name_cstr)  ((void)0)

#endif
