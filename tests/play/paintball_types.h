#pragma once

// Paintball's components and its Match, as its own sources declare them.

#include "system/script/behavior_api.h"

// VKM_BEHAVIOR lists a behavior in the module it is built into. A test only reads the behaviors that the game's own module made.
#pragma push_macro("VKM_BEHAVIOR")
#undef VKM_BEHAVIOR
#define VKM_BEHAVIOR(Type) VKM_REFLECT_BEGIN(Type)
#include "paintball/src/match.h"
#include "paintball/src/paint.h"
#include "paintball/src/pod_box.h"
#pragma pop_macro("VKM_BEHAVIOR")
