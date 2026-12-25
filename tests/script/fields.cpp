// What a behavior's reflect block lists is saved, shown and copied.

#include <string>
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
#include "io/scene/prefab.h"
#include "io/scene/scene_serializer.h"
#include "resource/asset/audio_clip_asset.h"
#include "resource/asset/mesh_asset.h"
#include "resource/resource_manager.h"
#include "system/script/behavior.h"
#include "system/script/behavior_field_visitor.h"
#include "system/script/behaviors.h"

#include "harness/check.h"
#include "harness/cooking.h"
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

nlohmann::json propertiesOf(const ScriptComponent& script, const ResourceManager& resources) {
    return ComponentSerializer::save(script, resources)["behaviors"][0]["properties"];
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

TEST("the reflect block's fields are listed for the inspector in order, with their ranges and tips, and no others") {
    TunedFields tuned;
    Lister lister;
    tuned.visitFields(lister);

    const std::vector<std::string> expected = {
        "speed[0..10](How fast it goes)", "lives", "brave", "title", "glowColor(Its glow)", "tint", "facing",
        "mood<Calm/3>", "reach", "{", "distance", "cone", "}",
    };
    CHECK(lister.listed() == expected);
    CHECK(std::string(tuned.typeName()) == "TunedFields");
}

TEST("a behavior's reflected fields are saved, read back and copied, and its own state is not") {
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
    tuned->scratch   = 42;
    written.behaviors.push_back(std::move(tuned));

    ResourceManager resources;
    const nlohmann::json saved = ComponentSerializer::save(written, resources);
    CHECK(saved["behaviors"][0]["type"] == "TunedFields");
    CHECK(saved["behaviors"][0]["properties"]["mood"] == "Angry");
    CHECK(!saved["behaviors"][0]["properties"].contains("scratch"));

    ScriptComponent read;
    ComponentSerializer::load(saved, read, resources);
    REQUIRE(read.behaviors.size() == 1);
    const auto& back = static_cast<const TunedFields&>(*read.behaviors[0]);
    const auto copy  = written.behaviors[0]->clone();
    for (const TunedFields* each : {&back, static_cast<const TunedFields*>(copy.get())}) {
        CHECK(each->speed == 7.5f);
        CHECK(each->lives == 9);
        CHECK(!each->brave);
        CHECK(each->title == "squire");
        CHECK(each->glowColor == glm::vec3(0.0f, 1.0f, 0.25f));
        CHECK(each->tint == glm::vec4(4.0f, 3.0f, 2.0f, 1.0f));
        CHECK_NEAR(each->facing, glm::angleAxis(0.5f, glm::vec3(0.0f, 1.0f, 0.0f)), 1e-6f);
        CHECK(each->mood == Mood::Angry);
        CHECK(each->reach.distance == 6.0f);
        CHECK(each->reach.cone == glm::vec2(0.25f, 3.0f));
        CHECK(each->scratch == 0);
    }
    CHECK(propertiesOf(read, resources) == saved["behaviors"][0]["properties"]);
}

TEST("an asset a behavior names loads with its scene as its kind") {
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
}

TEST("a prefab a behavior names stays a path, and the assets a spawn of it uses load with the scene") {
    openProject();
    cookedInProject("assets/sfx/boom.wav", "assets/shard.glb:mesh0");
    World author;
    const EntityId boom = author.scene.createEntity();
    const AudioClipHandle blast = loadAsset<AudioClipAsset>("assets/sfx/boom.wav", author.resources);
    REQUIRE(blast);
    addBehavior<AssetNamer>(author.scene, boom).thud = blast;
    REQUIRE(Prefab::save(author.scene, boom, "prefabs/boom.json", author.resources));

    World world;
    const std::string doc = R"({"version": 1, "entities": [{"id": 3, "components": {"Script": {"behaviors": [
        {"type": "AssetNamer", "properties": {"thud": "", "shape": "", "spawns": "prefabs/boom.json"}}]}}}]})";
    REQUIRE(SceneSerializer::loadFromString(doc, world.scene, world.resources));
    CHECK(static_cast<bool>(world.resources.findByName<AudioClipAsset>("assets/sfx/boom.wav")));
    CHECK(world.scene.entityCount() == 1u);
    const ScriptComponent& script = world.scene.get<ScriptComponent>(world.scene.liveAt(3));
    REQUIRE(script.behaviors.size() == 1);
    CHECK(static_cast<const AssetNamer&>(*script.behaviors[0]).spawns.path == "prefabs/boom.json");
}

