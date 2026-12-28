// project.json, read and written field by field.

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "base/reflect/reflect.h"
#include "input/input_binding.h"
#include "io/json/json_file.h"
#include "io/project/project.h"

#include "harness/check.h"
#include "harness/game.h"
#include "harness/projects.h"
#include "harness/scratch.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;
using namespace Vkm::Platform;
using nlohmann::json;

namespace {

json fileOf(const std::filesystem::path& root) { return parseJson(readText(root / Project::FILE)); }

std::vector<InputBinding> everyKey() {
    std::vector<InputBinding> keys;
    for (size_t at = 0; at < static_cast<size_t>(Key::Count); ++at) {
        keys.push_back(InputBinding::key(static_cast<Key>(at)));
    }
    return keys;
}

std::vector<InputBinding> everyButton() {
    std::vector<InputBinding> buttons;
    for (size_t at = 0; at < static_cast<size_t>(MouseButton::Count); ++at) {
        buttons.push_back(InputBinding::mouse(static_cast<MouseButton>(at)));
    }
    return buttons;
}

} // namespace

TEST("a project.json that does not parse is refused, and a value that no project may have is said") {
    const std::filesystem::path root = openProject("courtyard");
    const Project defaults;

    CHECK(!loadProject(root));
    CHECK(logText().empty());

    writeText(root / Project::FILE, "{ \"name\": \"Yard\", ");
    CHECK(!loadProject(root));
    CHECK(countInLog("malformed JSON") == 1);

    // A player count and a lag out of range are clamped. The render block is read as written, and checked where it is used (RenderSettings::revertUnrenderable).
    writeText(root / Project::FILE, R"({"name": "", "engineVersion": "0.0.1", "tickRate": "fast", "maxPlayers": 500, "netPort": 30000, "maxLag": 60,
        "render": {"bloom": "yes", "renderScale": 3.0, "msaaSamples": 3, "exposure": 0.5}})");
    const std::optional<Project> mistypedRead = loadProject(root);
    REQUIRE(mistypedRead);
    Project mistyped = *mistypedRead;
    CHECK(mistyped.name == "courtyard");
    CHECK(mistyped.tickRate == defaults.tickRate);
    CHECK(mistyped.maxPlayers == Config::MAX_PLAYERS_PER_GAME);
    CHECK(mistyped.maxLag == Config::MAX_LAG);
    CHECK(mistyped.netPort == 30000);
    CHECK(mistyped.render.bloom == defaults.render.bloom);
    CHECK(mistyped.render.renderScale == 3.0f);
    CHECK(mistyped.render.msaaSamples == 3u);
    CHECK(mistyped.render.exposure == 0.5f);
    CHECK(countInLog("project.json: 'tickRate' holds a value of the wrong type") == 1);
    CHECK(countInLog("project.json: 'render.bloom' holds a value of the wrong type") == 1);
    CHECK(countInLog("seats") == 1);
    CHECK(countInLog("make up for 60 s of lag") == 1);
    CHECK(countInLog("authored against engine 0.0.1") == 1);
    CHECK(!compatibleEngine("0.0.1"));
    CHECK(compatibleEngine(""));

    writeText(root / Project::FILE, json{{"tickRate", 1}, {"maxLag", -1}, {"engineVersion", VKM_ENGINE_VERSION}}.dump());
    const std::optional<Project> slowRead = loadProject(root);
    REQUIRE(slowRead);
    Project slow = *slowRead;
    CHECK(slow.tickRate == Config::MIN_TICK_RATE);
    CHECK(slow.maxLag == 0.0f);
    CHECK(slow.engineVersion == VKM_ENGINE_VERSION);
    CHECK(countInLog("authored against") == 1);
}

