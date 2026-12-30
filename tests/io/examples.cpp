// Everything in the engine's tree has the form that this build writes.

#include <algorithm>
#include <cstdlib>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <set>
#include <sstream>
#include <string>
#include <system_error>
#include <vector>

#include <nlohmann/json.hpp>

#include "base/reflect/reflect.h"
#include "cook/import_settings.h"
#include "debug/error/engine_error_log.h"
#include "ecs/component/scene/name.h"
#include "ecs/component/ui/ui_button.h"
#include "ecs/component/ui/ui_choice.h"
#include "ecs/component/ui/ui_element.h"
#include "ecs/component/ui/ui_hint.h"
#include "ecs/component/ui/ui_setting.h"
#include "ecs/component/ui/ui_slider.h"
#include "ecs/component/ui/ui_tab.h"
#include "ecs/component/ui/ui_text.h"
#include "ecs/component/ui/ui_toggle.h"
#include "ecs/scene.h"
#include "ecs/settings/environment.h"
#include "io/asset/asset_names.h"
#include "io/asset/material_file.h"
#include "io/json/json_file.h"
#include "io/project/project.h"
#include "io/project/roots.h"
#include "io/scene/prefab.h"
#include "io/scene/scene_component_types.h"
#include "io/scene/scene_serializer.h"
#include "resource/resource_manager.h"

#include "vkm_platform/process/child_process.h"

#include "harness/check.h"
#include "harness/projects.h"
#include "harness/scratch.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;
using nlohmann::json;
namespace fs = std::filesystem;

namespace {

std::vector<fs::path> projectRoots() {
    std::vector<fs::path> roots;
    for (const fs::path& parent : {Roots::examples(), Roots::templates(), testProjects()}) {
        const std::vector<fs::path> projects = projectsIn(parent);
        roots.insert(roots.end(), projects.begin(), projects.end());
    }
    std::sort(roots.begin(), roots.end());
    return roots;
}

std::vector<fs::path> jsonUnder(const fs::path& folder) {
    std::vector<fs::path> files;
    std::error_code ec;
    for (const auto& entry : fs::recursive_directory_iterator(folder, ec)) {
        if (entry.path().extension() == ".json") files.push_back(entry.path());
    }
    std::sort(files.begin(), files.end());
    return files;
}

// Finds git on the PATH, because ChildProcess does not search for a bare name.
fs::path gitProgram() {
#if defined(_WIN32)
    constexpr char SEPARATOR = ';';
#else
    constexpr char SEPARATOR = ':';
#endif
    const char* path = std::getenv("PATH");
    std::istringstream folders(path ? path : "");
    for (std::string folder; std::getline(folders, folder, SEPARATOR);) {
        const fs::path git = fs::path(folder) / ("git" VKM_TEST_EXECUTABLE_SUFFIX);
        std::error_code ec;
        if (fs::is_regular_file(git, ec)) return git;
    }
    return {};
}

std::set<fs::path> trackedFiles() {
    // The same list as the docs suite's.
    const std::vector<std::string> args = {
        "-C",
        engineDir().string(),
        "ls-files",
        "--cached",
        "--others",
        "--exclude-standard"
    };
    std::set<fs::path> files;
    const fs::path program = gitProgram();
    Vkm::Platform::ChildProcess git;
    if (program.empty() || !git.start(program, args)) return files;
    WAIT_FOR(!git.running());
    if (git.exitCode() != 0) return files;
    std::istringstream lines(git.answer());
    for (std::string path; std::getline(lines, path);) {
        if (!path.empty() && path.back() == '\r') path.pop_back();
        if (!path.empty()) files.insert((engineDir() / path).lexically_normal());
    }
    return files;
}

std::vector<std::string> unusableControlParts(const Scene& scene) {
    std::vector<std::string> parts;
    const auto expect = [&](bool usable, EntityId control, const char* part) {
        if (!usable) parts.push_back(described(scene, control) + ": " + part);
    };
    const auto noneOrText    = [&](EntityId part) { return !part || scene.has<UIText>(part); };
    const auto noneOrElement = [&](EntityId part) { return !part || scene.has<UIElement>(part); };
    scene.forEach<UIHint>([&](EntityId id, const UIHint& hint) {
        expect(scene.has<UIText>(hint.line), id, "line");
    });
    scene.forEach<UITab>([&](EntityId id, const UITab& tab) {
        expect(scene.has<UIElement>(tab.page), id, "page");
    });
    scene.forEach<UIChoice>([&](EntityId id, const UIChoice& choice) {
        expect(scene.has<UIButton>(choice.back), id, "back");
        expect(scene.has<UIButton>(choice.next), id, "next");
        expect(noneOrText(choice.text), id, "text");
    });
    scene.forEach<UISlider>([&](EntityId id, const UISlider& slider) {
        expect(noneOrElement(slider.fill), id, "fill");
        expect(noneOrElement(slider.knob), id, "knob");
    });
    scene.forEach<UIToggle>([&](EntityId id, const UIToggle& toggle) {
        expect(noneOrElement(toggle.knob), id, "knob");
    });
    scene.forEach<UISetting>([&](EntityId id, const UISetting& setting) {
        expect(noneOrText(setting.readout), id, "readout");
    });
    return parts;
}

// The first touch of such a value in the inspector would jump to the end of its range.
template <typename T>
bool withinRanges(const T& value) {
    T clamped = value;
    Reflect::clampToRanges(clamped);
    return Reflect::same(clamped, value);
}

std::vector<std::string> valuesPastTheirRange(const Scene& scene) {
    std::vector<std::string> values;
    if (!withinRanges(scene.environment())) values.push_back("the environment");
#define VKM_TEST_RANGES(Type, Key) \
    scene.forEach<Type>([&](EntityId id, const Type& component) { \
        if (!withinRanges(component)) values.push_back(described(scene, id) + ": " + Key); \
    });
    VKM_SCENE_VALUE_COMPONENTS(VKM_TEST_RANGES)
#undef VKM_TEST_RANGES
    return values;
}

} // namespace

