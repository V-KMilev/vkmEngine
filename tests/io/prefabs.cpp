// A prefab is a subtree written once and built in many places.

#include <string>

#include <glm/glm.hpp>
#include <nlohmann/json.hpp>

#include "ecs/component/effect/particle_emitter.h"
#include "ecs/component/light/light.h"
#include "ecs/component/physics/joint.h"
#include "ecs/component/prefab/prefab_entity.h"
#include "ecs/component/prefab/prefab_instance.h"
#include "ecs/component/render/camera.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/prefab_instances.h"
#include "ecs/scene.h"
#include "io/json/json_file.h"
#include "io/project/roots.h"
#include "io/scene/scene_fingerprint.h"
#include "io/scene/prefab.h"
#include "io/scene/scene_serializer.h"
#include "io/scene/scene_names.h"
#include "resource/resource_manager.h"
#include "system/script/behavior.h"
#include "system/script/behaviors.h"

#include "harness/check.h"
#include "harness/projects.h"
#include "harness/scratch.h"

namespace PrefabFields {

class Lever : public Vkm::Engine::Behavior<Lever> {
    public:
        Vkm::Engine::EntityId opens;
        float                 seconds = 1.0f;
};

} // namespace PrefabFields

VKM_BEHAVIOR(::PrefabFields::Lever)
    VKM_F(opens)
    VKM_F(seconds)
VKM_REFLECT_END()

using namespace Vkm::Engine;
using namespace Vkm::Test;
using nlohmann::json;
namespace Ops = Vkm::Engine::HierarchyOperations;

namespace {

constexpr const char* LAMP = "prefabs/lamp.json";

void writeLamp(ResourceManager& resources, float bulb = 4.0f) {
    Scene authoring;
    const EntityId post = authoring.createEntity();
    authoring.add(post, Transform{});
    Light base;
    base.intensity = 2.0f;
    authoring.add(post, base);
    const EntityId top = authoring.createEntity();
    Transform up;
    up.position = {0.0f, 3.0f, 0.0f};
    authoring.add(top, up);
    Light light;
    light.intensity = bulb;
    authoring.add(top, light);
    for (int each = 0; each < 2; ++each) addBehavior<PrefabFields::Lever>(authoring, top).opens = post;
    Ops::setParent(authoring, top, post);
    REQUIRE(Prefab::save(authoring, post, LAMP, resources));
}

Transform placedAt(const glm::vec3& position) {
    Transform t;
    t.position = position;
    return t;
}

EntityId childOf(const Scene& scene, EntityId root) {
    EntityId found;
    Ops::forEachChild(scene, root, [&](EntityId child) { found = child; });
    return found;
}

const PrefabFields::Lever& leverOf(const Scene& scene, EntityId lamp, size_t index) {
    const ScriptComponent* script = scene.tryGet<ScriptComponent>(childOf(scene, lamp));
    REQUIRE(script);
    REQUIRE(script->behaviors.size() == 2u);
    return static_cast<const PrefabFields::Lever&>(*script->behaviors[index]);
}

} // namespace

TEST("a prefab builds its subtree where it is placed, and a scene keeps each instance as a reference") {
    openProject();
    ResourceManager resources;
    writeLamp(resources);

    Scene scene;
    const EntityId west = Prefab::instantiate(scene, resources, LAMP, placedAt({-5.0f, 0.0f, 0.0f}));
    const EntityId east = Prefab::instantiate(scene, resources, LAMP, placedAt({5.0f, 0.0f, 0.0f}));
    REQUIRE(west);
    REQUIRE(east);
    CHECK(scene.entityCount() == 4u);
    CHECK(scene.get<Transform>(east).position == glm::vec3(5.0f, 0.0f, 0.0f));
    CHECK(scene.get<Light>(childOf(scene, east)).intensity == 4.0f);
    CHECK(scene.get<PrefabInstance>(east).source == LAMP);

    // An instance is saved as its file and its pose.
    json doc = parseJson(SceneSerializer::saveToString(scene, resources));
    CHECK(doc["entities"].size() == 2u);
    for (json entry : doc["entities"]) {
        CHECK(entry["prefab"] == LAMP);
        CHECK(!entry["components"].contains("Light"));
    }

    writeLamp(resources, 9.0f);
    Scene loaded;
    REQUIRE(SceneSerializer::loadFromString(doc.dump(), loaded, resources));
    CHECK(loaded.entityCount() == 4u);
    CHECK(loaded.get<Light>(childOf(loaded, west)).intensity == 9.0f);
    CHECK(loaded.get<Light>(childOf(loaded, east)).intensity == 9.0f);
    CHECK(loaded.get<Transform>(west).position == glm::vec3(-5.0f, 0.0f, 0.0f));

    std::filesystem::remove(Roots::resolveProjectPath(LAMP));
    Scene orphaned;
    REQUIRE(SceneSerializer::loadFromString(doc.dump(), orphaned, resources));
    CHECK(orphaned.entityCount() == 4u);
    CHECK(!orphaned.has<Light>(childOf(orphaned, west)));
    json kept = parseJson(SceneSerializer::saveToString(orphaned, resources));
    REQUIRE(kept["entities"].size() == 2u);
    for (size_t i = 0; i < 2; ++i) {
        CHECK(kept["entities"][i]["prefab"] == doc["entities"][i]["prefab"]);
        CHECK(kept["entities"][i]["components"]["Transform"] == doc["entities"][i]["components"]["Transform"]);
    }
}