TEST("a project is found from its folder, a file in it and a file of the working directory named alone, and from no path at all or one that does not exist it is not") {
    const std::filesystem::path root = openProject();
    writeText(root / Project::FILE, R"({"name": "Yard"})");
    writeText(root / "scenes" / "yard.json", "{}");
    // Inside the project, where an empty path made absolute would find it.
    const std::filesystem::path was = std::filesystem::current_path();
    std::filesystem::current_path(root / "scenes");
    const std::filesystem::path found  = findProjectRoot(root);
    const std::filesystem::path inside = findProjectRoot(root / "scenes" / "yard.json");
    const std::filesystem::path alone  = findProjectRoot("yard.json");
    const std::filesystem::path none   = findProjectRoot({});
    const std::filesystem::path gone   = findProjectRoot(root / "scenes" / "gone");
    std::filesystem::current_path(was);

    CHECK(std::filesystem::equivalent(found, root));
    CHECK(inside == found);
    CHECK(alone == found);
    CHECK(none.empty());
    CHECK(gone.empty());
}

TEST("a project opens without what does not read in its file, and a save leaves what nobody changed as written") {
    const std::filesystem::path root = openProject();
    const json written = parseJson(R"({
        "name": "Keeper", "authorNote": "kept by hand", "tickRate": "fast", "maxPlayers": 500, "netPort": 27750,
        "actions": {"Jump": ["Space", "Spcae"], "Fire": 5, "Duck": [{"bind": "C", "scale": 1}]},
        "choices": [{"name": "Crosshair", "valeu": 2}],
        "fonts": ["assets/fonts/title.ttf", 5],
        "splash": [{"image": "logo/a.png", "seconds": 2, "note": "first"}, {"image": "logo/b.png", "seconds": "long"}, {"image": "logo/c.png"}],
        "loading": {"picture": "loading/square.jpg", "tips": ["Look up"]},
        "render": {"bloom": false, "gtao": "yes", "tonemap": "Cinema", "gradingStrenght": 0.5}})");
    writeText(root / Project::FILE, written.dump(4));
    const std::optional<Project> projectRead = loadProject(root);
    REQUIRE(projectRead);
    CHECK(countInLog("project.json: 'authorNote' is no key that this engine reads") == 1);
    CHECK(countInLog("project.json: 'choices.valeu' is no key that this engine reads") == 1);
    CHECK(countInLog("project.json: 'render.gradingStrenght' is no key that this engine reads") == 1);
    CHECK(countInLog("is no key that this engine reads") == 5);
    CHECK(countInLog("project.json: 'fonts.1' holds a value of the wrong type") == 1);
    CHECK(countInLog("project.json: 'splash.1' holds a value of the wrong type") == 1);
    CHECK(countInLog("holds a value of the wrong type") == 4);
    CHECK(countInLog("project.json: 'render.tonemap' has no choice called 'Cinema'") == 1);
    CHECK(countInLog("Action 'Jump' binds \"Spcae\", which is no key or button; skipped") == 1);
    CHECK(countInLog("Action 'Fire' has no binding that can be read; left out") == 1);
    CHECK(projectRead->name == "Keeper");
    CHECK(projectRead->fonts == std::vector<std::string>{"assets/fonts/title.ttf"});
    CHECK(Reflect::same(projectRead->splash, {{"logo/a.png", 2.0f}, {"logo/c.png", SplashEntry{}.seconds}}));

    REQUIRE(saveProject(root, *projectRead));
    CHECK(fileOf(root) == written);

    // The save reads the file again, and the warnings about it have been given.
    CHECK(countInLog("is no key that this engine reads") == 5);
    CHECK(countInLog("holds a value of the wrong type") == 4);
    CHECK(countInLog("has no choice called") == 1);
    CHECK(countInLog("which is no key or button") == 1);
    CHECK(countInLog("seats") == 1);

    writeText(root / Project::FILE, "{ broken");
    CHECK(!saveProject(root, *projectRead));
    CHECK(readText(root / Project::FILE) == "{ broken");
}

