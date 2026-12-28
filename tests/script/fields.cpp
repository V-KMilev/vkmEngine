// What a behavior's reflect block lists is saved, shown and copied.

#include <string>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

#include "base/reflect/enum_names.h"
#include "debug/error/engine_error_log.h"
#include "ecs/component/scene/name.h"
#include "ecs/scene.h"
#include "io/asset/asset_folder.h"
#include "io/asset/asset_loader.h"
#include "io/asset/cooked/asset_cook.h"
#include "io/asset/engine_assets.h"
#include "io/json/json_file.h"
#include "io/json/reflect_json.h"
#include "io/scene/asset_refs.h"
#include "io/scene/component_serializer.h"
#include "io/scene/entity_places.h"
#include "io/scene/prefab.h"
#include "io/scene/scene_serializer.h"
#include "resource/asset/audio_clip_asset.h"
#include "resource/asset/mesh_asset.h"
#include "resource/resource_manager.h"
#include "system/script/behavior.h"
#include "system/script/behavior_field_visitor.h"
#include "system/script/behaviors.h"

#include "harness/check.h"
#include "harness/game.h"
#include "harness/projects.h"
#include "harness/scratch.h"
#include "harness/world.h"

namespace ScriptFields {

using namespace Vkm::Engine;

enum class Mood { Calm, Wary, Angry, Count };

struct Reach {
    float     distance = 2.0f;
    glm::vec2 cone     = {0.5f, 1.0f};
};

class TunedFields : public Behavior<TunedFields> {
    public:
        float       speed     = 3.0f;
        int         lives     = 2;
        bool        brave     = true;
        std::string title     = "knight";
        glm::vec3   glowColor = {1.0f, 0.5f, 0.0f};
        glm::vec4   tint      = {0.1f, 0.2f, 0.3f, 0.4f};
        glm::quat   facing    = {1.0f, 0.0f, 0.0f, 0.0f};
        Mood        mood      = Mood::Calm;
        Reach       reach;
        EntityId    guards;
        int         scratch   = 0;  ///< Not in the reflect block.
};

class AssetNamer : public Behavior<AssetNamer> {
    public:
        AssetRef<AudioClipAsset> thud;
        AssetRef<MeshAsset>      shape;
        PrefabRef                spawns;
};

class HeldBeside : public Behavior<HeldBeside> {
    public:
        void onFixedUpdate(float) override { ++ran; }

    public:
        int ran = 0;
};

class Itinerary : public Behavior<Itinerary> {
    public:
        std::vector<float>                    stops = {9.0f, 9.0f, 9.0f, 9.0f};
        std::vector<Reach>                    reaches;
        std::vector<bool>                     lit;
        std::vector<Mood>                     moods = {Mood::Angry, Mood::Angry};
        std::vector<AssetRef<AudioClipAsset>> chimes;
};

} // namespace ScriptFields

VKM_ENUM_NAMES(::ScriptFields::Mood, "Calm", "Wary", "Angry")

VKM_REFLECT_BEGIN(::ScriptFields::Reach)
    VKM_F(distance)
    VKM_F(cone)
VKM_REFLECT_END()

VKM_BEHAVIOR(::ScriptFields::TunedFields)
    VKM_F(speed, 0.0f, 10.0f, "How fast it goes")
    VKM_F(lives)
    VKM_F(brave)
    VKM_F(title)
    VKM_F(glowColor, "Its glow")
    VKM_F(tint)
    VKM_F(facing)
    VKM_F(mood)
    VKM_F(reach)
    VKM_F(guards)
VKM_REFLECT_END()

VKM_BEHAVIOR(::ScriptFields::AssetNamer)
    VKM_F(thud)
    VKM_F(shape)
    VKM_F(spawns)
VKM_REFLECT_END()

VKM_BEHAVIOR(::ScriptFields::HeldBeside)
    VKM_F(ran)
VKM_REFLECT_END()

VKM_BEHAVIOR(::ScriptFields::Itinerary)
    VKM_F(stops, 0.0f, 10.0f, "Where it stops")
    VKM_F(reaches)
    VKM_F(lit)
    VKM_F(moods)
    VKM_F(chimes)
VKM_REFLECT_END()

using namespace Vkm::Test;
using namespace ScriptFields;

namespace {

class Lister : public BehaviorFieldVisitor {
    public:
        Lister() = default;
        ~Lister() override = default;

        Lister(const Lister& other) = delete;
        Lister& operator=(const Lister& other) = delete;

        Lister(Lister && other) = delete;
        Lister& operator=(Lister && other) = delete;

