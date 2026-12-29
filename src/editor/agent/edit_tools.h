#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <nlohmann/json_fwd.hpp>

#include "agent/agent_tools.h"
#include "base/reflect/enum_names.h"
#include "base/reflect/reflect.h"

namespace Vkm::Engine {

class CommandStack;

/**
 * @brief The tools of an agent that change the open scene and the project's settings (agentTools).
 *
 * All that one call changes is one undo step, which has the agent's title. A call that is refused has changed nothing.
 */
namespace EditTools {

/// Any JSON object, which the tool reads itself.
struct Values {
    std::shared_ptr<const nlohmann::json> json;
};

/// The shape of any object, whatever @p values holds (ReflectJson::shapeOf).
nlohmann::json leafToJson(const Values& values);
void leafFromJson(const nlohmann::json& from, Values& values);

/// An entity by its number, or by the word that an earlier change of the same call gave it (Change::as).
struct EntityWord {
    uint32_t    number = 0;
    std::string word;  ///< Empty when the number counts.
};

/// Null, as either kind of value will do (ReflectJson::shapeOf).
nlohmann::json leafToJson(const EntityWord& entity);
void leafFromJson(const nlohmann::json& from, EntityWord& entity);

struct Change {
    std::optional<EntityWord>               entity;
    std::optional<std::string>              make;
    std::optional<EntityWord>               copy;
    std::optional<std::string>              as;
    std::optional<EntityWord>               parent;
    std::optional<Values>                   set;
    std::optional<std::vector<std::string>> remove;
    std::optional<bool>                     destroy;
};

struct EditArguments {
    std::string         title;
    std::vector<Change> changes;
};

enum class Settings : uint8_t { Environment, Physics, Project, Count };

struct SettingsArguments {
    Settings              of = Settings::Environment;
    std::optional<Values> set;
};

struct UndoArguments {
    std::optional<uint32_t> steps;
};

enum class SceneAction : uint8_t { Save, Open, New, Count };

struct SceneArguments {
    SceneAction                action = SceneAction::Save;
    std::optional<std::string> path;
};

/// Makes, changes and deletes entities, and gives a line for each as `find` does.
std::string edit(AgentCall& call, const EditArguments& given);

/// Changes one block of settings, if asked to, and gives all its values.
std::string settings(AgentCall& call, const SettingsArguments& given);

/// Takes back the agents' own newest steps, until one of the person comes.
std::string undo(AgentCall& call, const UndoArguments& given);

/// Saves the scene, or opens another one.
AgentAnswer scene(AgentCall& call, const SceneArguments& given);

/// The title of the newest step of @p commands, or null when no agent made it.
const char* newestStep(const CommandStack& commands);

} // namespace EditTools

} // namespace Vkm::Engine

VKM_ENUM_NAMES(::Vkm::Engine::EditTools::Settings, "environment", "physics", "project")
VKM_ENUM_NAMES(::Vkm::Engine::EditTools::SceneAction, "save", "open", "new")

VKM_REFLECT_BEGIN(::Vkm::Engine::EditTools::Change)
    VKM_F(entity, "The entity to change, by its number. For a new one, give 'make' or 'copy' instead.")
    VKM_F(make, "What to make: 'Empty', 'Cube' or another of the kinds that this tool names, or a prefab, a mesh, a sound or a terrain by the name that 'assets' gives.")
    VKM_F(copy, "The entity to copy with all below it, by its number. The copy begins where the entity is.")
    VKM_F(as, "A word of yours for this entity, such as 'row'. Later changes of the same call can name it so in 'entity', 'copy' and 'parent', and in each field of 'set' that holds an entity, so one call builds a whole tree.")
    VKM_F(parent, "Puts it below this entity. 0 is the top of the scene. What was there before stays in its place in the world, and what is made begins at the origin of its parent.")
    VKM_F(set, "Components and behaviors by name, each with the fields to change as 'read' gives them, such as {\"Transform\": {\"position\": [0, 1, 0]}, \"Light\": {\"intensity\": 20}}. One that it does not have is added. A field that you leave out stays as it is, and a list is replaced whole. A Transform is relative to the parent, whose scale stretches it too, and its rotation is a quaternion [w, x, y, z]. A new scale resizes the entity's Collider with it, unless you set the Collider too.")
    VKM_F(remove, "Components and behaviors to take off, by name")
    VKM_F(destroy, "true deletes the entity and all below it")
VKM_REFLECT_END()

VKM_REFLECT_BEGIN(::Vkm::Engine::EditTools::EditArguments)
    VKM_F(title, "What you do, in a few words, such as 'Lamps along the pier'. The person sees it in their undo history.")
    VKM_F(changes, "The changes, made in this order")
VKM_REFLECT_END()

VKM_REFLECT_BEGIN(::Vkm::Engine::EditTools::SettingsArguments)
    VKM_F(of, "The scene's environment (sky, sun, weather with its fog, sound of the place), the scene's physics, or the project (name, entry scene, input actions, render settings and the rest)")
    VKM_F(set, "The fields to change, nested as the answer has them. The rest stays as it is, and a list is replaced whole. Left out, nothing changes.")
VKM_REFLECT_END()

VKM_REFLECT_BEGIN(::Vkm::Engine::EditTools::UndoArguments)
    VKM_F(steps, "How many of your steps to take back. One when left out.")
VKM_REFLECT_END()

VKM_REFLECT_BEGIN(::Vkm::Engine::EditTools::SceneArguments)
    VKM_F(action, "'save' the open scene and the project's settings, 'open' the scene at 'path', or begin a 'new' one")
    VKM_F(path, "A scene's file from the project's folder, such as 'scenes/harbor.json'. For 'save' it gives the scene another file, and a new scene needs one.")
VKM_REFLECT_END()
