// A load builds what a save wrote, and a mistake in a file costs only the part that is wrong.

#include <cstdio>
#include <string>
#include <thread>
#include <vector>

#include <glm/gtc/matrix_transform.hpp>
#include <nlohmann/json.hpp>

#include "debug/error/engine_error_log.h"
#include "ecs/settings/environment.h"
#include "ecs/settings/physics_settings.h"
#include "ecs/scene.h"
#include "io/asset/engine_assets.h"
#include "io/json/json_file.h"
#include "io/scene/asset_refs.h"
#include "ecs/hierarchy_operations.h"
#include "io/scene/component_serializer.h"
#include "io/scene/scene_component_types.h"
#include "io/scene/scene_serializer.h"
#include "resource/asset/mesh_asset.h"
#include "resource/resource_manager.h"
#include "system/script/behavior.h"
#include "system/script/behaviors.h"

#include "harness/check.h"
#include "harness/cooking.h"
#include "harness/game.h"
#include "harness/projects.h"
#include "harness/scratch.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;
using nlohmann::json;

namespace SceneProbe {

class Keeper : public Behavior<Keeper> {
    public:
        float       speed  = 2.0f;
        int         lives  = 3;
        bool        armed  = false;
        std::string tag    = "a";
        glm::vec3   home   = {1.0f, 2.0f, 3.0f};
        glm::quat   facing = {1.0f, 0.0f, 0.0f, 0.0f};
};

} // namespace SceneProbe

VKM_BEHAVIOR(::SceneProbe::Keeper)
    VKM_F(speed)
    VKM_F(lives)
    VKM_F(armed)
    VKM_F(tag)
    VKM_F(home)
    VKM_F(facing)
VKM_REFLECT_END()

namespace {

// Change a field from its default, so that a save or a load that drops it shows.
struct Nudge {
    int n = 0;

    void operator()(bool& v) { v = !v; }
    void operator()(float& v) { v += 0.01f * static_cast<float>(++n % 7 + 1); }
    void operator()(int& v) { v += 1 + ++n % 3; }
    void operator()(uint16_t& v) { v = static_cast<uint16_t>(v + 1 + ++n % 3); }
    void operator()(uint32_t& v) { v += 1 + ++n % 3; }
    void operator()(std::string& s) { s += "n" + std::to_string(++n); }
    void operator()(glm::quat& q) {
        q = glm::normalize(
            glm::angleAxis(0.1f * static_cast<float>(++n % 5 + 1), glm::normalize(glm::vec3(1, 2, 3))) * q
        );
    }
    void operator()(EntityId&) {}
    template<glm::length_t L>
    void operator()(glm::vec<L, float>& v) {
        for (glm::length_t i = 0; i < L; ++i) (*this)(v[i]);
    }
    void operator()(glm::mat4& m) {
        for (glm::length_t c = 0; c < 4; ++c) (*this)(m[c]);
    }
    template<size_t N>
    void operator()(char (&v)[N]) {
        std::snprintf(v, N, "name%d", ++n);
    }
    template<typename A>
    void operator()(AssetRef<A>&) {}
    template<typename T>
    void operator()(std::vector<T>& list) {
        list.emplace_back();
        for (T& item : list) (*this)(item);
    }
    template<typename T>
    void operator()(T& value) {
        if constexpr (std::is_enum_v<T>) {
            value = static_cast<T>((static_cast<int>(value) + 1) % static_cast<int>(T::Count));
        } else if constexpr (Reflect::IS_REFLECTED<T>) {
            Reflect::forEachField(value, [&](std::string_view, auto& field) { (*this)(field); });
        } else {
            static_assert(Reflect::DEPENDENT_FALSE<T>, "a field type the test does not move");
        }
    }
};

json parse(const std::string& text) { return parseJson(text); }

json entityAt(const json& doc, uint32_t slot) {
    for (const json& entry : doc.at("entities")) {
        if (entry.value("id", 0u) == slot) return entry;
    }
    return json();
}

template<typename T>
void nudgeIfReflected(Nudge& nudge, T& component) {
    if constexpr (Reflect::IS_REFLECTED<T>) nudge(component);
}

} // namespace