    public:
        void field(const FieldInfo& f, float&) override       { add(f); }
        void field(const FieldInfo& f, int&) override         { add(f); }
        void field(const FieldInfo& f, bool&) override        { add(f); }
        void field(const FieldInfo& f, glm::vec2&) override   { add(f); }
        void field(const FieldInfo& f, glm::vec3&) override   { add(f); }
        void field(const FieldInfo& f, glm::vec4&) override   { add(f); }
        void field(const FieldInfo& f, glm::quat&) override   { add(f); }
        void field(const FieldInfo& f, std::string&) override { add(f); }
        void field(const FieldInfo& f, EntityId&) override    { add(f); }
        void enumField(const FieldInfo& f, int&, const char* const* names, std::size_t count) override {
            add(f);
            m_listed.back() += "<" + std::string(names[0]) + "/" + std::to_string(count) + ">";
        }
        void assetField(const FieldInfo& f, AssetField) override { add(f); }
        void prefabField(const FieldInfo& f, std::string&) override { add(f); }
        bool beginStruct(const FieldInfo& f) override {
            add(f);
            m_listed.push_back("{");
            return true;
        }
        void endStruct() override { m_listed.push_back("}"); }
        bool beginList(const FieldInfo& f, ListField) override {
            add(f);
            m_listed.push_back("[");
            return true;
        }
        void endList() override { m_listed.push_back("]"); }

        const std::vector<std::string>& listed() const { return m_listed; }

    private:
        void add(const FieldInfo& f) {
            std::string line = f.name;
            if (f.min != f.max) {
                line += "[" + std::to_string(int(f.min)) + ".." + std::to_string(int(f.max)) + "]";
            }
            if (f.tip) line += "(" + std::string(f.tip) + ")";
            m_listed.push_back(line);
        }

    private:
        std::vector<std::string> m_listed;
};

nlohmann::json saveScript(const ScriptComponent& script, const ResourceManager& resources) {
    EntityPlaces places;
    return ComponentSerializer::save(script, {resources, places});
}

void loadScript(const nlohmann::json& saved, ScriptComponent& script, ResourceManager& resources) {
    EntityPlaces places;
    ComponentSerializer::load(saved, script, {resources, places});
}

nlohmann::json propertiesOf(const ScriptComponent& script, const ResourceManager& resources) {
    return saveScript(script, resources)["behaviors"][0]["properties"];
}

} // namespace

namespace {

void cookedInProject(const std::string& sound, const std::string& mesh) {
    AssetFolder& folder = AssetFolder::project();
    folder.open();
    AudioClipAsset clip;
    REQUIRE(Vkm::Audio::Clip::make(22050, 1, std::vector<int16_t>(64, 0), clip) == "");
    REQUIRE(AssetCook::writeAudioClip(folder.cookedFile(1), clip));
    REQUIRE(AssetCook::writeMesh(folder.cookedFile(2), engineShape(EngineShapes::CUBE)));
    folder.addRows({{sound, {}, AssetType::AudioClip, 1, {}}, {mesh, {}, AssetType::Mesh, 2, {}}}, {});
}

} // namespace

TEST("the inspector lists the fields that a behavior reflects, in order and with their ranges and tips") {
    const auto listedOf = [](BehaviorBase& behavior) {
        Lister lister;
        behavior.visitFields(lister);
        return lister.listed();
    };
    TunedFields tuned;
    const std::vector<std::string> fields = {
        "speed[0..10](How fast it goes)", "lives", "brave", "title", "glowColor(Its glow)", "tint", "facing",
        "mood<Calm/3>", "reach", "{", "distance", "cone", "}", "guards",
    };
    CHECK(listedOf(tuned) == fields);
    CHECK(std::string(tuned.typeName()) == "TunedFields");

    Itinerary trip;
    trip.stops   = {1.0f, 2.0f};
    trip.reaches = {Reach{}};
    trip.lit     = {true};
    trip.moods   = {};
    // Each element of a list has the list's name, range and tip.
    const std::vector<std::string> lists = {
        "stops[0..10](Where it stops)", "[", "stops[0..10](Where it stops)", "stops[0..10](Where it stops)", "]",
        "reaches", "[", "reaches", "{", "distance", "cone", "}", "]",
        "lit", "[", "lit", "]",
        "moods", "[", "]",
        "chimes", "[", "]",
    };
    CHECK(listedOf(trip) == lists);
}

