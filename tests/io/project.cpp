// project.json, read and written field by field.

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "input/input_binding.h"
#include "io/project/project.h"

#include "harness/check.h"
#include "harness/world.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;
using namespace Vkm::Platform;
using nlohmann::json;

namespace {

json fileOf(const std::filesystem::path& root) { return json::parse(readText(root / Project::FILE)); }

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

bool same(const std::vector<InputBinding>& a, const std::vector<InputBinding>& b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        if (a[i].control != b[i].control || a[i].scale != b[i].scale) return false;
    }
    return true;
}

} // namespace

TEST("a missing or malformed project.json reads as no project, saying why, and one naming none takes its folder's name") {
    const std::filesystem::path root = openProject("courtyard");
    const Project defaults;

    CHECK(!loadProject(root));
    CHECK(logText().empty());

    writeText(root / Project::FILE, "{ \"name\": \"Yard\", ");
    CHECK(!loadProject(root));
    CHECK(countInLog("malformed JSON") == 1);

    // A player count and a lag out of range are clamped. The render block is read as written, and checked where it is used (RenderSettings::revertUnrenderable).
    writeText(root / Project::FILE, R"({"name": "", "tickRate": "fast", "maxPlayers": 500, "netPort": 30000, "maxLag": 60,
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

    writeText(root / Project::FILE, R"({"tickRate": 1, "maxLag": -1})");
    const std::optional<Project> slowRead = loadProject(root);
    REQUIRE(slowRead);
    Project slow = *slowRead;
    CHECK(slow.tickRate == Config::MIN_TICK_RATE);
    CHECK(slow.maxLag == 0.0f);
}

TEST("a project is found from its folder, a file in it and a file of the working directory named alone, and from no path at all it is not") {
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
    std::filesystem::current_path(was);

    CHECK(std::filesystem::equivalent(found, root));
    CHECK(inside == found);
    CHECK(alone == found);
    CHECK(none.empty());
}

TEST("a project made with another engine version reads, and says so") {
    const std::filesystem::path root = openProject();
    writeText(root / Project::FILE, R"({"name": "Old Game", "engineVersion": "0.0.1", "tickRate": 30})");
    const std::optional<Project> projectRead = loadProject(root);
    REQUIRE(projectRead);
    Project project = *projectRead;
    CHECK(project.tickRate == 30u);
    CHECK(countInLog("authored against engine 0.0.1") == 1);
    CHECK(!compatibleEngine("0.0.1"));
    CHECK(compatibleEngine(""));

    writeText(
        root / Project::FILE,
        json{{"name", "Old Game"}, {"engineVersion", VKM_ENGINE_VERSION}}.dump()
    );
    CHECK(compatibleEngine(VKM_ENGINE_VERSION));
    const std::optional<Project> againRead = loadProject(root);
    REQUIRE(againRead);
    Project again = *againRead;
    CHECK(again.engineVersion == VKM_ENGINE_VERSION);
    CHECK(countInLog("authored against") == 1);
}

TEST("a list with an entry that does not read is said and read as none, the rest of the file read: nothing that does not read is kept") {
    const std::filesystem::path root = openProject();
    writeText(root / Project::FILE, R"({
        "name": "Lists", "tickRate": 30,
        "fonts": ["assets/fonts/title.ttf", 5],
        "splash": [{"image": "logo/studio.png", "seconds": 2.5}, {"image": "a.png", "seconds": "long"}]})");
    const std::optional<Project> projectRead = loadProject(root);
    REQUIRE(projectRead);
    const Project& project = *projectRead;
    CHECK(project.fonts.empty());
    CHECK(project.splash.empty());
    CHECK(project.name == "Lists");
    CHECK(project.tickRate == 30u);
    CHECK(countInLog("project.json: 'fonts' holds a value of the wrong type") == 1);
    CHECK(countInLog("project.json: 'splash' holds a value of the wrong type") == 1);

    writeText(root / Project::FILE, R"({
        "fonts": ["assets/fonts/title.ttf"],
        "splash": [{"image": "logo/studio.png", "seconds": 2.5}, {"image": "a.png"}]})");
    const std::optional<Project> wholeRead = loadProject(root);
    REQUIRE(wholeRead);
    CHECK(wholeRead->fonts == std::vector<std::string>{"assets/fonts/title.ttf"});
    const std::vector<SplashEntry> splash = {{"logo/studio.png", 2.5f}, {"a.png", SplashEntry{}.seconds}};
    CHECK(wholeRead->splash == splash);
}