TEST("a saved scene loads back the same, every built-in component and a behavior included") {
    Scene scene;
    ResourceManager resources;
    const MeshHandle cube = resources.add(engineShape(EngineShapes::CUBE), "test:cube");
    const MaterialHandle paint = resources.add(MaterialAsset{}, "test:paint");

    // One entity for each component in the scene format's own list.
    Nudge nudge;
    std::vector<EntityId> rows;
#define VKM_TEST_ROW(Type, Key)                 \
    {                                           \
        const EntityId id = scene.createEntity(); \
        Type component{};                       \
        nudgeIfReflected(nudge, component);     \
        scene.add(id, std::move(component));    \
        rows.push_back(id);                     \
    }
    VKM_SCENE_VALUE_COMPONENTS(VKM_TEST_ROW)
#undef VKM_TEST_ROW
    nudge(scene.environment());
    nudge(scene.physics());

    // Written out here, so that a field dropped from its reflect block shows.
    const EntityId lamp = scene.createEntity();
    Transform at;
    at.position = {1.5f, 2.0f, -3.25f};
    at.scale    = {2.0f, 1.0f, 0.5f};
    scene.add(lamp, at);
    Light light;
    light.intensity = 7.5f;
    light.color     = {1.0f, 0.5f, 0.25f};
    light.shadows   = LightShadows::Baked;
    scene.add(lamp, light);
    Mesh shape;
    shape.mesh     = cube;
    shape.material = paint;
    scene.add(lamp, shape);
    Rigidbody body;
    body.mass = 12.0f;
    scene.add(lamp, body);
    auto& keeper = addBehavior<SceneProbe::Keeper>(scene, lamp);
    nudge(keeper);

    const EntityId post = scene.createEntity();
    scene.add(post, Transform{});
    Joint joint;
    joint.connected  = lamp;
    joint.holdTorque = 30.0f;
    scene.add(post, joint);
    HierarchyOperations::setParent(scene, post, lamp);

    const std::string saved = SceneSerializer::saveToString(scene, resources);
    Scene loaded;
    REQUIRE(SceneSerializer::loadFromString(saved, loaded, resources));
    CHECK(SceneSerializer::saveToString(loaded, resources) == saved);
    CHECK(countInLog("Unknown component key") == 0);
    CHECK(countInLog("Unknown field") == 0);

    CHECK(loaded.entityCount() == scene.entityCount());
    CHECK(loaded.get<Light>(lamp).intensity == 7.5f);
    CHECK(loaded.get<Light>(lamp).color == glm::vec3(1.0f, 0.5f, 0.25f));
    CHECK(loaded.get<Light>(lamp).shadows == LightShadows::Baked);
    CHECK(loaded.get<Transform>(lamp).position == at.position);
    CHECK(loaded.get<Transform>(lamp).scale == at.scale);
    CHECK(loaded.get<Rigidbody>(lamp).mass == 12.0f);
    CHECK(loaded.get<Mesh>(lamp).mesh == cube);
    CHECK(loaded.get<Mesh>(lamp).material == paint);
    CHECK(loaded.get<Joint>(post).connected == lamp);
    CHECK(loaded.get<Joint>(post).holdTorque == 30.0f);
    CHECK(loaded.get<Hierarchy>(post).parent() == lamp);
    const ScriptComponent& script = loaded.get<ScriptComponent>(lamp);
    REQUIRE(script.behaviors.size() == 1u);
    const auto* read = dynamic_cast<const SceneProbe::Keeper*>(script.behaviors[0].get());
    REQUIRE(read != nullptr);
    CHECK(read->speed == keeper.speed);
    CHECK(read->tag == keeper.tag);
    CHECK(read->home == keeper.home);

    // An asset by its name, an entity by its slot, and a component by its key.
    const json doc = parse(saved);
    json lampEntry = entityAt(doc, lamp.slot());
    CHECK(lampEntry["components"]["Mesh"]["mesh"] == resources.get(cube).name());
    CHECK(lampEntry["components"].contains("Transform"));
    CHECK(lampEntry["components"].contains("Script"));
    CHECK(entityAt(doc, post.slot())["components"]["Hierarchy"]["parent"] == lamp.slot());
    CHECK(entityAt(doc, post.slot())["components"]["Joint"]["connected"] == lamp.slot());
}

