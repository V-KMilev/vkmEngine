// A load builds what a save wrote, and a mistake in a file costs only the part that is wrong.

#include <cstdio>
#include <string>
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
#include "resource/asset/animation_clip_asset.h"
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
    EntityId named;  // What every reference is set to.
    int      n = 0;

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
    void operator()(EntityId& v) { v = named; }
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

TEST("a saved scene loads back the same, with every component, a behavior, and the entities that they name") {
    Scene scene;
    ResourceManager resources;
    const MeshHandle cube = resources.add(engineShape(EngineShapes::CUBE), "test:cube");
    const MaterialHandle paint = resources.add(MaterialAsset{}, "test:paint");

    // One entity for each component in the scene format's own list.
    Nudge nudge;
    nudge.named = scene.createEntity();
#define VKM_TEST_ROW(Type, Key)                 \
    {                                           \
        const EntityId id = scene.createEntity(); \
        Type component{};                       \
        nudgeIfReflected(nudge, component);     \
        scene.add(id, std::move(component));    \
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
    Ragdoll ragdoll;
    ragdoll.root = post;
    ragdoll.bones.push_back({3, lamp, glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 0.25f, 0.0f))});
    scene.add(post, ragdoll);

    const std::string saved = SceneSerializer::saveToString(scene, resources);
    Scene loaded;
    REQUIRE(SceneSerializer::loadFromString(saved, loaded, resources));
    CHECK(SceneSerializer::saveToString(loaded, resources) == saved);
    CHECK(countInLog("Unknown ") == 0);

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
    const Ragdoll& fallen = loaded.get<Ragdoll>(post);
    CHECK(fallen.root == post);
    REQUIRE(fallen.bones.size() == 1u);
    CHECK(fallen.bones[0].bone == 3);
    CHECK(fallen.bones[0].body == lamp);
    CHECK(fallen.bones[0].bodyFromBone == ragdoll.bones[0].bodyFromBone);
    loaded.forEach<UISlider>([&](EntityId, const UISlider& slider) { CHECK((slider.fill == nudge.named && slider.knob == nudge.named)); });
    loaded.forEach<UIToggle>([&](EntityId, const UIToggle& toggle) { CHECK(toggle.knob == nudge.named); });
    loaded.forEach<UIChoice>([&](EntityId, const UIChoice& choice) {
        CHECK((choice.back == nudge.named && choice.next == nudge.named && choice.text == nudge.named));
    });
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
    const json bones = entityAt(doc, post.slot())["components"]["Ragdoll"];
    CHECK(bones["root"] == post.slot());
    CHECK(bones["bones"][0]["body"] == lamp.slot());
    CHECK(bones["bones"][0]["bodyFromBone"].size() == 16u);
}

