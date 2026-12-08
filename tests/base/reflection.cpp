// A reflect block lists a struct's fields.

#include <string>
#include <string_view>
#include <vector>

#include "base/reflect/reflect.h"

#include "harness/check.h"

namespace ReflectProbe {

struct Lamp {
    float       brightness = 1.0f;
    int         bulbs      = 2;
    std::string label;
    bool        lit        = false;
};

struct Room {
    Lamp              ceiling;
    std::vector<Lamp> lamps;
    char              door[8] = "oak";
};

} // namespace ReflectProbe

VKM_REFLECT_BEGIN(::ReflectProbe::Lamp)
    VKM_F(brightness, 0.0f, 10.0f, "How bright")
    VKM_F(bulbs, "How many")
    VKM_F(label)
VKM_REFLECT_END()

VKM_REFLECT_BEGIN(::ReflectProbe::Room)
    VKM_F(ceiling)
    VKM_F(lamps)
    VKM_F(door)
VKM_REFLECT_END()

namespace Reflect = Vkm::Engine::Reflect;

TEST("a reflected struct lists its fields in order, by name, with their ranges and tips, and no others") {
    CHECK(std::string_view(Reflect::Traits<ReflectProbe::Lamp>::NAME) == "Lamp");
    CHECK(Reflect::IS_REFLECTED<ReflectProbe::Lamp>);
    CHECK(!Reflect::IS_REFLECTED<int>);

    ReflectProbe::Lamp lamp;
    std::vector<std::string> names;
    Reflect::forEachField(lamp, [&](std::string_view name, auto& value) {
        names.emplace_back(name);
        using V = std::decay_t<decltype(value)>;
        if constexpr (std::is_same_v<V, float>) value = 4.5f;
        if constexpr (std::is_same_v<V, int>) value = 7;
        if constexpr (std::is_same_v<V, std::string>) value = "porch";
    });
    // `lit` has no line in the block.
    CHECK(names == std::vector<std::string>{"brightness", "bulbs", "label"});
    CHECK(lamp.brightness == 4.5f);
    CHECK(lamp.bulbs == 7);
    CHECK(lamp.label == "porch");

    constexpr auto fields = Reflect::Traits<ReflectProbe::Lamp>::fields();
    CHECK(std::get<0>(fields).min == 0.0f);
    CHECK(std::get<0>(fields).max == 10.0f);
    CHECK(std::string_view(std::get<0>(fields).tip) == "How bright");
    CHECK(std::get<1>(fields).min == std::get<1>(fields).max);
    CHECK(std::string_view(std::get<1>(fields).tip) == "How many");
    CHECK(std::get<2>(fields).tip == nullptr);
}

TEST("two reflected structs are the same when every listed field is, in a struct within, in each item of a list and in a buffer, and an unlisted one does not count") {
    const ReflectProbe::Room room{{}, {{1.0f, 2, "porch", false}, {3.0f, 1, "stair", false}}, "oak"};
    ReflectProbe::Room other = room;
    other.ceiling.lit  = true;
    other.lamps[0].lit = true;
    CHECK(Reflect::same(room, other));

    other               = room;
    other.ceiling.bulbs = 3;
    CHECK(!Reflect::same(room, other));
    other                = room;
    other.lamps[1].label = "attic";
    CHECK(!Reflect::same(room, other));
    other = room;
    other.lamps.pop_back();
    CHECK(!Reflect::same(room, other));
    CHECK(!Reflect::same(other, room));
    other         = room;
    other.door[2] = 'r';
    CHECK(!Reflect::same(room, other));
}

TEST("copying a reflected struct's fields takes those it lists and leaves the others") {
    const ReflectProbe::Lamp from{4.0f, 5, "porch", true};
    ReflectProbe::Lamp into;
    Reflect::copyFields(into, from);
    CHECK(Reflect::same(into, from));
    CHECK(into.brightness == 4.0f);
    CHECK(!into.lit);
}
