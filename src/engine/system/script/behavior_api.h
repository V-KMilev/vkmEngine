#pragma once

// What every behavior uses: its base class, addBehavior, the module's entry, glm and the log. A game file includes each component, and any other part of the engine it uses, by its path, so a change to one rebuilds only the files that use it. Engine code does not use it.

#include <glm/glm.hpp>
#include <glm/gtc/constants.hpp>
#include <glm/gtc/quaternion.hpp>

#include "vkm_log/logger.h"

#include "system/script/behavior.h"
#include "system/script/behaviors.h"
#include "system/script/module/module_entry.h"