TEST("a behavior's reflected fields are saved, read back and copied, and its own state is not") {
    Scene scene;
    const EntityId gate = scene.createEntity();
    ScriptComponent written;
    auto tuned = std::make_unique<TunedFields>();
    tuned->speed     = 7.5f;
    tuned->lives     = 9;
    tuned->brave     = false;
    tuned->title     = "squire";
    tuned->glowColor = {0.0f, 1.0f, 0.25f};
    tuned->tint      = {4.0f, 3.0f, 2.0f, 1.0f};
    tuned->facing    = glm::angleAxis(0.5f, glm::vec3(0.0f, 1.0f, 0.0f));
    tuned->mood      = Mood::Angry;
    tuned->reach     = Reach{6.0f, {0.25f, 3.0f}};
    tuned->guards    = gate;
    tuned->scratch   = 42;
    written.behaviors.push_back(std::move(tuned));
    auto trip = std::make_unique<Itinerary>();
    trip->stops   = {1.5f, 2.5f};
    trip->reaches = {Reach{1.0f, {0.5f, 2.0f}}, Reach{4.0f, {1.0f, 1.0f}}};
    trip->lit     = {true, false, true};
    trip->moods   = {Mood::Angry, Mood::Calm};
    const std::vector<Reach> reaches = trip->reaches;
    written.behaviors.push_back(std::move(trip));

    ResourceManager resources;
    EntityPlaces places;
    const nlohmann::json saved  = ComponentSerializer::save(written, {resources, places});
    const nlohmann::json fields = saved["behaviors"][0]["properties"];
    const nlohmann::json lists  = saved["behaviors"][1]["properties"];
    CHECK(saved["behaviors"][0]["type"] == "TunedFields");
    CHECK(fields["mood"] == "Angry");
    CHECK(fields["guards"] == nlohmann::json({{"entity", 1}}));
    CHECK(!fields.contains("scratch"));
    CHECK(lists["stops"] == nlohmann::json({1.5f, 2.5f}));
    CHECK(lists["reaches"] == ReflectJson::valueToJson(reaches, ReflectJson::PlainData{}));
    CHECK(lists["lit"] == nlohmann::json({true, false, true}));
    CHECK(lists["moods"] == nlohmann::json({"Angry", "Calm"}));

    ScriptComponent read;
    ComponentSerializer::load(saved, read, {resources, places});
    ScriptComponent copy = written;
    for (const ScriptComponent* each : {&read, &copy}) {
        REQUIRE(each->behaviors.size() == 2);
        const auto& held = static_cast<const TunedFields&>(*each->behaviors[0]);
        CHECK(held.speed == 7.5f);
        CHECK(held.lives == 9);
        CHECK(!held.brave);
        CHECK(held.title == "squire");
        CHECK(held.glowColor == glm::vec3(0.0f, 1.0f, 0.25f));
        CHECK(held.tint == glm::vec4(4.0f, 3.0f, 2.0f, 1.0f));
        CHECK_NEAR(held.facing, glm::angleAxis(0.5f, glm::vec3(0.0f, 1.0f, 0.0f)), 1e-6f);
        CHECK(held.mood == Mood::Angry);
        CHECK(held.reach.distance == 6.0f);
        CHECK(held.reach.cone == glm::vec2(0.25f, 3.0f));
        CHECK(held.guards == gate);
        CHECK(held.scratch == 0);

        const auto& listed = static_cast<const Itinerary&>(*each->behaviors[1]);
        CHECK(listed.stops == std::vector<float>{1.5f, 2.5f});
        REQUIRE(listed.reaches.size() == 2);
        CHECK(listed.reaches[0].cone == glm::vec2(0.5f, 2.0f));
        CHECK(listed.reaches[1].distance == 4.0f);
        CHECK(listed.lit == std::vector<bool>{true, false, true});
        CHECK(listed.moods == std::vector<Mood>{Mood::Angry, Mood::Calm});
    }
    CHECK(ComponentSerializer::save(read, {resources, places}) == saved);
}