TEST("a reference into an instance survives a save and a load, also while the prefab's file is away") {
    openProject();
    ResourceManager resources;
    writeLamp(resources);
    Scene scene;
    // Frees a slot, so the second instance does not have the slots that a load would give it.
    const EntityId spare = scene.createEntity();
    REQUIRE(Prefab::instantiate(scene, resources, LAMP, placedAt({-5.0f, 0.0f, 0.0f})));
    scene.destroyEntity(spare);
    const EntityId east  = Prefab::instantiate(scene, resources, LAMP, placedAt({5.0f, 0.0f, 0.0f}));
    const EntityId hinge = scene.createEntity();
    scene.add(hinge, Transform{});
    Joint joint;
    joint.connected = childOf(scene, east);
    scene.add(hinge, joint);
    const std::string saved = (scratch() / "saved.json").string();
    REQUIRE(SceneSerializer::save(scene, resources, saved));

    const auto hangsOnTheBulb = [&](const std::string& path) {
        Scene loaded;
        ResourceManager again;
        REQUIRE(SceneSerializer::load(loaded, again, path));
        const EntityId bulb = childOf(loaded, loaded.liveAt(east.slot()));
        REQUIRE(bulb);
        CHECK(loaded.has<Light>(bulb));
        return loaded.get<Joint>(loaded.liveAt(hinge.slot())).connected == bulb;
    };
    CHECK(hangsOnTheBulb(saved));
    CHECK(countInLog("does not hold") == 0);

    const std::string savedWithout = (scratch() / "saved_without.json").string();
    const std::string file         = Roots::resolveProjectPath(LAMP).string();
    std::filesystem::rename(file, file + ".away");
    {
        Scene orphaned;
        ResourceManager none;
        REQUIRE(SceneSerializer::load(orphaned, none, saved));
        REQUIRE(SceneSerializer::save(orphaned, none, savedWithout));
    }
    std::filesystem::rename(file + ".away", file);
    CHECK(hangsOnTheBulb(savedWithout));
}

