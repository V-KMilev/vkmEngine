#include "agent/project_tools.h"

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "actions/prefab_actions.h"
#include "agent/agent_manual.h"
#include "agent/agent_tools.h"
#include "core/clock.h"
#include "core/frame_context.h"
#include "debug/error/engine_error_log.h"
#include "ecs/entity.h"
#include "editor_core_context.h"
#include "editor_state.h"
#include "entity_labels.h"
#include "io/list_files.h"
#include "io/project/roots.h"
#include "io/scene/scene_file.h"
#include "log_tail.h"
#include "search.h"
#include "selection.h"
#include "session/asset/editor_cook.h"
#include "session/play_session.h"
#include "system/script/behavior_registry.h"

namespace Vkm::Engine::ProjectTools {

namespace {

constexpr size_t LOG_NOTES     = 256;  ///< Room in an answer, in bytes, for the words on the lines that are left out.
constexpr size_t MOST_SELECTED = 20;   ///< How many selected entities are named. 'find' tells of the rest by their names or their place.

void addNames(std::string& out, const char* what, const std::vector<std::string>& names) {
    out += what;
    if (names.empty()) out += " none";
    for (size_t i = 0; i < names.size(); ++i) out += (i == 0 ? " " : ", ") + names[i];
    out += '\n';
}

std::vector<std::string> scenesOf() {
    std::vector<std::string> scenes;
    const auto files = listFiles(Roots::scenes(), Walk::Tree);
    if (!files) return scenes;
    for (const std::filesystem::path& file : *files) {
        if (file.extension() == SCENE_EXTENSION) scenes.push_back(Roots::toProjectRelative(file.string()));
    }
    return scenes;
}

// What the person means by "this".
std::string selectionWords(const EditorCoreContext& ec) {
    const Selection& selection = ec.state.document.selection;
    const std::vector<EntityId>& chosen = selection.entities();
    if (chosen.empty()) return selection.world() ? "the World, with the settings of the scene" : "nothing";
    const size_t named = std::min(chosen.size(), MOST_SELECTED);
    std::string words;
    for (size_t i = 0; i < named; ++i) {
        words += (i == 0 ? "" : ", ") + std::to_string(chosen[i].slot()) + " " + entityName(ec.world(), chosen[i]).buf;
    }
    if (named < chosen.size()) words += " and " + std::to_string(chosen.size() - named) + " more";
    return words;
}

std::string gameWords(const EditorCoreContext& ec) {
    if (!ec.play.isPlaying()) return "stopped";
    return ec.frame.clock.isPaused() ? "playing, and paused" : "playing";
}

void addMatching(std::string& out, const char* kind, const std::vector<std::string>& names, const std::string& filter) {
    std::string lines;
    size_t count = 0;
    for (const std::string& name : names) {
        if (!matchesFilter(name, filter)) continue;
        lines += "  " + name + "\n";
        ++count;
    }
    if (count > 0) out += std::string(kind) + ", " + std::to_string(count) + ":\n" + lines;
}

std::string wordsOf(const LogLine& line) {
    std::string words = std::string(line.time) + " " + Reflect::enumName(line.level);
    if (!line.category.empty()) words += " " + std::string(line.category);
    words += ": " + std::string(line.text);
    if (line.repeats > 1) words += " (" + std::to_string(line.repeats) + " times)";
    return words + "\n";
}

} // namespace

std::string project(AgentCall& call, const ProjectArguments&) {
    const EditorCoreContext& ec = call.ec;
    const std::string& scene = ec.state.document.path;
    std::string out = "Project: " + ec.frame.project.name + ", in " + Roots::projectRoot().generic_string() + "\n";
    out += std::string("Engine: ") + VKM_ENGINE_NAME + " " + VKM_ENGINE_VERSION + ", in " + Roots::engineRoot().generic_string() + "\n";
    out += "Open scene: " + (scene.empty() ? std::string("a new one, without a file") : Roots::toProjectRelative(scene));
    out += ", with " + std::to_string(ec.world().entityCount()) + " entities";
    out += unsaved(ec.state, ec.frame.project) ? ", with changes that are not saved\n" : "\n";
    out += "Selected by the person: " + selectionWords(ec) + "\n";
    addNames(out, "Scenes:", scenesOf());
    out += "Game: " + gameWords(ec) + "\n";
    addNames(out, "Behaviors:", BehaviorRegistry::names());
    out += "Log: " + call.log.path().generic_string() + "\n";

    const std::vector<EngineErrorLog::Entry>& errors = ec.frame.errors.entries();
    out += errors.empty() ? "Errors: none\n" : "Errors, the newest last:\n";
    for (const EngineErrorLog::Entry& error : errors) {
        out += "  " + error.time + " " + error.category + ", " + error.source + ": " + error.message;
        if (error.repeatCount > 1) out += " (" + std::to_string(error.repeatCount) + " times)";
        out += '\n';
    }
    return out;
}

std::string manual(const ManualArguments& given) {
    if (!given.search) return AgentManual::read(given.page.value_or("README"), given.section.value_or(""));
    if (given.page || given.section) throw AgentRefusal("a search looks in every page: give 'search' alone");
    return AgentManual::search(*given.search);
}

std::string assets(AgentCall& call, const AssetsArguments& given) {
    const EditorCook& cook   = *call.ec.state.project.cook;
    const std::string filter = given.name.value_or("");
    const auto wanted = [&given](const char* kind) {
        return !given.kind || std::string_view(Reflect::enumName(*given.kind)) == kind;
    };
    std::string out;
    forEachAssetKind([&](auto asset) {
        const AssetType type = ASSET_TYPE<typename decltype(asset)::Type>;
        const char* kind     = Reflect::enumName(type);
        if (wanted(kind)) addMatching(out, kind, cook.namesOf(type), filter);
    });
    const char* prefab = Reflect::enumName(Listed::Prefab);
    if (wanted(prefab)) addMatching(out, prefab, EditorActions::listPrefabs(), filter);
    return out.empty() ? "The project has none.\n" : out;
}

std::string log(AgentCall& call, const LogArguments& given) {
    while (call.log.poll()) {}
    const Log::Level least = given.level.value_or(Log::Level::Info);
    std::vector<std::string> lines;
    size_t length  = 0;
    size_t dropped = 0;
    size_t below   = 0;
    for (size_t i = call.log.size(); i > 0; --i) {
        const LogLine line = call.log.line(i - 1);
        if (line.level < least) {
            ++below;
            continue;
        }
        std::string words = wordsOf(line);
        // The newest lines matter most, so the oldest go once the answer is full.
        if (dropped > 0 || length + words.size() > LONGEST_ANSWER - LOG_NOTES) {
            ++dropped;
            continue;
        }
        length += words.size();
        lines.push_back(std::move(words));
    }
    call.log.clear();

    std::string out;
    if (dropped > 0) out += "(" + std::to_string(dropped) + " older lines are left out; the file of the log has them)\n";
    for (auto line = lines.rbegin(); line != lines.rend(); ++line) out += *line;
    if (lines.empty() && dropped == 0) out += "Nothing new.\n";
    if (below > 0) out += "(" + std::to_string(below) + " less important lines are left out)\n";
    return out;
}

} // namespace Vkm::Engine::ProjectTools