TEST("every project, scene and prefab of the engine's projects says the same once loaded and saved again") {
    int projects = 0, scenes = 0, prefabs = 0;
    std::vector<std::string> differing;
    std::vector<std::string> unusable;
    std::vector<std::string> pastRange;
    const auto named = [](const fs::path& file) { return file.lexically_relative(engineDir()).generic_string(); };
    const auto lookAtValues = [&](const Scene& scene, const fs::path& file) {
        for (const std::string& part : unusableControlParts(scene)) unusable.push_back(named(file) + ": " + part);
        for (const std::string& value : valuesPastTheirRange(scene)) pastRange.push_back(named(file) + ": " + value);
    };
    for (const fs::path& root : projectRoots()) {
        openTreeProject(root);
        if (const fs::path file = root / Project::FILE; fs::exists(file)) {
            ++projects;
            const std::optional<Project> project = loadProject(root);
            REQUIRE(project);
            const fs::path copy = scratch() / root.filename();
            fs::create_directories(copy);
            fs::copy_file(file, copy / Project::FILE, fs::copy_options::overwrite_existing);
            REQUIRE(saveProject(copy, *project));
            const json said    = parseJson(readText(file));
            const json written = parseJson(readText(copy / Project::FILE));
            for (const char* list : {"fonts", "splash", "loading", "actions", "choices"}) {
                if (written.value(list, json()) != said.value(list, json())) differing.push_back(named(file) + ": " + list);
            }
            if (loadProject(copy) != project) differing.push_back(named(file));
        }
        for (const fs::path& file : jsonUnder(root / Roots::Folder::scenes)) {
            ++scenes;
            Scene scene;
            ResourceManager resources;
            const fs::path echoed = scratch() / "echo.json";
            const bool echoes     = SceneSerializer::load(scene, resources, file.string())
                && SceneSerializer::save(scene, resources, echoed.string());
            if (!echoes || parseJson(readText(echoed)) != parseJson(readText(file))) differing.push_back(named(file));
            lookAtValues(scene, file);
        }
        for (const fs::path& file : jsonUnder(root / Roots::Folder::prefabs)) {
            ++prefabs;
            Scene scene;
            ResourceManager resources;
            const std::string relative = file.lexically_relative(root).generic_string();
            const EntityId built = Prefab::instantiate(scene, resources, relative);
            const fs::path echoed = scratch() / "echo_prefab.json";
            const bool echoes = built && Prefab::save(scene, built, echoed.string(), resources);
            json said    = parseJson(readText(file));
            json written = echoes ? parseJson(readText(echoed)) : json();
            // The next uid comes from the file that is written over, and this one is new.
            said.erase("nextUid");
            written.erase("nextUid");
            if (!echoes || written != said) differing.push_back(named(file));
            lookAtValues(scene, file);
        }
    }
    std::printf("%d projects, %d scenes, %d prefabs\n", projects, scenes, prefabs);
    for (const std::string& one : differing) std::printf("  differs: %s\n", one.c_str());
    for (const std::string& one : unusable) std::printf("  cannot be used: %s\n", one.c_str());
    for (const std::string& one : pastRange) std::printf("  past its range: %s\n", one.c_str());
    CHECK(projects > 0);
    CHECK(scenes > 0);
    CHECK(differing.empty());
    CHECK(unusable.empty());
    CHECK(pastRange.empty());
    for (const char* fault : {"schema drift", "skipped", "wrong type", "is no key that this engine reads"}) CHECK(countInLog(fault) == 0);
}