TEST("a project opens with the keys it does not describe, saying nothing of them, keeps them as written when saved, and writes each list as it holds it") {
    const std::filesystem::path root = openProject();
    const json written = json::parse(R"({
        "name": "Keeper", "authorNote": "kept by hand",
        "fonts": ["assets/fonts/title.ttf", 5],
        "splash": [{"image": "logo/a.png", "seconds": 2}]})");
    writeText(root / Project::FILE, written.dump(4));
    const std::optional<Project> projectRead = loadProject(root);
    REQUIRE(projectRead);
    CHECK(countInLog("authorNote") == 0);
    Project project = *projectRead;

    REQUIRE(saveProject(root, project));
    json saved = fileOf(root);
    CHECK(!saved.contains("fonts"));
    CHECK(saved["splash"] == written["splash"]);
    CHECK(saved["authorNote"] == "kept by hand");

    project.fonts.push_back("assets/fonts/body.ttf");
    REQUIRE(saveProject(root, project));
    saved = fileOf(root);
    CHECK(saved["fonts"] == json::parse(R"(["assets/fonts/body.ttf"])"));
    const std::optional<Project> againRead = loadProject(root);
    REQUIRE(againRead);
    CHECK(*againRead == project);

    writeText(root / Project::FILE, "{ broken");
    CHECK(!saveProject(root, project));
    CHECK(readText(root / Project::FILE) == "{ broken");
}

TEST("a project saved writes only the fields away from their defaults, its render block's too") {
    const std::filesystem::path root = openProject();
    writeText(root / Project::FILE, R"({"name": "Lean", "tickRate": 30, "render": {"bloom": false}})");
    const std::optional<Project> projectRead = loadProject(root);
    REQUIRE(projectRead);
    Project project = *projectRead;

    project.render.gtao = !RenderSettings{}.gtao;
    REQUIRE(saveProject(root, project));
    json saved = fileOf(root);
    const json chosen = {{"bloom", false}, {"gtao", project.render.gtao}};
    CHECK(saved["render"] == chosen);
    CHECK(saved["tickRate"] == 30);

    project.tickRate = Project{}.tickRate;
    project.render   = RenderSettings{};
    REQUIRE(saveProject(root, project));
    saved = fileOf(root);
    CHECK(!saved.contains("tickRate"));
    CHECK(!saved.contains("render"));
    CHECK(!saved.contains("maxPlayers"));
    CHECK(saved["name"] == "Lean");
    const std::optional<Project> againRead = loadProject(root);
    REQUIRE(againRead);
    Project again = *againRead;
    CHECK(again.tickRate == Project{}.tickRate);
    CHECK(again.render == RenderSettings{});
}

TEST("two projects are one project.json when every field, list and render setting is") {
    Project a;
    a.name          = "Yard";
    a.actions       = {{"Jump", {InputBinding::key(Vkm::Platform::Key::Space)}}};
    a.fonts         = {"assets/fonts/title.ttf"};
    a.splash        = {{"logo/studio.png", 2.0f}};
    Project b = a;
    CHECK(a == b);

    // A field, a render setting, a binding's scale, and an entry of a list.
    b          = a;
    b.tickRate = a.tickRate + 1;
    CHECK(a != b);
    b              = a;
    b.render.bloom = !a.render.bloom;
    CHECK(a != b);
    b                              = a;
    b.actions[0].bindings[0].scale = -1.0f;
    CHECK(a != b);
    b = a;
    b.fonts.push_back("assets/fonts/body.ttf");
    CHECK(a != b);
    b                   = a;
    b.splash[0].seconds = 3.0f;
    CHECK(a != b);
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

    const nlohmann::json file = nlohmann::json::parse(readText(root / Project::FILE));
    REQUIRE(file["actions"]["Every/Key"].size() == static_cast<size_t>(Key::Count));
    CHECK(file["actions"]["Every/Key"][0] == "Space");
    CHECK(file["actions"]["Every/Key"][static_cast<size_t>(Key::Menu)] == "Menu");
    CHECK(file["actions"]["Every/Button"][1] == "Right mouse");
    CHECK(file["actions"]["Move/Right"] == nlohmann::json::parse(R"(["D", {"bind": "A", "scale": -1.0}])"));
    CHECK(file["actions"]["Zoom"][1] == nlohmann::json::parse(R"({"bind": "Keypad -", "scale": -0.5})"));

    const std::optional<Project> againRead = loadProject(root);
    REQUIRE(againRead);
    Project again = *againRead;
    REQUIRE(again.actions.size() == project.actions.size());
    for (size_t i = 0; i < project.actions.size(); ++i) {
        CHECK(again.actions[i].name == project.actions[i].name);
        CHECK(same(again.actions[i].bindings, project.actions[i].bindings));
    }
    CHECK(countInLog("skipped") == 0);
}