TEST("what this build does not know in a scene or a prefab is said once a file, and the rest loads") {
    const std::filesystem::path root = openProject();
    // From before a field was renamed and another removed, each of them more than once.
    const std::string yard = (root / "scenes" / "yard.json").string();
    writeText(yard, R"({"version": 4, "assets": {"meshes": [{"name": "cube"}]}, "entities": [
        {"id": 1, "components": {"ParticleEmitter": {"rate": 0, "ratePerYard": 7}}},
        {"id": 2, "components": {"ParticleEmitter": {"ratePerYard": 3}, "UIButton": {"eventId": "go"}, "Light": {"type": "Area", "intensity": 3}}},
        {"id": 3, "components": {"Animator": {"speedClips": [{"fromSpeed": 5, "fade": 1}, {"fade": 2}]}}},
        {"id": 5, "components": {"Light": {"type": "Area", "shadows": "Soft"}, "AudioSource": {"rolloff": "Cubic"}}},
        {"id": 7, "components": {"Light": {"type": "Tube"}, "Mesh": {"seenBy": "Cats"}}},
        {"id": 8, "components": {"Light": {"type": "Spot"}}},
        {"id": 9, "prefab": "prefabs/lamp.json"},
        {"id": 10, "prefab": "prefabs/lamp.json"}],
        "environment": {"fog": {"density": 0.02}, "weather": {"fog": 0.1, "thickness": 2}}})");
    writeText(root / "prefabs" / "lamp.json", R"({"version": 4, "entities": [{"components": {}},
        {"uid": 1, "parent": 1, "components": {"Light": {"intensity": 4, "brightness": 3, "shadows": "Hazy"}, "Ocean": {}, "Joint": {"connected": 9}}}]})");
    Scene scene;
    ResourceManager resources;
    REQUIRE(SceneSerializer::load(scene, resources, yard));

    const std::vector<std::string> unknown = {
        "Unknown key 'assets' in '" + yard + "'",
        "Unknown field 'ParticleEmitter.ratePerYard' in '" + yard + "'",
        "Unknown field 'UIButton.eventId' in '" + yard + "'",
        "Unknown field 'Animator.speedClips.fade' in '" + yard + "'",
        "Unknown field 'environment.fog' in '" + yard + "'",
        "Unknown field 'environment.weather.thickness' in '" + yard + "'",
        "Unknown value 'Area' of 'Light.type' in '" + yard + "', first on entity 2",
        "Unknown value 'Tube' of 'Light.type' in '" + yard + "', first on entity 7",
        "Unknown value 'Soft' of 'Light.shadows' in '" + yard + "', first on entity 5",
        "Unknown value 'Cubic' of 'AudioSource.rolloff' in '" + yard + "', first on entity 5",
        "Unknown value 'Cats' of 'Mesh.seenBy' in '" + yard + "', first on entity 7",
        "Unknown component key 'Ocean' in 'prefabs/lamp.json'",
        "Unknown field 'Light.brightness' in 'prefabs/lamp.json'",
        "Unknown value 'Hazy' of 'Light.shadows' in 'prefabs/lamp.json', first on entity 1",
    };
    std::vector<std::string> unsaid;
    for (const std::string& line : unknown) {
        if (countInLog(line) != 1) unsaid.push_back(line);
    }
    CHECK(unsaid == std::vector<std::string>{});
    CHECK(countInLog("Unknown ") == static_cast<int>(unknown.size()));
    CHECK(countInLog("has no choice called") == 0);
    CHECK(countInLog("'prefabs/lamp.json' names entity 9, which it does not hold") == 1);

    CHECK(!resources.findByName<MeshAsset>("cube"));
    CHECK(scene.get<Animator>(scene.liveAt(3)).speedClips[0].fromSpeed == 5.0f);
    CHECK(scene.environment().weather.fog == 0.1f);
    CHECK(scene.get<Light>(scene.liveAt(2)).type == Light{}.type);
    CHECK(scene.get<Light>(scene.liveAt(2)).intensity == 3.0f);
    CHECK(scene.get<Light>(scene.liveAt(8)).type == LightType::Spot);
    HierarchyOperations::forEachChild(scene, scene.liveAt(9), [&](EntityId bulb) { CHECK(scene.get<Light>(bulb).intensity == 4.0f); });
    CHECK(scene.entityCount() == 10u);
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
    const AnimationClipHandle walk = authored.add(AnimationClipAsset{}, "test:walk");
    Scene scene;
    const EntityId walker = scene.createEntity();
    Animator legs;
    legs.clip       = walk;
    legs.speedClips = {{walk, 1.0f}, {walk, 2.0f}, {walk, 4.0f}};
    scene.add(walker, legs);
    const std::string name  = authored.get(walk).name();
    const std::string saved = SceneSerializer::saveToString(scene, authored);

    // Where that clip is not loaded, the slots are empty and each reference keeps its name.
    ResourceManager without;
    Scene opened;
    REQUIRE(SceneSerializer::loadFromString(saved, opened, without));
    CHECK(!opened.get<Animator>(walker).clip);
    EngineErrorLog errors;
    errors.collect();
    CHECK(errors.entries().size() == 1u);
    // Four references ask for it, and it is said once.
    CHECK(errors.entries()[0].repeatCount == 1u);
    const std::vector<std::pair<const char*, std::string>> missing = SceneAssets::missingNamesOf(opened, walker);
    REQUIRE(missing.size() == 4u);
    CHECK(std::string(missing[3].first) == "Animator");
    CHECK(opened.get<Animator>(walker).speedClips[2].clip.missingName.str() == name);

    json again = parse(SceneSerializer::saveToString(opened, without));
    json entry = entityAt(again, walker.slot());
    CHECK(entry["components"]["Animator"]["clip"] == name);
    CHECK(entry["components"]["Animator"]["speedClips"][2]["clip"] == name);

    const AnimationClipHandle run = without.add(AnimationClipAsset{}, "test:run");
    opened.get<Animator>(walker).clip = run;
    CHECK(SceneAssets::missingNamesOf(opened, walker).size() == 3u);
    const json filled = parse(SceneSerializer::saveToString(opened, without));
    CHECK(entityAt(filled, walker.slot())["components"]["Animator"]["clip"] == without.get(run).name());
}
