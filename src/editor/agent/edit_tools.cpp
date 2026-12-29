#include "agent/edit_tools.h"

#include <algorithm>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include <glm/glm.hpp>
#include <nlohmann/json.hpp>

#include "vkm_log/log_file.h"
#include "vkm_log/logger.h"

#include "actions/component_actions.h"
#include "actions/create_entity.h"
#include "actions/edit_actions.h"
#include "actions/prefab_actions.h"
#include "agent/agent_components.h"
#include "agent/scene_tools.h"
#include "core/frame_context.h"
#include "ecs/component/scene/transform.h"
#include "ecs/component/script/script_component.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/scene.h"
#include "ecs/settings/environment.h"
#include "ecs/settings/physics_settings.h"
#include "editor_core_context.h"
#include "editor_state.h"
#include "entity_labels.h"
#include "io/asset/asset_loader.h"
#include "io/json/json_file.h"
#include "io/json/reflect_json.h"
#include "io/project/actions_json.h"
#include "io/project/project.h"
#include "io/project/roots.h"
#include "io/scene/asset_refs.h"
#include "io/scene/component_serializer.h"
#include "io/scene/entity_mapping.h"
#include "io/scene/held_json.h"
#include "io/scene/scene_file.h"
#include "io/scene/unread_keys.h"
#include "log_tail.h"
#include "session/asset/editor_cook.h"
#include "session/play_session.h"
#include "session/scene_session.h"
#include "system/script/behavior_base.h"
#include "system/script/behavior_registry.h"
#include "undo/component_edit.h"
#include "undo/composite_command.h"
#include "undo/settings_edit_command.h"
#include "view/view_placement.h"

namespace Vkm::Engine::EditTools {

nlohmann::json leafToJson(const Values&) {
    return nlohmann::json::object();
}

void leafFromJson(const nlohmann::json& from, Values& values) {
    values.json = std::make_shared<const nlohmann::json>(from);
}

nlohmann::json leafToJson(const EntityWord&) {
    return nullptr;
}

void leafFromJson(const nlohmann::json& from, EntityWord& entity) {
    if (!from.is_string() && !from.is_number_integer()) throw AgentRefusal("an entity goes by its number, or by the word that 'as' gave it, and not by " + from.dump());
    if (from.is_string()) entity.word = from;
    else                  ReflectJson::leafFromJson(from, entity.number);
}

namespace {

using nlohmann::json;

// All that one call of an agent has changed.
class AgentStep : public CompositeCommand {
    public:
        explicit AgentStep(std::string title)
            : CompositeCommand(nullptr)
            , m_title(std::move(title))
        {}
        ~AgentStep() override = default;

        AgentStep(const AgentStep& other) = delete;
        AgentStep& operator=(const AgentStep& other) = delete;

        AgentStep(AgentStep && other) = delete;
        AgentStep& operator=(AgentStep && other) = delete;

    public:
        const char* label() const override { return m_title.c_str(); }
        size_t bytes() const override { return CompositeCommand::bytes() + m_title.capacity(); }
        bool tryMerge(Command&) override { return false; }