TEST("every material and settings file of the engine's projects reads with no key this build drops, and names files the project has") {
    const std::set<fs::path> tracked = trackedFiles();
    if (tracked.empty()) skip("git cannot list the tree, so what ships is not known");
    int materials = 0, settings = 0;
    std::vector<std::string> faults;
    size_t refusedSettings = 0;
    for (const fs::path& root : projectRoots()) {
        openTreeProject(root);
        std::error_code ec;
        for (const auto& entry : fs::recursive_directory_iterator(root / Roots::Folder::assets, ec)) {
            const fs::path file = entry.path().lexically_normal();
            // A person's own art, in a folder that git ignores, is not shipped.
            if (!entry.is_regular_file() || !tracked.count(file)) continue;
            const std::string named = file.lexically_relative(root).generic_string();

            // The read warns of every key it drops.
            if (file.extension() == MATERIAL_EXTENSION) {
                ++materials;
                json document;
                CHECK(readMaterialFile(file, document));
                try {
                    ResourceManager resources;
                    materialFromJson(document, named, {}, resources);
                    for (const auto& [map, use] : materialMaps(document)) {
                        if (map.empty() || fs::exists(root / AssetName::fileOf(map))) continue;
                        faults.push_back(named + " names " + map);
                    }
                } catch (const std::exception& e) {
                    faults.push_back(named + " does not read: " + e.what());
                }
            }
            if (file.extension() == IMPORT_EXTENSION) {
                ++settings;
                fs::path of = file;
                of.replace_extension();
                if (!fs::exists(of)) faults.push_back(named + " is beside no file");
                // The materials above name maps that this graph has not loaded, which was reported.
                drainErrorReports();
                ImportSettings::of(of);
                refusedSettings += drainErrorReports().size();
            }
        }
    }
    for (const std::string& one : faults) std::printf("  %s\n", one.c_str());
    std::printf("%d materials, %d settings files\n", materials, settings);
    CHECK(materials > 0);
    CHECK(settings > 0);
    CHECK(faults.empty());
    CHECK(countInLog("schema drift") == 0);
    CHECK(refusedSettings == 0u);
}