TEST("an asset a behavior names loads with its scene, and a rename of it reaches the field") {
    openProject();
    cookedInProject("assets/sfx/thud.wav", "assets/rock.glb:mesh0");
    World world;
    const EntityId knight = world.scene.createEntity();
    AssetNamer& armed     = addBehavior<AssetNamer>(world.scene, knight);
    armed.thud  = loadAsset<AudioClipAsset>("assets/sfx/thud.wav", world.resources);
    armed.shape = loadAsset<MeshAsset>("assets/rock.glb:mesh0", world.resources);

    const std::string saved = SceneSerializer::saveToString(world.scene, world.resources);
    World loaded;
    REQUIRE(SceneSerializer::loadFromString(saved, loaded.scene, loaded.resources));
    CHECK(static_cast<bool>(loaded.resources.findByName<AudioClipAsset>("assets/sfx/thud.wav")));
    CHECK(static_cast<bool>(loaded.resources.findByName<MeshAsset>("assets/rock.glb:mesh0")));
    const ScriptComponent* script = loaded.scene.tryGet<ScriptComponent>(loaded.scene.liveAt(knight.slot()));
    REQUIRE(script);
    REQUIRE(script->behaviors.size() == 1);
    const auto& back = static_cast<const AssetNamer&>(*script->behaviors[0]);
    CHECK(back.thud == loaded.resources.findByName<AudioClipAsset>("assets/sfx/thud.wav"));
    CHECK(back.shape == loaded.resources.findByName<MeshAsset>("assets/rock.glb:mesh0"));

    loaded.resources.rename(back.thud, "assets/sfx/rap.wav");
    CHECK(propertiesOf(*script, loaded.resources)["thud"] == "assets/sfx/rap.wav");
}

TEST("a behavior's field keeps the name of an asset that is not there, which is reported once, and saves it again") {
    openProject();
    cookedInProject("assets/sfx/bell.wav", "assets/bell.glb:mesh0");
    // Where no table is on disk, nothing loads, and the host says so in place of the load (loadsNothing).
    REQUIRE(AssetFolder::project().save());
    World world;
    const std::string doc = R"({"version": 1, "entities": [{"id": 3, "components": {"Script": {"behaviors": [
        {"type": "AssetNamer", "properties": {"thud": "assets/sfx/gone.wav", "shape": "", "spawns": ""}},
        {"type": "Itinerary", "properties": {"chimes": ["assets/sfx/gone.wav", "", "assets/sfx/bell.wav"]}}]}}}]})";
    REQUIRE(SceneSerializer::loadFromString(doc, world.scene, world.resources));
    CHECK(drainErrorReports().size() == 1u);

    const EntityId id = world.scene.liveAt(3);
    const ScriptComponent& script = world.scene.get<ScriptComponent>(id);
    REQUIRE(script.behaviors.size() == 2);
    const auto& namer = static_cast<const AssetNamer&>(*script.behaviors[0]);
    CHECK(!namer.thud);
    CHECK(namer.thud.missingName.str() == "assets/sfx/gone.wav");
    const auto& trip = static_cast<const Itinerary&>(*script.behaviors[1]);
    REQUIRE(trip.chimes.size() == 3);
    CHECK(trip.chimes[0].missingName.str() == "assets/sfx/gone.wav");
    CHECK(!trip.chimes[1]);
    CHECK(trip.chimes[1].missingName.empty());
    CHECK(static_cast<bool>(trip.chimes[2]));
    CHECK(trip.chimes[2] == world.resources.findByName<AudioClipAsset>("assets/sfx/bell.wav"));

    SceneAssets::EntityAssetRefs refs;
    SceneAssets::collectAssetRefs(world.scene, id, world.resources, refs);
    const std::pair<AssetType, std::string> gone = {AssetType::AudioClip, "assets/sfx/gone.wav"};
    const std::pair<AssetType, std::string> bell = {AssetType::AudioClip, "assets/sfx/bell.wav"};
    const std::vector<std::pair<AssetType, std::string>> named = {gone, gone, bell};
    CHECK(refs.names == named);

    const nlohmann::json saved = saveScript(script, world.resources)["behaviors"];
    CHECK(saved[0]["properties"]["thud"] == "assets/sfx/gone.wav");
    CHECK(saved[1]["properties"]["chimes"] == nlohmann::json({"assets/sfx/gone.wav", "", "assets/sfx/bell.wav"}));
}

TEST("an asset a behavior held as text names loads with its scene, so the module back finds it") {
    openProject();
    cookedInProject("assets/sfx/held.wav", "assets/held.glb:mesh0");
    World world;
    const EntityId knight = world.scene.createEntity();
    ScriptComponent script;
    loadScript(parseJson(R"({"behaviors": [
        {"type": "NobodysBehavior", "properties": {
            "thud": "assets/sfx/held.wav", "deep": {"shapes": ["assets/held.glb:mesh0"]}, "name": "x"
        }}
    ]})"), script, world.resources);
    REQUIRE(script.unknown.size() == 1);
    world.scene.add(knight, std::move(script));

    const std::string saved = SceneSerializer::saveToString(world.scene, world.resources);
    World loaded;
    REQUIRE(SceneSerializer::loadFromString(saved, loaded.scene, loaded.resources));
    CHECK(static_cast<bool>(loaded.resources.findByName<AudioClipAsset>("assets/sfx/held.wav")));
    CHECK(static_cast<bool>(loaded.resources.findByName<MeshAsset>("assets/held.glb:mesh0")));
}