TEST("every entity a component names comes back as the entity it named, saved by its slot") {
    Scene scene;
    ResourceManager resources;
    std::vector<EntityId> parts;
    for (int i = 0; i < 6; ++i) parts.push_back(scene.createEntity());
    const EntityId owner = scene.createEntity();
    Ragdoll ragdoll;
    ragdoll.root = parts[0];
    RagdollBone bone;
    bone.bone         = 3;
    bone.body         = parts[1];
    bone.bodyFromBone = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 0.25f, 0.0f));
    ragdoll.bones.push_back(bone);
    scene.add(owner, ragdoll);
    UISlider slider;
    slider.fill = parts[2];
    slider.knob = parts[3];
    scene.add(owner, slider);
    UIToggle toggle;
    toggle.knob = parts[4];
    scene.add(owner, toggle);
    UIChoice choice;
    choice.back = parts[5];
    choice.next = parts[2];
    choice.text = parts[3];
    scene.add(owner, choice);

    const std::string saved = SceneSerializer::saveToString(scene, resources);
    Scene loaded;
    REQUIRE(SceneSerializer::loadFromString(saved, loaded, resources));
    const Ragdoll& read = loaded.get<Ragdoll>(owner);
    CHECK(read.root == parts[0]);
    REQUIRE(read.bones.size() == 1u);
    CHECK(read.bones[0].bone == 3);
    CHECK(read.bones[0].body == parts[1]);
    CHECK(read.bones[0].bodyFromBone == bone.bodyFromBone);
    CHECK(loaded.get<UISlider>(owner).fill == parts[2]);
    CHECK(loaded.get<UISlider>(owner).knob == parts[3]);
    CHECK(loaded.get<UIToggle>(owner).knob == parts[4]);
    CHECK(loaded.get<UIChoice>(owner).back == parts[5]);
    CHECK(loaded.get<UIChoice>(owner).next == parts[2]);
    CHECK(loaded.get<UIChoice>(owner).text == parts[3]);

    const json components = entityAt(parse(saved), owner.slot())["components"];
    CHECK(components["Ragdoll"]["root"] == parts[0].slot());
    CHECK(components["Ragdoll"]["bones"][0]["body"] == parts[1].slot());
    CHECK(components["Ragdoll"]["bones"][0]["bodyFromBone"].size() == 16u);
    CHECK(components["UIChoice"]["back"] == parts[5].slot());
}

TEST("a scene's file holds no assets block, and a key its layout lacks is said once and dropped") {
    Scene scene;
    ResourceManager resources;
    const EntityId kept = scene.createEntity();
    scene.add(kept, makeName("kept"));
    json saved = parse(SceneSerializer::saveToString(scene, resources));
    CHECK(!saved.contains("assets"));

    // The block that files had before the components alone named the assets.
    saved["assets"] = {{"meshes", json::array({{{"name", "cube"}}})}};
    Scene loaded;
    REQUIRE(SceneSerializer::loadFromString(saved.dump(), loaded, resources));
    CHECK(loaded.get<Name>(kept).value == std::string("kept"));
    CHECK(countInLog("Unknown key 'assets'") == 1);
    CHECK(!resources.findByName<MeshAsset>("cube"));
}

