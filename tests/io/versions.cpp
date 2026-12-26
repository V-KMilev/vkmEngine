// What a scene or prefab file needs in order to load. Anything else is refused whole.

#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <filesystem>
#include <iterator>
#include <string>

#include <nlohmann/json.hpp>

#include "base/math/random.h"
#include "ecs/component/light/light.h"
#include "ecs/component/physics/joint.h"
#include "ecs/component/scene/name.h"
#include "ecs/component/scene/transform.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/scene.h"
#include "io/json/json_file.h"
#include "io/project/roots.h"
#include "io/scene/prefab.h"
#include "io/scene/scene_load.h"
#include "io/scene/scene_serializer.h"
#include "resource/resource_manager.h"

#include "harness/check.h"
#include "harness/projects.h"
#include "harness/scratch.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;
using nlohmann::json;

namespace {

int newestScene() {
    Scene empty;
    ResourceManager resources;
    return parseJson(SceneSerializer::saveToString(empty, resources))["version"].get<int>();
}

int newestPrefab(ResourceManager& resources) {
    Scene scene;
    const EntityId root = scene.createEntity();
    scene.add(root, Transform{});
    REQUIRE(Prefab::save(scene, root, "prefabs/probe.json", resources));
    return parseJson(readText(Roots::resolveProjectPath("prefabs/probe.json")))["version"].get<int>();
}

} // namespace

TEST("a scene or prefab of every older version loads, and one of a newer version or of none is refused") {
    openProject();
    ResourceManager resources;
    const int scenes  = newestScene();
    const int prefabs = newestPrefab(resources);
    REQUIRE(scenes >= 1);
    REQUIRE(prefabs >= 1);

    const json unsound[] = {json(), json(0), json(-1), json("2"), json(2.5), json(1e300)};
    int at = 0;
    const auto refused = [&](const json& version, bool newer) {
        ++at;
        json scene  = {{"entities", json::array()}};
        json prefab = {{"entities", json::array({{{"uid", 0}, {"components", json::object()}}})}};
        if (newer) {
            scene["version"]  = scenes + 1;
            prefab["version"] = prefabs + 1;
        } else if (!version.is_null()) {
            scene["version"] = prefab["version"] = version;
        }

        const std::string sceneFile  = "scenes/refused_" + std::to_string(at) + ".json";
        const std::string prefabFile = "prefabs/refused_" + std::to_string(at) + ".json";
        writeText(Roots::resolveProjectPath(sceneFile), scene.dump());
        writeText(Roots::resolveProjectPath(prefabFile), prefab.dump());
        Scene live;
        CHECK(!SceneSerializer::load(live, resources, Roots::resolveProjectPath(sceneFile).string()));
        CHECK(!Prefab::instantiate(live, resources, prefabFile));
        CHECK(countInLog("refused_" + std::to_string(at) + ".json") == 2);
        CHECK(live.entityCount() == 0u);
    };
    for (const json& version : unsound) refused(version, false);
    refused(json(), true);

    for (int version = 1; version <= std::max(scenes, prefabs); ++version) {
        std::printf("  version %d\n", version);
        Scene live;
        if (version <= scenes) {
            const json doc = {{"version", version}, {"entities", json::array({{{"id", 3}}})}};
            CHECK(SceneSerializer::loadFromString(doc.dump(), live, resources));
            CHECK(live.liveAt(3));
        }
        if (version <= prefabs) {
            const std::string file = "prefabs/v" + std::to_string(version) + ".json";
            json doc = {{"version", version}, {"entities", json::array(
                {{{"uid", 0}, {"components", json::object()}}}
            )}};
            writeText(Roots::resolveProjectPath(file), doc.dump());
            CHECK(Prefab::instantiate(live, resources, file));

            // Before version 4 the parents were counted from 0, so a file with children is refused for its version.
            const bool counted = version >= 4;
            const std::string family = "family" + std::to_string(version) + ".json";
            doc["entities"].push_back({{"uid", 1}, {"parent", counted ? 1 : 0}, {"components", json::object()}});
            writeText(Roots::prefabs() / family, doc.dump());
            Scene placed;
            CHECK(static_cast<bool>(Prefab::instantiate(placed, resources, "prefabs/" + family)) == counted);
            CHECK(placed.entityCount() == (counted ? 2u : 0u));
            CHECK(countInLog(family + "' is version") == (counted ? 0 : 1));
        }
    }
}