TEST("an override changes one instance alone, and survives a save and a load") {
    openProject();
    ResourceManager resources;
    writeLamp(resources);
    // As a file from before some of the fields were there.
    json file = parseJson(readText(Roots::resolveProjectPath(LAMP)));
    json& components = file["entities"][1]["components"];
    components["Light"].erase("shadows");
    components["Light"].erase("flicker");
    components["ParticleEmitter"] = {{"speed", {{"min", 2.0f}}}, {"size", {{"min", 0.5f}, {"max", 0.5f}}}};
    writeText(Roots::resolveProjectPath(LAMP), file.dump());

    Scene scene;
    const EntityId changed = Prefab::instantiate(scene, resources, LAMP, placedAt({0, 0, 0}));
    const EntityId plain   = Prefab::instantiate(scene, resources, LAMP, placedAt({9, 0, 0}));
    REQUIRE(changed);
    const uint32_t bulb = scene.get<PrefabEntity>(childOf(scene, changed)).uid;
    scene.get<PrefabInstance>(changed).overrides = {
        {bulb, "Light", "intensity", {"6.5"}},
        {bulb, "Light", "shadows", {"\"Baked\""}},
        {bulb, "Light", "flicker", {"\"deep\""}},
        {bulb, "ParticleEmitter", "speed", {R"({"min": 3.0, "max": 5.0})"}},
        {bulb, "ParticleEmitter", "size", {R"({"max": 2.0})"}},
        {bulb, "Script", "Lever.seconds", {"2.5"}},
        {bulb, "Script", "Lever#2.seconds", {"4.0"}},
    };

    const std::string saved = SceneSerializer::saveToString(scene, resources);
    Scene loaded;
    REQUIRE(SceneSerializer::loadFromString(saved, loaded, resources));
    const EntityId top = childOf(loaded, changed);
    CHECK(loaded.get<Light>(top).intensity == 6.5f);
    CHECK(loaded.get<Light>(top).shadows == LightShadows::Baked);
    CHECK(loaded.get<ParticleEmitter>(top).speed.max == 5.0f);
    CHECK(loaded.get<ParticleEmitter>(top).size.max == 2.0f);
    CHECK(loaded.get<Light>(changed).intensity == 2.0f);
    CHECK(loaded.get<Light>(childOf(loaded, plain)).intensity == 4.0f);
    CHECK(leverOf(loaded, changed, 0).seconds == 2.5f);
    CHECK(leverOf(loaded, changed, 1).seconds == 4.0f);
    for (size_t each = 0; each < 2; ++each) CHECK(leverOf(loaded, plain, each).seconds == 1.0f);
    CHECK(SceneSerializer::saveToString(loaded, resources) == saved);
    // A text for a number, which the loader would throw at.
    CHECK(loaded.get<Light>(top).flicker == 0.0f);
    CHECK(countInLog("the field cannot hold this value") == 1);
    CHECK(countInLog("not applied") == 1);
}

TEST("a behavior in an instance names its own parts, or what its override names, and no entity that took the slot of a deleted one") {
    openProject();
    ResourceManager resources;
    writeLamp(resources);
    Scene scene;
    const EntityId west = Prefab::instantiate(scene, resources, LAMP, placedAt({-5, 0, 0}));
    const EntityId east = Prefab::instantiate(scene, resources, LAMP, placedAt({5, 0, 0}));
    const EntityId door = scene.createEntity();
    scene.add(door, Transform{});
    CHECK(leverOf(scene, east, 0).opens == east);
    const uint32_t bulb = scene.get<PrefabEntity>(childOf(scene, west)).uid;
    const char* link    = R"({"entity":1})";
    scene.get<PrefabInstance>(west).overrides = {
        {bulb, "Script", "Lever.opens", {link, {door}}},
        {bulb, "Script", "Lever#2.opens", {link, {childOf(scene, east)}}},
    };

    const std::string saved = SceneSerializer::saveToString(scene, resources);
    const json overrides    = parseJson(saved)["entities"][0]["overrides"];
    CHECK(overrides[std::to_string(bulb)]["Script"]["Lever.opens"]["entity"] == door.slot());
    Scene loaded;
    REQUIRE(SceneSerializer::loadFromString(saved, loaded, resources));
    CHECK(leverOf(loaded, west, 0).opens == loaded.liveAt(door.slot()));
    CHECK(leverOf(loaded, west, 1).opens == childOf(loaded, east));
    CHECK(leverOf(loaded, east, 0).opens == east);
    CHECK(SceneSerializer::saveToString(loaded, resources) == saved);

    scene.destroyEntity(door);
    REQUIRE(scene.createEntity().slot() == door.slot());
    Scene without;
    REQUIRE(SceneSerializer::loadFromString(SceneSerializer::saveToString(scene, resources), without, resources));
    CHECK(!leverOf(without, west, 0).opens);

    // A place that the prefab does not have.
    json file = parseJson(readText(Roots::resolveProjectPath(LAMP)));
    file["entities"][1]["components"]["Script"]["behaviors"][0]["properties"]["opens"]["entity"] = 9;
    writeText(Roots::resolveProjectPath(LAMP), file.dump());
    CHECK(!leverOf(scene, Prefab::instantiate(scene, resources, LAMP, placedAt({0, 0, 0})), 0).opens);
    CHECK(countInLog("names entity 9, which it does not hold") == 1);
}