    private:
        std::string m_title;
};

constexpr const char* PART = "AI Agent";  ///< The label of a step inside an AgentStep, which nobody sees.

// Makes one step of all that `work` changes, or changes nothing when that throws. The person's selection stays theirs.
template<typename Work>
void asOneStep(EditorCoreContext& ec, std::string title, Work&& work) {
    letPersonFinish(ec);
    Document& document = ec.state.document;
    const Selection selection = document.selection;
    document.commands.beginGroup(std::make_unique<AgentStep>(std::move(title)));
    try {
        work();
    } catch (...) {
        document.commands.dropGroup(ec.frame.scene, ec.state);
        document.selection = selection;
        throw;
    }
    document.commands.endGroup();
    document.selection = selection;
    document.selection.prune(ec.frame.scene);
}

template<typename Names>
std::string listed(const Names& names) {
    std::string list;
    for (const auto& name : names) list += (list.empty() ? "" : ", ") + std::string(name);
    return list;
}

EntityId placed(EditorCoreContext& ec, const std::string& what, EntityId parent) {
    // What the person looks at and has selected has no part in it.
    const ViewAim nowhere;
    ec.state.document.selection.clear();
    std::vector<std::string> kinds;
    for (const EditorActions::EntityKindRow& row : EditorActions::entityKinds()) {
        if (what == row.name) return EditorActions::createEntity(ec, row.kind, nowhere, parent);
        kinds.emplace_back(row.name);
    }
    const std::vector<std::string> prefabs = EditorActions::listPrefabs();
    if (std::binary_search(prefabs.begin(), prefabs.end(), what)) return EditorActions::placePrefab(ec, what, nowhere);

    EntityId made;
    bool known = false;
    forEachAssetKind([&](auto asset) {
        const AssetType type = ASSET_TYPE<typename decltype(asset)::Type>;
        if (known || !EditorActions::makesEntity(type)) return;
        const std::vector<std::string> names = ec.state.project.cook->namesOf(type);
        known = std::binary_search(names.begin(), names.end(), what);
        if (known) made = EditorActions::placeAsset(ec, type, loadAsset(type, what, Loader(ec.frame.resources)), nowhere);
    });
    if (!known) {
        throw AgentRefusal("nothing can be made from '" + what + "'. It is one of: " + listed(kinds)
            + "; or the name of a prefab, a mesh, a sound or a terrain that 'assets' gives");
    }
    return made;
}

EntityId copyOf(EditorCoreContext& ec, EntityId source) {
    Selection& selection = ec.state.document.selection;
    selection.select(source);
    EditorActions::duplicateSelection(ec, true);
    return selection.active() != source ? selection.active() : EntityId{};
}

void moveUnder(EditorCoreContext& ec, EntityId entity, EntityId parent) {
    if (HierarchyOperations::parentOf(ec.world(), entity) == parent) return;
    EditorActions::reparent(ec, {entity}, {parent, {}}, PART);
    if (HierarchyOperations::parentOf(ec.world(), entity) != parent) throw AgentRefusal("it could not be put there");
}

// One call of `edit`.
struct Call {
    EditorCoreContext&              ec;
    std::map<std::string, EntityId> words;  ///< The entities that a change gave a word (Change::as).
};

EntityId entityOf(const Call& call, const EntityWord& given) {
    if (given.word.empty()) return entityNumbered(call.ec.world(), given.number);
    const auto known = call.words.find(given.word);
    if (known == call.words.end()) throw AgentRefusal("no earlier change of this call has '" + given.word + "' as its 'as'");
    if (!call.ec.world().isAlive(known->second)) throw AgentRefusal("'" + given.word + "' was deleted by an earlier change of this call");
    return known->second;
}

// The newest one in the log after that many bytes, or nothing.
std::string errorLoggedPast(std::uintmax_t offset) {
    LogTail log;
    log.open(Log::filePath(), offset);
    while (log.poll()) {}
    for (size_t i = log.size(); i > 0; --i) {
        if (log.level(i - 1) == Log::Level::Error) return std::string(log.line(i - 1).text);
    }
    return {};
}

EntityId subjectOf(const Call& call, const Change& change, EntityId parent) {
    EditorCoreContext& ec = call.ec;
    const int given = change.entity.has_value() + change.make.has_value() + change.copy.has_value();
    if (given != 1) throw AgentRefusal("a change needs one of 'entity', 'make' and 'copy'");
    if (change.entity) return entityOf(call, *change.entity);

    std::error_code ignored;
    const std::uintmax_t logged = std::filesystem::file_size(Log::filePath(), ignored);
    const EntityId made = change.make ? placed(ec, *change.make, parent) : copyOf(ec, entityOf(call, *change.copy));
    if (made) return made;
    const std::string why = errorLoggedPast(logged);
    throw AgentRefusal("it could not be made" + (why.empty() ? "" : ": " + why));
}

BehaviorBase* behaviorOn(EditorCoreContext& ec, EntityId entity, const std::string& type) {
    ScriptComponent* script = ec.frame.scene.tryGet<ScriptComponent>(entity);
    if (!script) return nullptr;
    const auto is = [&type](const std::unique_ptr<BehaviorBase>& one) { return type == one->typeName(); };
    const auto at = std::find_if(script->behaviors.begin(), script->behaviors.end(), is);
    return at != script->behaviors.end() ? at->get() : nullptr;
}

void setBehavior(EditorCoreContext& ec, EntityId entity, const std::string& type, const json& fields) {
    if (!behaviorOn(ec, entity, type)) EditorActions::addBehavior(ec, {entity}, type);
    const EditScope<ScriptComponent> script(ec, entity, PART);
    auto bySlot = [&ec](uint32_t number) { return ec.world().liveAt(number); };
    const EntityResolver entities(bySlot);
    ComponentSerializer::loadBehavior(fields, *behaviorOn(ec, entity, type), {Loader(ec.frame.resources), entities});
}

void removeBehavior(EditorCoreContext& ec, EntityId entity, const std::string& type) {
    const BehaviorBase* behavior = behaviorOn(ec, entity, type);
    if (!behavior) throw AgentRefusal("the entity has no '" + type + "'");
    const auto& all = ec.world().get<ScriptComponent>(entity).behaviors;
    size_t at = 0;
    while (all[at].get() != behavior) ++at;
    EditorActions::replaceBehavior(ec, entity, at, nullptr, PART);
}

[[noreturn]] void refuseOtherMeans(const std::string& name) {
    throw AgentRefusal("'" + name + "' cannot be changed so. 'parent' moves an entity below another, and a behavior goes by its own name.");
}

// An agent names an entity by its number or by a word of this call, and each becomes what a behavior's properties have in its place.
void markEntities(const Call& call, json& given, const json& shape) {
    if (entityNumber(shape)) {
        EntityWord named;
        leafFromJson(given, named);
        const bool isNone = named.word.empty() && named.number == 0;
        given = entityToJson(isNone ? 0 : entityOf(call, named).slot());
    } else if (given.is_array() && shape.is_array() && !shape.empty()) {
        for (json& element : given) markEntities(call, element, shape.front());
    } else if (given.is_object() && shape.is_object()) {
        for (const auto& [key, field] : given.items()) {
            if (shape.contains(key)) markEntities(call, field, shape.at(key));
        }
    }
}

void setPart(const Call& call, EntityId entity, const std::string& name, json fields) {
    SceneTools::refuseUnknownPart(name);
    const AgentComponent* component = agentComponent(name);
    if (component && !component->set) refuseOtherMeans(name);
    const json shape = component ? *SceneSerializer::componentShape(name) : ComponentSerializer::behaviorShape(name);
    markEntities(call, fields, shape);
    refuseUnfit(fields, shape, name);
    if (!component) return setBehavior(call.ec, entity, name, fields);
    // A component's own record has the plain number.
    replaceEntities(fields, [](uint32_t number) { return number; });
    component->set(call.ec, entity, fields, PART);
}

void removePart(EditorCoreContext& ec, EntityId entity, const std::string& name) {
    SceneTools::refuseUnknownPart(name);
    const AgentComponent* component = agentComponent(name);
    if (!component) return removeBehavior(ec, entity, name);
    if (!component->remove) refuseOtherMeans(name);
    if (!component->isOn(ec.world(), entity)) throw AgentRefusal("the entity has no '" + name + "'");
    component->remove(ec, entity, PART);
}

constexpr const char* TRANSFORM = "Transform";

// The line on the entity as it is now.
std::string made(Call& call, const Change& change) {
    EditorCoreContext& ec = call.ec;
    Scene& scene = ec.frame.scene;
    const EntityWord below = change.parent.value_or(EntityWord{});
    const EntityId parent = below.number != 0 || !below.word.empty() ? entityOf(call, below) : EntityId{};
    const EntityId entity = subjectOf(call, change, parent);
    if (change.as) call.words[*change.as] = entity;
    if (change.destroy.value_or(false)) {
        const std::string name = entityName(scene, entity).buf;
        const size_t others    = HierarchyOperations::collectSubtree(scene, entity).size() - 1;
        EditorActions::deleteEntity(scene, ec.state, entity);
        return std::to_string(entity.slot()) + " " + name + " is deleted, with " + std::to_string(others) + " below it\n";
    }
    const Transform* asMade = change.make ? scene.tryGet<Transform>(entity) : nullptr;
    const std::optional<Transform> own = asMade ? std::optional<Transform>(*asMade) : std::nullopt;
    if (change.parent) moveUnder(ec, entity, parent);
    // What is made stands at the origin of its parent, turned and scaled with it.
    if (own) *EditScope<Transform>(ec, entity, PART) = {glm::vec3(0.0f), own->rotation, own->scale};
    if (change.set) {
        const json& parts = *change.set->json;
        // A new scale resizes the collider, so it comes before what the change says of the collider.
        if (parts.contains(TRANSFORM)) setPart(call, entity, TRANSFORM, parts[TRANSFORM]);
        for (const auto& [name, fields] : parts.items()) {
            if (name != TRANSFORM) setPart(call, entity, name, fields);
        }
    }
    for (const std::string& name : change.remove.value_or(std::vector<std::string>{})) removePart(ec, entity, name);

    std::string line = SceneTools::lineOf(scene, ec.frame.resources, entity);
    for (const auto& [component, name] : SceneAssets::missingNamesOf(scene, entity)) {
        line += std::string("  Its ") + component + " names '" + name + "', which the project does not have\n";
    }
    return line;
}

const char* playNote(const EditorCoreContext& ec) {
    return ec.play.isPlaying() ? "The game plays, so this lasts only until the game opens the scene again, or is stopped.\n" : "";
}

template<typename S>
void setSceneValues(EditorCoreContext& ec, const S& live, const json& fields, const char* name) {
    S value = live;
    ReflectJson::loadFields(fields, value, ReflectJson::PlainData{});
    settleRanges(ec, value, live, name);
    EditorActions::setSceneValue(ec, value, PART);
}

json shapeOf(Settings of) {
    switch (of) {
        case Settings::Environment: return ReflectJson::shapeOf<Environment>(ReflectJson::PlainData{});
        case Settings::Physics:     return ReflectJson::shapeOf<PhysicsSettings>(ReflectJson::PlainData{});
        default:                    break;
    }
    json shape = ReflectJson::shapeOf<Project>(ReflectJson::PlainData{});
    shape["actions"] = json::object();
    return shape;
}

json valuesOf(const EditorCoreContext& ec, Settings of) {
    switch (of) {
        case Settings::Environment: return ReflectJson::toJson(ec.world().environment());
        case Settings::Physics:     return ReflectJson::toJson(ec.world().physics());
        default:                    return projectToJson(ec.frame.project);
    }
}

void setValues(EditorCoreContext& ec, Settings of, const json& fields) {
    const char* name = Reflect::enumName(of);
    switch (of) {
        case Settings::Environment: return setSceneValues(ec, ec.world().environment(), fields, name);
        case Settings::Physics:     return setSceneValues(ec, ec.world().physics(), fields, name);
        default:                    break;
    }
    // They are no part of the world that Stop puts back.
    if (ec.play.isPlaying()) throw AgentRefusal("the game plays: stop it before you change the project's settings");
    Project project = ec.frame.project;
    ReflectJson::loadFields(fields, project, ReflectJson::PlainData{});
    json actions = actionsToJson(project.actions);
    actions.merge_patch(fields.value("actions", json::object()));
    project.actions = readableActions(actions);
    // What names no key is not read, and the game would lose the control without a word.
    for (const auto& [action, keys] : actions.items()) {
        const std::vector<InputAction> read = readableActions(json::object({{action, keys}}));
        if (!read.empty() && read.front().bindings.size() == keys.size()) continue;
        throw AgentRefusal("the action '" + action + "' cannot have " + keys.dump() + ". It takes a list of keys and buttons by name, such as [\"Space\", \"Left mouse\"]: see the manual's page 'input'.");
    }
    settleRanges(ec, project, ec.frame.project, name);
    editSettings(ec.frame, ec.state, ec.frame.project, project, PART);
}

} // namespace

std::string edit(AgentCall& call, const EditArguments& given) {
    std::string lines;
    Call own{call.ec, {}};
    asOneStep(call.ec, given.title, [&] {
        for (size_t i = 0; i < given.changes.size(); ++i) {
            try {
                lines += made(own, given.changes[i]);
            } catch (const std::exception& why) {
                throw AgentRefusal("Change " + std::to_string(i + 1) + ": " + why.what() + "\nNothing was changed.");
            }
        }
    });
    return lines + playNote(call.ec);
}

std::string settings(AgentCall& call, const SettingsArguments& given) {
    const std::string name = Reflect::enumName(given.of);
    if (given.set) {
        refuseUnfit(*given.set->json, shapeOf(given.of), name);
        asOneStep(call.ec, "Settings of the " + name, [&] { setValues(call.ec, given.of, *given.set->json); });
    }
    json values = valuesOf(call.ec, given.of);
    tidyNumbers(values, name.c_str());
    return values.dump(-1, ' ', false, json::error_handler_t::replace) + "\n" + (given.set ? playNote(call.ec) : "");
}

std::string undo(AgentCall& call, const UndoArguments& given) {
    letPersonFinish(call.ec);
    const CommandStack& commands = call.ec.state.document.commands;
    std::string lines;
    for (uint32_t left = given.steps.value_or(1); left > 0; --left) {
        const char* own = newestStep(commands);
        if (!own) {
            const char* newest = commands.undoLabel();
            const std::string why = newest ? std::string("The newest step, '") + newest + "', is the person's: ask them.\n" : "There is no step left.\n";
            if (lines.empty()) throw AgentRefusal(why);
            return lines + why;
        }
        lines += std::string("Took back '") + own + "'\n";
        EditorActions::undo(call.ec);
    }
    return lines;
}

const char* newestStep(const CommandStack& commands) {
    const auto* step = dynamic_cast<const AgentStep*>(commands.newest());
    return step ? step->label() : nullptr;
}

namespace {

std::string sceneFile(const SceneArguments& given) {
    if (!given.path) throw AgentRefusal("'path' is missing: the scene's file, such as 'scenes/harbor.json'");
    const std::filesystem::path file = Roots::resolveProjectPath(*given.path);
    if (file.extension() != SCENE_EXTENSION || Roots::below(file, Roots::scenes()).empty()) {
        throw AgentRefusal("'" + *given.path + "' is no scene's file: that is a .json below " + Roots::toProjectRelative(Roots::scenes().string()));
    }
    return file.string();
}

AgentAnswer save(EditorCoreContext& ec, const SceneArguments& given) {
    const Document& document = ec.state.document;
    if (given.path || document.path.empty()) {
        const std::string file = sceneFile(given);
        std::error_code ignored;
        if (file != document.path && std::filesystem::exists(file, ignored)) throw AgentRefusal("'" + *given.path + "' is there already, and is another scene");
        ec.session.saveAs(ec.frame, ec.state, file);
    } else {
        ec.session.save(ec.frame, ec.state);
    }
    if (unsaved(ec.state, ec.frame.project)) throw AgentRefusal("the scene is not saved");
    return {"Saved " + Roots::toProjectRelative(document.path) + "\n"};
}

// Waits until the world is there, or until the person has dropped the change.
AgentAnswer arrival(AgentCall& call, const std::string& file) {
    const EditorState& state = call.ec.state;
    if (state.shell.changes.pending() != WorldChange::None) {
        if (call.isOver()) return {"The editor has not opened it yet. Look with 'project' whether it did, and ask the person when it does not.", true};
        return {{}, false, [file](AgentCall& later) { return arrival(later, file); }};
    }
    if (state.document.path != file) return {"The scene was not opened. Read 'log' with level 'Error': it says why.", true};
    return {"Open: " + (file.empty() ? "a new scene, which 'save' with a 'path' gives a file" : Roots::toProjectRelative(file)) + "\n"};
}

} // namespace

AgentAnswer scene(AgentCall& call, const SceneArguments& given) {
    EditorCoreContext& ec = call.ec;
    letPersonFinish(ec);
    if (ec.play.isPlaying()) throw AgentRefusal("the game plays, and any of this would end it: stop it first, or ask the person when it is theirs");
    if (given.action == SceneAction::Save) return save(ec, given);
    if (unsaved(ec.state, ec.frame.project)) {
        throw AgentRefusal("the open scene has changes that are not saved: 'save' it first, or ask the person what to do with them");
    }
    const bool opens = given.action == SceneAction::Open;
    const std::string file = opens ? sceneFile(given) : std::string();
    std::error_code ignored;
    if (opens && !std::filesystem::exists(file, ignored)) throw AgentRefusal("there is no '" + *given.path + "'; 'project' lists the scenes");
    ec.state.shell.changes.request(opens ? WorldChange::Open : WorldChange::New, file);
    return arrival(call, file);
}

} // namespace Vkm::Engine::EditTools