TEST("a behavior's asset field nothing serves keeps its name, is reported, and is written back on the next save") {
    // As the editor opens it: where nothing loads, the host has said so once instead (loadsNothing).
    openCookingProject();
    World world;
    const std::string doc = R"({"version": 1, "entities": [{"id": 3, "components": {"Script": {"behaviors": [
        {"type": "AssetNamer", "properties": {"thud": "assets/sfx/gone.wav", "shape": "", "spawns": ""}}]}}}]})";
    REQUIRE(SceneSerializer::loadFromString(doc, world.scene, world.resources));
    CHECK(drainErrorReports().size() == 1u);

    const ScriptComponent& script = world.scene.get<ScriptComponent>(world.scene.liveAt(3));
    REQUIRE(script.behaviors.size() == 1);
    const auto& namer = static_cast<const AssetNamer&>(*script.behaviors[0]);
    CHECK(!namer.thud);
    CHECK(namer.thud.missingName.str() == "assets/sfx/gone.wav");
    CHECK(propertiesOf(script, world.resources)["thud"] == "assets/sfx/gone.wav");
}

TEST("a behavior's asset field is saved under its asset's name, so a rename reaches it") {
    openProject();
    cookedInProject("assets/sfx/knock.wav", "assets/stone.glb:mesh0");
    World world;
    const std::string doc = R"({"version": 1, "entities": [{"id": 3, "components": {"Script": {"behaviors": [
        {"type": "AssetNamer", "properties": {"thud": "assets/sfx/knock.wav", "shape": "", "spawns": ""}}]}}}]})";
    REQUIRE(SceneSerializer::loadFromString(doc, world.scene, world.resources));
    const AudioClipHandle knock = world.resources.findByName<AudioClipAsset>("assets/sfx/knock.wav");
    REQUIRE(knock);

    world.resources.rename(knock, "assets/sfx/rap.wav");
    const nlohmann::json saved = parseJson(
        SceneSerializer::saveToString(world.scene, world.resources)
    );
    const nlohmann::json& behavior = saved["entities"][0]["components"]["Script"]["behaviors"][0];
    CHECK(behavior["properties"]["thud"] == "assets/sfx/rap.wav");
}

TEST("an asset a behavior held as text names loads with its scene, so the module back finds it") {
    openProject();
    cookedInProject("assets/sfx/held.wav", "assets/held.glb:mesh0");
    World world;
    const EntityId knight = world.scene.createEntity();
    ScriptComponent script;
    ComponentSerializer::load(parseJson(R"({"behaviors": [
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
    ComponentSerializer::load(script, held, game.resources());
    CHECK(held.behaviors.size() == 2);
    CHECK(held.unknown.size() == 1);
    game.scene().add(holder, std::move(held));

    game.run(3);

    const nlohmann::json written = ComponentSerializer::save(
        game.scene().get<ScriptComponent>(holder),
        game.resources()
    );
    REQUIRE(written["behaviors"].size() == 3);
    CHECK(written["behaviors"][0]["properties"]["ran"] == 3);
    CHECK(written["behaviors"][1] == script["behaviors"][1]);
    CHECK(written["behaviors"][2]["properties"]["ran"] == 8);
}

TEST("a behavior's key no field of its type reads is warned of once a file, and one no module registers is named with the file") {
    World world;
    // Saved before a field was renamed and a struct's field removed. Two entities carry the old keys and the missing behavior, and each is named once.
    const std::string doc = R"({"version": 1, "entities": [
        {"id": 1, "components": {"Script": {"behaviors": [{"type": "TunedFields",
            "properties": {"speed": 2, "pace": 4, "reach": {"distance": 3, "width": 1}}}, {"type": "NobodysBehavior"}]}}},
        {"id": 2, "components": {"Script": {"behaviors": [
            {"type": "TunedFields", "properties": {"pace": 5}},
            {"type": "NobodysBehavior", "properties": {"pace": 6}}]}}}]})";
    REQUIRE(SceneSerializer::loadFromString(doc, world.scene, world.resources));
    CHECK(countInLog("Unknown field 'Script.TunedFields.pace'") == 1);
    CHECK(countInLog("Unknown field 'Script.TunedFields.reach.width'") == 1);
    CHECK(countInLog("Unknown field") == 2);
    CHECK(countInLog("names the behavior 'NobodysBehavior', which the game's module does not have") == 1);

    const ScriptComponent& read = world.scene.get<ScriptComponent>(world.scene.liveAt(1));
    REQUIRE(read.behaviors.size() == 1);
    CHECK(static_cast<const TunedFields&>(*read.behaviors[0]).speed == 2.0f);
    CHECK(static_cast<const TunedFields&>(*read.behaviors[0]).reach.distance == 3.0f);
}