TEST("a behavior no module registered is held as text in its place, written back as it was read, and the rest run") {
    const nlohmann::json script = parseJson(R"({"behaviors": [
        {"type": "HeldBeside", "properties": {"ran": 0}},
        {"type": "NobodysBehavior", "properties": {"aim": [1, 2, 3], "name": "x", "deep": {"on": true}}},
        {"type": "HeldBeside", "properties": {"ran": 5}}
    ]})");
    Game game;
    const EntityId holder = game.scene().createEntity();
    ScriptComponent held;
    loadScript(script, held, game.resources());
    CHECK(held.behaviors.size() == 2);
    CHECK(held.unknown.size() == 1);
    game.scene().add(holder, std::move(held));

    game.run(3);

    const nlohmann::json written = saveScript(game.scene().get<ScriptComponent>(holder), game.resources());
    REQUIRE(written["behaviors"].size() == 3);
    CHECK(written["behaviors"][0]["properties"]["ran"] == 3);
    CHECK(written["behaviors"][1] == script["behaviors"][1]);
    CHECK(written["behaviors"][2]["properties"]["ran"] == 8);
}

TEST("what a behavior cannot read from a file is said once a file, and the rest is read") {
    World world;
    // As saved before some fields, values and types of the game were renamed. Two entities carry each, and each is said once.
    const std::string doc = R"({"version": 1, "entities": [
        {"id": 1, "components": {"Script": {"behaviors": [
            {"type": "TunedFields", "properties": {"speed": 2, "pace": 4, "mood": "Bored", "reach": {"distance": 3, "width": 1}}},
            {"type": "NobodysBehavior"}]}}},
        {"id": 2, "components": {"Script": {"behaviors": [
            {"type": "TunedFields", "properties": {"pace": 5, "mood": "Bored"}},
            {"type": "NobodysBehavior", "properties": {"pace": 6}},
            {"type": "Itinerary", "properties": {
                "stops": 5, "moods": ["Wary", 3, "Asleep"], "reaches": [{"distance": 7, "width": 1}, "far", {"width": 2}]}}]}}}]})";
    REQUIRE(SceneSerializer::loadFromString(doc, world.scene, world.resources));

    std::vector<std::string> notSaidOnce;
    for (const char* line : {
        "Unknown field 'Script.TunedFields.pace'",
        "Unknown field 'Script.TunedFields.reach.width'",
        "Unknown field 'Script.Itinerary.reaches.width'",
        "Unknown value 'Bored' of 'Script.TunedFields.mood'",
        "first on entity 1 ",
        "Unknown value 'Asleep' of 'Script.Itinerary.moods'",
        "names the behavior 'NobodysBehavior', which the game's module does not have",
        "Behavior field 'stops' holds '5' (not a list)",
        "Behavior field 'moods' holds '3' (not a value's name)",
        "Behavior field 'reaches' holds '\"far\"' (not an object)",
    }) {
        if (countInLog(line) != 1) notSaidOnce.push_back(line);
    }
    CHECK(notSaidOnce == std::vector<std::string>{});
    CHECK(countInLog("Unknown field") == 3);
    CHECK(countInLog("Unknown value") == 2);
    CHECK(countInLog("keeping its current value") == 3);

    const ScriptComponent& first = world.scene.get<ScriptComponent>(world.scene.liveAt(1));
    REQUIRE(first.behaviors.size() == 1);
    const auto& tuned = static_cast<const TunedFields&>(*first.behaviors[0]);
    CHECK(tuned.speed == 2.0f);
    CHECK(tuned.reach.distance == 3.0f);
    CHECK(tuned.mood == Mood::Calm);
    const ScriptComponent& second = world.scene.get<ScriptComponent>(world.scene.liveAt(2));
    REQUIRE(second.behaviors.size() == 2);
    const auto& trip = static_cast<const Itinerary&>(*second.behaviors[1]);
    CHECK(trip.stops == Itinerary{}.stops);
    CHECK(trip.moods == std::vector<Mood>{Mood::Wary, Mood::Calm, Mood::Calm});
    REQUIRE(trip.reaches.size() == 3);
    CHECK(trip.reaches[0].distance == 7.0f);
    CHECK(trip.reaches[0].cone == Reach{}.cone);
    CHECK(trip.reaches[1].distance == Reach{}.distance);
}