TEST("a project saved changes its file only where the project was changed") {
    const std::filesystem::path root = openProject();
    json written = parseJson(R"({
        "name": "Keeper", "tickRate": "fast", "netPort": 30000,
        "actions": {"Jump": ["Space", "Spcae"], "Fire": 5, "Duck": ["C"], "Wave": ["V"]},
        "fonts": ["assets/fonts/title.ttf", 5],
        "splash": [{"image": "logo/a.png", "note": "first"}],
        "loading": "a picture",
        "render": {"bloom": false, "gtao": "yes", "gradingStrenght": 0.5}})");
    writeText(root / Project::FILE, written.dump(4));
    std::optional<Project> project = loadProject(root);
    REQUIRE(project);
    REQUIRE(project->actions.size() == 3u);

    project->netPort = Project{}.netPort;
    project->fonts.push_back("assets/fonts/body.ttf");
    project->loading         = {"loading/square.jpg", {{"scenes/harbor.json", "loading/harbor.jpg"}}};
    project->render.exposure = 0.5f;
    project->render.bloom    = RenderSettings{}.bloom;
    project->actions         = {{"Duck", {InputBinding::key(Key::X)}}, project->actions[1]};
    REQUIRE(project->actions[1].name == "Jump");
    REQUIRE(saveProject(root, *project));

    written.erase("netPort");
    written["fonts"]           = {"assets/fonts/title.ttf", "assets/fonts/body.ttf"};
    written["loading"]         = parseJson(R"({"picture": "loading/square.jpg", "scenes": [{"scene": "scenes/harbor.json", "picture": "loading/harbor.jpg"}]})");
    written["actions"]["Duck"] = {"X"};
    written["actions"].erase("Wave");
    written["render"].erase("bloom");
    written["render"]["exposure"] = 0.5;
    CHECK(fileOf(root) == written);

    const std::optional<Project> again = loadProject(root);
    REQUIRE(again);
    CHECK(*again == *project);

    // The block goes with its last value.
    project->loading = {};
    REQUIRE(saveProject(root, *project));
    written.erase("loading");
    CHECK(fileOf(root) == written);
}

TEST("a project moved to this engine keeps all else in its file as written, what does not read too, and under a new name all but its playerFolder") {
    const std::filesystem::path root = openProject();
    json written = parseJson(R"({
        "name": "Old Game", "playerFolder": "Older Game", "engineVersion": "0.0.1", "authorNote": "kept by hand", "tickRate": 60, "maxPlayers": 100,
        "fonts": [{"name": "title", "file": "assets/fonts/title.ttf"}],
        "actions": {"Jump": ["Space"], "Fire": 5},
        "render": {"bloom": "often", "gradingStrenght": 0.5}})");
    writeText(root / Project::FILE, written.dump(4));
    REQUIRE(updateProject(root));
    written["engineVersion"] = VKM_ENGINE_VERSION;
    CHECK(fileOf(root) == written);

    REQUIRE(updateProject(root, "New Game"));
    written["name"] = "New Game";
    written.erase("playerFolder");
    CHECK(fileOf(root) == written);

    writeText(root / Project::FILE, "{ broken");
    CHECK(!updateProject(root));
    CHECK(readText(root / Project::FILE) == "{ broken");
}

TEST("project.json keeps every key and button by name, and each scale, through a save and a load") {
    const std::filesystem::path root = openProject();
    Project project;
    project.actions = {
        {"Every/Button", everyButton()},
        {"Every/Key", everyKey()},
        {"Move/Right", {InputBinding::key(Key::D), InputBinding::key(Key::A, -1.0f)}},
        {
            "Zoom",
            {InputBinding::mouse(MouseButton::Middle, 0.5f), InputBinding::key(Key::KeypadSubtract, -0.5f)},
        },
    };
    REQUIRE(saveProject(root, project));

    const nlohmann::json file = parseJson(readText(root / Project::FILE));
    REQUIRE(file["actions"]["Every/Key"].size() == static_cast<size_t>(Key::Count));
    CHECK(file["actions"]["Every/Key"][0] == "Space");
    CHECK(file["actions"]["Every/Key"][static_cast<size_t>(Key::Menu)] == "Menu");
    CHECK(file["actions"]["Every/Button"][1] == "Right mouse");
    CHECK(file["actions"]["Move/Right"] == parseJson(R"(["D", {"bind": "A", "scale": -1.0}])"));
    CHECK(file["actions"]["Zoom"][1] == parseJson(R"({"bind": "Keypad -", "scale": -0.5})"));

    const std::optional<Project> againRead = loadProject(root);
    REQUIRE(againRead);
    CHECK(againRead->actions == project.actions);
    CHECK(countInLog("skipped") == 0);
}
