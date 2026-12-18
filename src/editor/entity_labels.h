#pragma once

#include "ecs/component/scene/name.h"
#include "ecs/entity.h"
#include "editor_icon.h"

namespace Vkm::Engine {

class Scene;
enum class LightType;

/// An entity's name, held by value so that a temporary can be passed to ImGui.
struct EntityName {
    char buf[sizeof(Name::value)];
    operator const char*() const { return buf; }
};

/**
 * @brief The name the editor shows for @p id: its Name, or else its kind and slot ("Camera 7").
 *
 * @param scene The scene @p id lives in.
 * @param id    Any entity, named or not.
 * @return The name.
 */
EntityName entityName(const Scene& scene, EntityId id);

/**
 * @brief The glyph for the kind of entity that @p id is, which is the kind that entityName() names.
 *
 * @param scene The scene @p id lives in.
 * @param id    The entity, whose components decide its kind.
 * @return The glyph.
 */
EditorIcon entityIconKind(const Scene& scene, EntityId id);

/**
 * @brief The glyph for a light of @p type, the same as entityIconKind() gives.
 *
 * @param type The light's type.
 * @return The glyph, or the point light's for a value out of range.
 */
EditorIcon lightIcon(LightType type);

} // namespace Vkm::Engine