TEST("a value that a behavior's enum does not have is said once a file, with its field and the first entity, and reads as the default") {
    World world;
    const std::string doc = R"({"version": 1, "entities": [
        {"id": 4, "components": {"Script": {"behaviors": [{"type": "TunedFields", "properties": {"mood": "Bored", "lives": 5}}]}}},
        {"id": 6, "components": {"Script": {"behaviors": [
            {"type": "TunedFields", "properties": {"mood": "Bored"}},
            {"type": "Itinerary", "properties": {"moods": ["Wary", "Asleep"]}}]}}}]})";
    REQUIRE(SceneSerializer::loadFromString(doc, world.scene, world.resources));
    CHECK(countInLog("Unknown value 'Bored' of 'Script.TunedFields.mood'") == 1);
    CHECK(countInLog("first on entity 4") == 1);
    CHECK(countInLog("Unknown value 'Asleep' of 'Script.Itinerary.moods'") == 1);
    CHECK(countInLog("Unknown value") == 2);
    CHECK(countInLog("keeping its current value") == 0);

    const ScriptComponent& first = world.scene.get<ScriptComponent>(world.scene.liveAt(4));
    REQUIRE(first.behaviors.size() == 1);
    CHECK(static_cast<const TunedFields&>(*first.behaviors[0]).mood == Mood::Calm);
    CHECK(static_cast<const TunedFields&>(*first.behaviors[0]).lives == 5);
    const ScriptComponent& second = world.scene.get<ScriptComponent>(world.scene.liveAt(6));
    REQUIRE(second.behaviors.size() == 2);
    CHECK(static_cast<const Itinerary&>(*second.behaviors[1]).moods == std::vector<Mood>{Mood::Wary, Mood::Calm});
}

TEST("a list's elements are visited as fields of their own, with the list's range and tip, between its two calls") {
    Itinerary trip;
    trip.stops   = {1.0f, 2.0f};
    trip.reaches = {Reach{}};
    trip.lit     = {true};
    trip.moods   = {};
    Lister lister;
    trip.visitFields(lister);

    const std::vector<std::string> expected = {
        "stops[0..10](Where it stops)", "[", "stops[0..10](Where it stops)", "stops[0..10](Where it stops)", "]",
        "reaches", "[", "reaches", "{", "distance", "cone", "}", "]",
        "lit", "[", "lit", "]",
        "moods", "[", "]",
        "chimes", "[", "]",
    };
    CHECK(lister.listed() == expected);
}

TEST("a behavior's lists are saved as a component's are, read back whole in place of what they held, and copied") {
    ScriptComponent written;
    auto trip = std::make_unique<Itinerary>();
    trip->stops   = {1.5f, 2.5f};
    trip->reaches = {Reach{1.0f, {0.5f, 2.0f}}, Reach{4.0f, {1.0f, 1.0f}}};
    trip->lit     = {true, false, true};
    trip->moods   = {Mood::Angry, Mood::Calm};
    const std::vector<Reach> reaches = trip->reaches;
    written.behaviors.push_back(std::move(trip));

    ResourceManager resources;
    const nlohmann::json saved = propertiesOf(written, resources);
    CHECK(saved["stops"] == nlohmann::json({1.5f, 2.5f}));
    CHECK(saved["reaches"] == ReflectJson::valueToJson(reaches, ReflectJson::PlainData{}));
    CHECK(saved["lit"] == nlohmann::json({true, false, true}));
    CHECK(saved["moods"] == nlohmann::json({"Angry", "Calm"}));

    ScriptComponent read;
    ComponentSerializer::load(ComponentSerializer::save(written, resources), read, resources);
    REQUIRE(read.behaviors.size() == 1);
    const auto copy = written.behaviors[0]->clone();
    for (const BehaviorBase* each : {read.behaviors[0].get(), copy.get()}) {
        const auto& back = static_cast<const Itinerary&>(*each);
        CHECK(back.stops == std::vector<float>{1.5f, 2.5f});
        REQUIRE(back.reaches.size() == 2);
        CHECK(back.reaches[0].cone == glm::vec2(0.5f, 2.0f));
        CHECK(back.reaches[1].distance == 4.0f);
        CHECK(back.lit == std::vector<bool>{true, false, true});
        CHECK(back.moods == std::vector<Mood>{Mood::Angry, Mood::Calm});
    }
    CHECK(propertiesOf(read, resources) == saved);
}