TEST("a key no field of this build reads is warned of once a file, and the rest loads") {
    Scene scene;
    ResourceManager resources;
    // From before a field was renamed and another removed. Each unknown field is named once, however often it occurs.
    const std::string doc = R"({"version": 1, "entities": [
        {"id": 1, "components": {"ParticleEmitter": {"rate": 0, "ratePerYard": 7}}},
        {"id": 2, "components": {"ParticleEmitter": {"ratePerYard": 3}, "UIButton": {"eventId": "go"}}},
        {"id": 3, "components": {"LOD": {"levels": [{"fromDistance": 5, "fade": 1}, {"fade": 2}]}}}],
        "environment": {"fog": {"density": 0.1, "thickness": 2}}})";
    REQUIRE(SceneSerializer::loadFromString(doc, scene, resources));
    CHECK(countInLog("Unknown field 'ParticleEmitter.ratePerYard'") == 1);
    CHECK(countInLog("Unknown field 'UIButton.eventId'") == 1);
    CHECK(countInLog("Unknown field 'LOD.levels.fade'") == 1);
    CHECK(countInLog("Unknown field 'environment.fog.thickness'") == 1);
    CHECK(countInLog("Unknown field") == 4);
    CHECK(scene.get<LOD>(scene.liveAt(3)).levels[0].fromDistance == 5.0f);
    CHECK(scene.environment().fog.density == 0.1f);
}

TEST("a value that an enum of this build does not have is said once a file, with its field and the first entity, and reads as the default") {
    const std::filesystem::path file = openProject() / "scenes" / "yard.json";
    // A sound and a mesh name assets, so they are read ahead of the load too.
    writeText(file, R"({"version": 1, "entities": [
        {"id": 2, "components": {"Light": {"type": "Area", "intensity": 3}}},
        {"id": 5, "components": {"Light": {"type": "Area", "shadows": "Soft"}, "AudioSource": {"rolloff": "Cubic"}}},
        {"id": 7, "components": {"Light": {"type": "Tube"}, "Mesh": {"seenBy": "Cats"}}},
        {"id": 8, "components": {"Light": {"type": "Spot"}}}]})");
    Scene scene;
    ResourceManager resources;
    REQUIRE(SceneSerializer::load(scene, resources, file.string()));
    CHECK(countInLog("Unknown value 'Area' of 'Light.type' in '" + file.string() + "', first on entity 2") == 1);
    CHECK(countInLog("Unknown value 'Tube' of 'Light.type' in '" + file.string() + "', first on entity 7") == 1);
    CHECK(countInLog("Unknown value 'Soft' of 'Light.shadows'") == 1);
    CHECK(countInLog("Unknown value 'Cubic' of 'AudioSource.rolloff'") == 1);
    CHECK(countInLog("Unknown value 'Cats' of 'Mesh.seenBy'") == 1);
    CHECK(countInLog("Unknown value") == 5);
    CHECK(countInLog("No enumerator called") == 0);
    CHECK(scene.get<Light>(scene.liveAt(2)).type == Light{}.type);
    CHECK(scene.get<Light>(scene.liveAt(2)).intensity == 3.0f);
    CHECK(scene.get<Light>(scene.liveAt(8)).type == LightType::Spot);
}

