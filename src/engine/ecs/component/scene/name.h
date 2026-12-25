#pragma once

#include <string>
#include <string_view>

#include "base/reflect/reflect.h"
#include "ecs/entity.h"

namespace Vkm::Engine {

class Scene;

/**
 * @brief A name for people to read.
 *
 * Make one with makeName().
 */
struct Name {
    char value[64] = {};
};

/**
 * @brief Make a Name.
 *
 * @param text UTF-8. One that is too long is cut after the last whole character that fits, with a warning.
 * @return The Name.
 */
Name makeName(std::string_view text);

/**
 * @brief The entity with a given Name.
 *
 * @param scene The scene to search.
 * @param name  The whole name.
 * @return The one with the lowest slot, or null when none has it.
 */
EntityId findNamed(const Scene& scene, std::string_view name);

/**
 * @brief An entity as a message names it: its Name, where it has one, and its slot.
 *
 * @param scene  The scene that it is in, or was.
 * @param entity Any id. A null one and one that is destroyed are said to be that.
 * @return Such as "'Door' (entity 12)", to stand in a sentence.
 */
std::string described(const Scene& scene, EntityId entity);

} // namespace Vkm::Engine

VKM_REFLECT_BEGIN(::Vkm::Engine::Name)
    VKM_F(value, "UTF-8, null-terminated: 63 bytes at most")
VKM_REFLECT_END()