TEST("a list read replaces the one held, with an element of the wrong type at its default, and one held as something else is kept") {
    ResourceManager resources;
    ScriptComponent read;
    ComponentSerializer::load(parseJson(R"({"behaviors": [{"type": "Itinerary", "properties": {
        "stops": 5, "moods": ["Wary", 3], "reaches": [{"distance": 7}, "far"]
    }}]})"), read, resources);
    REQUIRE(read.behaviors.size() == 1);
    const auto& trip = static_cast<const Itinerary&>(*read.behaviors[0]);
    CHECK(trip.stops == Itinerary{}.stops);
    CHECK(countInLog("Behavior field 'stops' holds '5' (not a list)") == 1);
    CHECK(trip.moods == std::vector<Mood>{Mood::Wary, Mood::Calm});
    CHECK(countInLog("Behavior field 'moods' holds '3' (not a value's name)") == 1);
    REQUIRE(trip.reaches.size() == 2);
    CHECK(trip.reaches[0].distance == 7.0f);
    CHECK(trip.reaches[0].cone == Reach{}.cone);
    CHECK(trip.reaches[1].distance == Reach{}.distance);
    CHECK(countInLog("Behavior field 'reaches' holds '\"far\"' (not an object)") == 1);
}

TEST("the assets a behavior's list names load with its scene and are its entity's, and a name nothing serves stays in its place") {
    openProject();
    cookedInProject("assets/sfx/bell.wav", "assets/bell.glb:mesh0");
    World world;
    const std::string doc = R"({"version": 1, "entities": [{"id": 3, "components": {"Script": {"behaviors": [
        {"type": "Itinerary", "properties": {"chimes": ["assets/sfx/gone.wav", "", "assets/sfx/bell.wav"]}}]}}}]})";
    REQUIRE(SceneSerializer::loadFromString(doc, world.scene, world.resources));
    // Whether the one nothing serves is reported is the loader's matter, not the list's.
    drainErrorReports();

    const EntityId id = world.scene.liveAt(3);
    const ScriptComponent& script = world.scene.get<ScriptComponent>(id);
    REQUIRE(script.behaviors.size() == 1);
    const auto& trip = static_cast<const Itinerary&>(*script.behaviors[0]);
    REQUIRE(trip.chimes.size() == 3);
    CHECK(trip.chimes[0].missingName.str() == "assets/sfx/gone.wav");
    CHECK(!trip.chimes[1]);
    CHECK(trip.chimes[1].missingName.empty());
    CHECK(trip.chimes[2] == world.resources.findByName<AudioClipAsset>("assets/sfx/bell.wav"));
    CHECK(static_cast<bool>(trip.chimes[2]));

    SceneAssets::EntityAssetRefs refs;
    SceneAssets::collectAssetRefs(world.scene, id, world.resources, refs);
    const std::vector<std::pair<AssetType, std::string>> named = {
        {AssetType::AudioClip, "assets/sfx/gone.wav"}, {AssetType::AudioClip, "assets/sfx/bell.wav"},
    };
    CHECK(refs.names == named);
    CHECK(propertiesOf(script, world.resources)["chimes"] == nlohmann::json({"assets/sfx/gone.wav", "", "assets/sfx/bell.wav"}));
}

TEST("a key no field reads inside a behavior's list is warned of, even where the behavior's own list is empty") {
    World world;
    const std::string doc = R"({"version": 1, "entities": [{"id": 1, "components": {"Script": {"behaviors": [
        {"type": "Itinerary", "properties": {"reaches": [{"distance": 3, "width": 1}, {"width": 2}]}}]}}}]})";
    REQUIRE(SceneSerializer::loadFromString(doc, world.scene, world.resources));
    CHECK(countInLog("Unknown field 'Script.Itinerary.reaches.width'") == 1);
    CHECK(countInLog("Unknown field") == 1);
}