TEST("a damaged scene or prefab file is refused or loads whole, and a refused one leaves the live scene be") {
    openProject();
    ResourceManager resources;

    // Components, a parent, a joint and an instance.
    Scene source;
    const EntityId root = source.createEntity();
    source.add(root, Transform{});
    Light light;
    light.intensity = 3.0f;
    source.add(root, light);
    const EntityId child = source.createEntity();
    source.add(child, Transform{});
    Joint joint;
    joint.connected = root;
    source.add(child, joint);
    Vkm::Engine::HierarchyOperations::setParent(source, child, root);
    // Saving the root as a prefab makes the root an instance of it.
    REQUIRE(Prefab::save(source, root, "prefabs/whole.json", resources));
    const std::string sceneText  = SceneSerializer::saveToString(source, resources);
    const std::string prefabText = readText(Roots::resolveProjectPath("prefabs/whole.json"));

    Scene live;
    const EntityId mark = live.createEntity();
    live.add(mark, Light{});
    const std::string before = SceneSerializer::saveToString(live, resources);

    // A scene that loaded whole can be saved and loaded again to the same text.
    const auto isWhole = [&](const Scene& taken) {
        const std::string text = SceneSerializer::saveToString(taken, resources);
        Scene again;
        return SceneSerializer::loadFromString(text, again, resources)
            && SceneSerializer::saveToString(again, resources) == text;
    };

    Math::Rng rng(2026u);
    const char junk[] = "{}[]\",:0-9e.\0 tfn";
    int loaded = 0, refused = 0, built = 0, unbuilt = 0;
    for (int round = 0; round < 400; ++round) {
        // Cuts the file short, or changes up to four bytes.
        std::string damaged = round % 2 == 0 ? sceneText : prefabText;
        if (round % 4 < 2) {
            damaged.resize(rng.nextInt(0, static_cast<int>(damaged.size()) - 1));
        } else {
            for (int hits = rng.nextInt(1, 4); hits > 0; --hits) {
                damaged[rng.nextInt(
                    0,
                    static_cast<int>(damaged.size()) - 1
                )] = junk[rng.nextInt(0, sizeof(junk) - 2)];
            }
        }
        bool took = false;
        if (round % 2 == 0) {
            took = SceneSerializer::loadFromString(damaged, live, resources);
            ++(took ? loaded : refused);
        } else {
            const std::string file = "prefabs/damaged_" + std::to_string(round) + ".json";
            writeText(Roots::resolveProjectPath(file), damaged);
            took = static_cast<bool>(Prefab::instantiate(live, resources, file));
            ++(took ? built : unbuilt);
        }
        if (took) {
            CHECK(isWhole(live));
            // The next round starts from the marked scene again.
            REQUIRE(SceneSerializer::loadFromString(before, live, resources));
        } else {
            CHECK(SceneSerializer::saveToString(live, resources) == before);
        }
    }
    CHECK(loaded > 0);
    CHECK(refused > 0);
    CHECK(built > 0);
    CHECK(unbuilt > 0);
    // It parses, and fails only on the last entity.
    json late = parseJson(sceneText);
    late["entities"].back()["components"]["Light"] = {{"intensity", "bright"}};
    CHECK(!SceneSerializer::loadFromString(late.dump(), live, resources));
    CHECK(SceneSerializer::saveToString(live, resources) == before);
    // The same from a file, and a file that is not there.
    const std::filesystem::path file = scratch() / "broken.json";
    writeText(file, late.dump());
    CHECK(!SceneSerializer::load(live, resources, file.string()));
    CHECK(!SceneSerializer::load(live, resources, (scratch() / "absent.json").string()));
    CHECK(SceneSerializer::saveToString(live, resources) == before);
    std::printf(
        "damaged scenes: %d loaded, %d refused; damaged prefabs built: %d of 200\n",
        loaded,
        refused,
        built
    );
}

