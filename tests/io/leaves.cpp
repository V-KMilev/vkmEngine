// What a value in a file may be, in a scene's component, a behavior's field and a project's own file.

#include <cstdio>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

#include "ecs/scene.h"
#include "io/json/json_file.h"
#include "io/json/reflect_json.h"
#include "io/scene/scene_serializer.h"
#include "resource/resource_manager.h"
#include "system/script/behavior.h"
#include "system/script/behaviors.h"

#include "harness/check.h"
#include "harness/scratch.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;
using nlohmann::json;

namespace LeafProbe {

struct Leaves {
    glm::vec3   v = {9.0f, 9.0f, 9.0f};
    float       f = 9.0f;
    int         i = 9;
    bool        b = true;
    std::string s = "kept";
    glm::quat   q = {1.0f, 0.0f, 0.0f, 0.0f};
};

class LeafReader : public Behavior<LeafReader> {
    public:
        glm::vec3   v = {9.0f, 9.0f, 9.0f};
        float       f = 9.0f;
        int         i = 9;
        bool        b = true;
        std::string s = "kept";
        glm::quat   q = {1.0f, 0.0f, 0.0f, 0.0f};
};

} // namespace LeafProbe

VKM_REFLECT_BEGIN(::LeafProbe::Leaves)
    VKM_F(v)
    VKM_F(f)
    VKM_F(i)
    VKM_F(b)
    VKM_F(s)
    VKM_F(q)
VKM_REFLECT_END()

VKM_BEHAVIOR(::LeafProbe::LeafReader)
    VKM_F(v)
    VKM_F(f)
    VKM_F(i)
    VKM_F(b)
    VKM_F(s)
    VKM_F(q)
VKM_REFLECT_END()

namespace {

using LeafProbe::LeafReader;
using LeafProbe::Leaves;

// What each reader makes of the same fields.
struct Read {
    std::optional<Leaves> component;  // None where it throws.
    Leaves                behavior;
    json                  saved;      // The behavior's, as its scene writes them.
    Leaves                own;
};

Read readEveryWay(const json& fields) {
    Read result;
    try {
        Leaves component;
        ReflectJson::loadFields(fields, component, ReflectJson::PlainData{});
        result.component = component;
    } catch (const json::exception&) {}
    ReflectJson::fromJson(fields, result.own, "own.json");

    const json doc = {
        {"version", 1},
        {"entities", {{{"id", 1}, {"components", {{"Script", {{"behaviors", {{{"type", "LeafReader"}, {"properties", fields}}}}}}}}}}}
    };
    Scene scene;
    ResourceManager resources;
    REQUIRE(SceneSerializer::loadFromString(doc.dump(), scene, resources));
    const ScriptComponent& script = scene.get<ScriptComponent>(scene.liveAt(1));
    REQUIRE(script.behaviors.size() == 1u);
    const LeafReader* read = dynamic_cast<const LeafReader*>(script.behaviors[0].get());
    REQUIRE(read != nullptr);
    result.behavior  = Leaves{read->v, read->f, read->i, read->b, read->s, read->q};
    const json saved = parseJson(SceneSerializer::saveToString(scene, resources));
    result.saved     = saved["entities"][0]["components"]["Script"]["behaviors"][0]["properties"];
    return result;
}

} // namespace

TEST("a value reads the same in a component, a behavior and an own file, and one of the wrong type is refused") {
    const Read sound = readEveryWay({
        {"v", json::array({1, 2, 3, 4})},
        {"f", 0.25},
        {"i", -7},
        {"b", false},
        {"s", "word"},
        {"q", json::array({0, 1, 0, 0})},
    });
    REQUIRE(sound.component);
    // A quaternion is written with w first.
    CHECK(Reflect::same(*sound.component, Leaves{{1.0f, 2.0f, 3.0f}, 0.25f, -7, false, "word", {0.0f, 1.0f, 0.0f, 0.0f}}));
    CHECK(Reflect::same(*sound.component, sound.behavior));
    CHECK(Reflect::same(*sound.component, sound.own));
    CHECK(sound.saved == ReflectJson::toJson(*sound.component));

    const std::vector<std::pair<std::string, json>> wrong = {
        {"v", json(5)},
        {"v", json::array({1, 2})},
        {"v", json::array({1, "x", 3})},
        {"v", json()},
        {"v", json::array({1e300, 0, 0})},
        {"f", json(true)},
        {"f", json("1")},
        {"f", json(1e300)},
        {"i", json(2.5e10)},
        {"b", json(1)},
        {"s", json(3)},
        {"q", json::array({1, 0, 0})},
    };
    for (const auto& [field, value] : wrong) {
        std::printf("  %s = %s\n", field.c_str(), value.dump().c_str());
        // A valid value for another field, which must still be read.
        json fields = {{field, value}};
        Leaves expected;
        if (field == "s") fields["i"] = expected.i = 4;
        else              fields["s"] = expected.s = "read";

        const int keptBefore  = countInLog("keeping its current value");
        const int wrongBefore = countInLog("wrong type");
        const Read read = readEveryWay(fields);
        CHECK(!read.component);
        CHECK(Reflect::same(read.behavior, expected));
        CHECK(Reflect::same(read.own, expected));
        CHECK(countInLog("keeping its current value") == keptBefore + 1);
        CHECK(countInLog("wrong type") == wrongBefore + 1);
    }
}