TEST("a behavior whose type is not built names its own parts too, in the text that it is held as") {
    openProject();
    ResourceManager resources;
    writeLamp(resources);
    std::string file  = readText(Roots::resolveProjectPath(LAMP));
    const size_t type = file.find("\"Lever\"");
    REQUIRE(type != std::string::npos);
    writeText(Roots::resolveProjectPath(LAMP), file.replace(type, 7, "\"Unbuilt\""));

    Scene scene;
    scene.createEntity();
    const EntityId lamp = Prefab::instantiate(scene, resources, LAMP, placedAt({0, 0, 0}));
    const auto heldBy = [](const Scene& in, EntityId root) {
        const ScriptComponent& script = in.get<ScriptComponent>(childOf(in, root));
        REQUIRE(script.unknown.size() == 1u);
        return script.unknown[0].properties;
    };
    CHECK(heldBy(scene, lamp).entities == std::vector<EntityId>{lamp});

    const uint32_t bulb = scene.get<PrefabEntity>(childOf(scene, lamp)).uid;
    scene.get<PrefabInstance>(lamp).overrides = {{bulb, "Script", "Unbuilt.seconds", {"2.5"}}};
    const std::string saved = SceneSerializer::saveToString(scene, resources);
    Scene loaded;
    REQUIRE(SceneSerializer::loadFromString(saved, loaded, resources));
    CHECK(parseJson(heldBy(loaded, lamp).text)["seconds"] == 2.5f);
    CHECK(SceneSerializer::saveToString(loaded, resources) == saved);
}

TEST("what is added to an instance is saved with the scene and hangs on its part, or on the root once the prefab has lost the part") {
    openProject();
    ResourceManager resources;
    writeLamp(resources);
    Scene scene;
    REQUIRE(Prefab::instantiate(scene, resources, LAMP, placedAt({-5, 0, 0})));
    const EntityId east = Prefab::instantiate(scene, resources, LAMP, placedAt({5, 0, 0}));
    const EntityId sign = scene.createEntity();
    scene.add(sign, placedAt({0, 1, 0}));
    Ops::setParent(scene, sign, childOf(scene, east));
    const std::string saved = SceneSerializer::saveToString(scene, resources);

    const std::filesystem::path file = Roots::resolveProjectPath(LAMP);
    const std::string whole = readText(file);
    // As it is, and while it is away.
    for (const bool there : {true, false}) {
        if (!there) std::filesystem::remove(file);
        Scene loaded;
        REQUIRE(SceneSerializer::loadFromString(saved, loaded, resources));
        CHECK(loaded.entityCount() == 5u);
        CHECK(Ops::parentOf(loaded, sign) == childOf(loaded, east));
        CHECK(loaded.get<Transform>(sign).position.y == 1.0f);
        CHECK(SceneSerializer::saveToString(loaded, resources) == saved);
    }

    json lost = parseJson(whole);
    lost["entities"].erase(1);
    writeText(file, lost.dump());
    Scene loaded;
    REQUIRE(SceneSerializer::loadFromString(saved, loaded, resources));
    CHECK(loaded.entityCount() == 3u);
    CHECK(Ops::parentOf(loaded, sign) == east);
    const char* moved = "hung on a part that 'prefabs/lamp.json' no longer has";
    CHECK(countInLog(moved) == 1);

    // In the open scene the lost part was at a height of 3, and the sign stays where it stood.
    const json copied = Prefab::writeEntities(scene, {east, sign}, resources);
    REQUIRE(Prefab::refresh(scene, resources, east));
    CHECK(Ops::parentOf(scene, sign) == east);
    CHECK(glm::distance(scene.get<Transform>(sign).position, glm::vec3(0, 4, 0)) < 1e-4f);
    CHECK(countInLog(moved) == 2);

    // Pasted, it was copied while the part was there.
    const std::vector<EntityId> made = {scene.createEntity(), scene.createEntity()};
    REQUIRE(Prefab::buildEntities(scene, resources, copied, made, "the clipboard"));
    CHECK(Ops::parentOf(scene, made[1]) == made[0]);
    CHECK(countInLog(moved) == 3);
}