TEST("what a file says that no scene can hold is said, and a scene loads without it while a prefab is refused") {
    openProject();
    ResourceManager resources;
    writeText(Roots::resolveProjectPath("prefabs/lamp.json"), R"({"version": 4, "entities": [
        {"components": {}}, {"uid": 1, "parent": 1, "components": {"Light": {}}}]})");
    // 62 bytes of 'a', then a character of two bytes, which a plain cut at the 63 bytes that a Name holds would split.
    const std::string longest = std::string(62, 'a');
    // Ids above what a file may claim, repeated ids, a parent that is not there, a prefab by no name, slots that no entity of an instance can take, and a name that is too long.
    writeText(Roots::resolveProjectPath("scenes/odd.json"), R"({"version": 4, "entities": [
        {"id": 4000000000, "components": {"Light": {}}},
        {"id": 0, "components": {"Light": {}}},
        {"id": 5, "components": {"Hierarchy": {"parent": 8}}},
        {"id": 5, "components": {"Light": {}}},
        {"id": 6, "components": {"Hierarchy": {"parent": 99}, "Joint": {"connected": 77}}},
        {"id": 8, "components": {"Hierarchy": {"parent": 5}}},
        {"id": 9, "prefab": ""},
        {"id": 10, "prefab": "prefabs/lamp.json", "slots": {"1": 6, "head": 3}},
        {"id": 11, "components": {"Name": {"value": ")" + longest + "\xC3\xA9" + R"(z"}}}]})");
    Scene strange;
    SceneLoad load("scenes/odd.json", resources);
    REQUIRE(load.finish(strange));
    CHECK(strange.entityCount() == 7u);
    CHECK(strange.liveAt(5));
    CHECK(strange.liveAt(6));
    CHECK(!strange.get<Joint>(strange.liveAt(6)).connected);
    CHECK(countInLog("id 0 is the reserved slot") == 1);
    CHECK(countInLog("already taken") == 1);
    CHECK(countInLog("slot 77") == 1);
    CHECK(countInLog("Parent slot 99") == 1);
    // Two entities that name each other as parent. The second link is refused.
    CHECK(countInLog("cycle") == 1);
    // Nothing of a prefab is built on the nameless one, which would give it a Transform.
    REQUIRE(strange.liveAt(9));
    CHECK(!strange.has<Transform>(strange.liveAt(9)));
    CHECK(std::string(strange.get<Name>(strange.liveAt(11)).value) == longest);
    CHECK(countInLog("cut to") == 1);
    // The lamp's light is built in another slot.
    EntityId bulb;
    HierarchyOperations::forEachChild(strange, strange.liveAt(10), [&](EntityId child) { bulb = child; });
    REQUIRE(bulb);
    CHECK(strange.has<Light>(bulb));
    CHECK(countInLog("2 prefab instance slot(s)") == 1);

    // A number that cannot be a uid, then no parent, the entry itself, and one past the end of the file.
    const char* const entries[][2] = {
        {R"({"uid": 1e300, "parent": 1, "components": {}})", "carries no uid"},
        {R"({"uid": 1, "parent": 0, "components": {}})", "does not name an earlier entry as its parent"},
        {R"({"uid": 1, "parent": 2, "components": {}})", "does not name an earlier entry as its parent"},
        {R"({"uid": 1, "parent": 3, "components": {}})", "does not name an earlier entry as its parent"},
    };
    for (size_t i = 0; i < std::size(entries); ++i) {
        const std::string name = "refused_" + std::to_string(i) + ".json";
        writeText(Roots::prefabs() / name, R"({"version": 4, "entities": [{"components": {}}, )" + std::string(entries[i][0]) + "]}");
        Scene into;
        CHECK(!Prefab::instantiate(into, resources, "prefabs/" + name));
        CHECK(into.entityCount() == 0u);
        CHECK(countInLog(name + "' entry 1 " + entries[i][1]) == 1);
    }
}