TEST("a value of the wrong type fails the load, naming the entity, the component and what it wanted") {
    Scene scene;
    ResourceManager resources;
    const char* cases[][2] = {
        {R"({"Light": {"intensity": "bright"}})", "number"},
        {R"({"Light": {"intensity": true}})", "number"},
        {R"({"Transform": {"position": [1, 2]}})", "3 numbers"},
        {R"({"Transform": {"position": 5}})", ""},
        {R"({"Camera": {"active": 1}})", "boolean"},
        {R"({"Light": {"intensity": 1e300}})", "range"},
        {R"({"Animation": {"length": 1e300}})", "range"},
        {R"({"Animation": {"scale": {"keyframes": [{"t": 1e300, "v": [1, 1, 1]}]}}})", "range"},
        // Fields that the reflection driver does not read.
        {R"({"Mesh": {"mesh": 5}})", "string"},
        {R"({"Ragdoll": {"bones": 5}})", ""},
        {R"({"Ragdoll": {"bones": [5]}})", ""},
        {R"({"Ragdoll": {"bones": [{"bone": 0, "body": 0, "bodyFromBone": [1, 0, 0]}]}})", ""},
        {R"({"Animation": {"position": 5}})", ""},
        {R"({"Animation": {"position": {"keyframes": 5}}})", ""},
        {R"({"Animation": [1, 2]})", ""},
    };
    for (const auto& [components, wanted] : cases) {
        const std::string doc = std::string(R"({"version": 1, "entities": [{"id": 7, "components": )") + components + "}]}";
        CHECK(!SceneSerializer::loadFromString(doc, scene, resources));
        const std::string log = logText();
        const size_t line     = log.rfind("Aborted while reading");
        REQUIRE(line != std::string::npos);
        const std::string said = log.substr(line, log.find('\n', line) - line);
        const std::string key  = parseJson(components).begin().key();
        CHECK(said.find("entity 7") != std::string::npos);
        CHECK(said.find("component '" + key + "'") != std::string::npos);
        CHECK(said.find(wanted) != std::string::npos);
    }
    const std::string keyed = R"({"version": 1, "entities": [{"id": 3, "components": {"Animation":
        {"position": {"keyframes": [{"t": 0, "v": [1, "x", 3]}]}}}}]})";
    CHECK(!SceneSerializer::loadFromString(keyed, scene, resources));
    CHECK(countInLog("component 'Animation'") == 6);

    // The parts of a scene that are in no component.
    const char* blocks[][2] = {
        {R"({"version": 4, "entities": [{"id": 2, "components": [1]}]})", "entity 2"},
        {R"({"version": 4, "entities": [{"id": 2, "prefab": "p.json", "overrides": 5}]})", "entity 2"},
        {R"({"version": 4, "entities": [{"id": 2, "prefab": "p.json", "overrides": {"1": 5}}]})", "entity 2"},
        {R"({"version": 4, "entities": [{"id": 2, "prefab": "p.json", "overrides": {"1": {"Light": 5}}}]})", "entity 2"},
        {R"({"version": 4, "entities": [], "environment": 5})", "environment block"},
        {R"({"version": 4, "entities": [], "physics": [true]})", "physics block"},
    };
    for (const auto& [doc, where] : blocks) {
        CHECK(!SceneSerializer::loadFromString(doc, scene, resources));
        const std::string log = logText();
        const size_t line     = log.rfind("Aborted while reading");
        REQUIRE(line != std::string::npos);
        CHECK(log.substr(line, log.find('\n', line) - line).find(where) != std::string::npos);
    }
}

TEST("an asset name that does not resolve is reported, kept, and written back on the next save") {
    // In a project opened as the editor opens it. No file serves this name.
    openCookingProject();
    ResourceManager authored;
    const MeshHandle level0 = authored.add(engineShape(EngineShapes::CUBE), "test:far-mesh");
    Scene scene;
    const EntityId far = scene.createEntity();
    Mesh shape;
    shape.mesh = level0;
    scene.add(far, shape);
    LOD lod;
    lod.levels = {{level0, 10.0f}, {level0, 20.0f}, {level0, 40.0f}};
    scene.add(far, lod);
    const std::string name  = authored.get(level0).name();
    const std::string saved = SceneSerializer::saveToString(scene, authored);

    // Where that mesh is not loaded, the slots are empty and each reference keeps its name.
    ResourceManager without;
    Scene opened;
    REQUIRE(SceneSerializer::loadFromString(saved, opened, without));
    CHECK(!opened.get<Mesh>(far).mesh);
    EngineErrorLog errors;
    errors.collect();
    CHECK(errors.entries().size() == 1u);
    // Four references ask for it, and it is said once.
    CHECK(errors.entries()[0].repeatCount == 1u);
    const std::vector<std::pair<const char*, std::string>> missing = SceneAssets::missingNamesOf(opened, far);
    REQUIRE(missing.size() == 4u);
    CHECK(std::string(missing[0].first) == "Mesh");
    CHECK(std::string(missing[3].first) == "LOD");
    CHECK(opened.get<LOD>(far).levels[2].mesh.missingName.str() == name);

    json again = parse(SceneSerializer::saveToString(opened, without));
    json entry = entityAt(again, far.slot());
    CHECK(entry["components"]["Mesh"]["mesh"] == name);
    CHECK(entry["components"]["LOD"]["levels"][2]["mesh"] == name);

    const MeshHandle other = without.add(engineShape(EngineShapes::PYRAMID), "test:near-mesh");
    opened.get<Mesh>(far).mesh = other;
    CHECK(SceneAssets::missingNamesOf(opened, far).size() == 3u);
    const json filled = parse(SceneSerializer::saveToString(opened, without));
    CHECK(entityAt(filled, far.slot())["components"]["Mesh"]["mesh"] == without.get(other).name());
}