TEST("an override with no home or on the root's pose is kept, said once and not applied") {
    openProject();
    ResourceManager resources;
    writeLamp(resources);
    json file = parseJson(readText(Roots::resolveProjectPath(LAMP)));
    file["entities"][1]["components"]["Joint"]["connected"] = 1;
    writeText(Roots::resolveProjectPath(LAMP), file.dump());
    Scene scene;
    const EntityId root = Prefab::instantiate(scene, resources, LAMP, placedAt({1, 2, 3}));
    const uint32_t bulb = scene.get<PrefabEntity>(childOf(scene, root)).uid;
    // An override names an entity as {"entity": 2}, a component's own record as 2.
    scene.get<PrefabInstance>(root).overrides = {
        {PrefabEntity::ROOT, "Transform", "position", {"[7, 7, 7]"}},
        {bulb, "Script", "Lever#3.seconds", {"2.0"}},
        {bulb, "Script", "Lever.minutes", {"2.0"}},
        {bulb, "Script", "Lever.seconds", {"\"two\""}},
        {bulb, "Camera", "fovY", {"1.0"}},
        {bulb, "Light", "brightness", {"1.0"}},
        {bulb, "Light", "intensity", {"\"bright\""}},
        {bulb, "Light", "type", {"\"Area\""}},
        {bulb, "Joint", "connected", {"2"}},
        {bulb, "Script", "Lever.opens", {"2"}},
        {77, "Light", "intensity", {"1.0"}},
    };
    const std::string saved = SceneSerializer::saveToString(scene, resources);

    Scene loaded;
    REQUIRE(SceneSerializer::loadFromString(saved, loaded, resources));
    CHECK(loaded.get<Transform>(root).position == glm::vec3(1, 2, 3));
    CHECK(loaded.get<Light>(childOf(loaded, root)).intensity == 4.0f);
    CHECK(loaded.get<Light>(childOf(loaded, root)).type == Light{}.type);
    CHECK(!loaded.has<Camera>(childOf(loaded, root)));
    CHECK(loaded.get<Joint>(childOf(loaded, root)).connected == root);
    CHECK(leverOf(loaded, root, 0).opens == root);
    CHECK(leverOf(loaded, root, 0).seconds == 1.0f);
    CHECK(countInLog("root Transform") == 1);
    CHECK(countInLog("no such behavior") == 1);
    CHECK(countInLog("no such component") == 1);
    CHECK(countInLog("no such field") == 2);
    CHECK(countInLog("the field cannot hold this value") == 5);
    CHECK(countInLog("no such entity") == 1);
    // Saved as it came, so it applies again when the prefab has that field back.
    CHECK(loaded.get<PrefabInstance>(root).overrides.size() == 11u);
    CHECK(SceneSerializer::saveToString(loaded, resources) == saved);
}

TEST("a prefab file stores its parents by place, never as Hierarchy, and refuses a nested instance") {
    openProject();
    ResourceManager resources;
    writeLamp(resources);
    json file = parseJson(readText(Roots::resolveProjectPath(LAMP)));
    REQUIRE(file["entities"].size() == 2u);
    // The first entity is the root by its place, so it has no uid and no parent.
    CHECK(!file["entities"][0].contains("uid"));
    CHECK(!file["entities"][0].contains("parent"));
    CHECK(file["entities"][1]["uid"] != PrefabEntity::ROOT);
    // A parent is written as its place plus one. Zero means none.
    CHECK(file["entities"][1]["parent"] == 1);
    for (json entry : file["entities"]) CHECK(!entry["components"].contains("Hierarchy"));
    CHECK(file["entities"][1]["components"].contains("Transform"));

    // An instance inside the subtree would be written out as plain entities.
    Scene scene;
    const EntityId holder = scene.createEntity();
    scene.add(holder, Transform{});
    const EntityId inner = Prefab::instantiate(scene, resources, LAMP, placedAt({0, 0, 0}));
    Ops::setParent(scene, inner, holder);
    CHECK(!Prefab::save(scene, holder, "prefabs/nested.json", resources));
    CHECK(!std::filesystem::exists(Roots::resolveProjectPath("prefabs/nested.json")));
    CHECK(!Prefab::save(scene, childOf(scene, inner), "prefabs/part.json", resources));
    CHECK(countInLog("nested prefabs are not supported") == 2);
}

TEST("a world's fingerprint covers the prefabs its scene instances, not the scene's bytes alone") {
    openProject();
    ResourceManager resources;
    writeLamp(resources);
    Scene scene;
    Prefab::instantiate(scene, resources, LAMP, placedAt({0, 0, 0}));
    const std::filesystem::path file = Roots::resolveProjectPath("scenes/street.json");
    REQUIRE(SceneSerializer::save(scene, resources, file.string()));
    REQUIRE(SceneSerializer::prefabsOf(parseJson(readText(file))) == std::vector<std::string>{LAMP});

    const auto fingerprint = [&] {
        const std::string text = readText(file);
        return fingerprintWorld(text, SceneSerializer::prefabsOf(parseJson(text)));
    };
    const uint64_t before = fingerprint();
    writeLamp(resources, 8.0f);
    CHECK(fingerprint() != before);
}