TEST("names a load could not resolve stay with that load: not a later one, not one on another thread") {
    ResourceManager authored;
    const MeshHandle lost = authored.add(engineShape(EngineShapes::CUBE), "test:lost-mesh");
    Scene scene;
    const EntityId a = scene.createEntity();
    Mesh shape;
    shape.mesh = lost;
    scene.add(a, shape);
    const std::string missingMesh = SceneSerializer::saveToString(scene, authored);
    const std::string name        = authored.get(lost).name();

    // Misses a name, and then fails on a later field of the same component.
    json failing = parse(missingMesh);
    failing["entities"][0]["components"]["Mesh"]["movable"] = "bright";
    ResourceManager empty;
    Scene into;
    CHECK(!SceneSerializer::loadFromString(failing.dump(), into, empty));

    const std::string clean = R"({"version": 1, "entities": [{"id": 4, "components": {"Name": {"value": "x"}}}]})";
    REQUIRE(SceneSerializer::loadFromString(clean, into, empty));
    CHECK(SceneAssets::missingNamesOf(into, into.liveAt(4)).empty());

    json other = parse(missingMesh);
    other["entities"][0]["components"]["Mesh"]["mesh"] = "elsewhere:mesh";
    std::vector<std::pair<const char*, std::string>> left, right;
    for (int round = 0; round < 20; ++round) {
        std::thread worker([&] {
            ResourceManager mine;
            Scene built;
            if (SceneSerializer::loadFromString(
                other.dump(),
                built,
                mine
            )) left = SceneAssets::missingNamesOf(built, a);
        });
        ResourceManager mine;
        Scene built;
        if (SceneSerializer::loadFromString(
            missingMesh,
            built,
            mine
        )) right = SceneAssets::missingNamesOf(built, a);
        worker.join();
        REQUIRE(left.size() == 1u);
        REQUIRE(right.size() == 1u);
        CHECK(left[0].second == "elsewhere:mesh");
        CHECK(right[0].second == name);
    }
}

TEST("a joint's held angle and length and a body's session state are never saved") {
    Game game;
    Scene& scene = game.scene();
    const EntityId hook = scene.createEntity();
    Transform up;
    up.position = {0.0f, 5.0f, 0.0f};
    scene.add(hook, up);
    const EntityId weight = scene.createEntity();
    Transform hung;
    hung.position = {0.0f, 4.0f, 0.0f};
    scene.add(weight, hung);
    scene.add(weight, Rigidbody{});
    Collider collider;
    collider.parts = {ColliderPart{}};
    scene.add(weight, collider);
    Joint joint;
    joint.connected       = hook;
    joint.anchor          = {0.0f, 0.5f, 0.0f};
    joint.connectedAnchor = {0.0f, -0.5f, 0.0f};
    joint.holdTorque      = 5.0f;
    scene.add(weight, joint);

    game.run(30);
    // While the weight hangs, the joint holds it at an angle that the joint remembers.
    REQUIRE(scene.get<Joint>(weight).heldResolved);

    const json doc = parse(SceneSerializer::saveToString(scene, game.resources()));
    json saved     = entityAt(doc, weight.slot())["components"];
    for (const char* runtime : {"heldRotation", "heldResolved", "resolvedDistance"}) {
        CHECK(!saved["Joint"].contains(runtime));
    }
    CHECK(saved["Joint"]["holdTorque"] == 5.0f);
    CHECK(!saved["Rigidbody"].contains("sleeping"));

    Scene loaded;
    REQUIRE(SceneSerializer::loadFromString(doc.dump(), loaded, game.resources()));
    CHECK(!loaded.get<Joint>(weight).heldResolved);
}
