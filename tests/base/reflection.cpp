// A reflect block lists a struct's fields.

#include <string>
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

TEST("a reflected struct is compared and copied by the fields it lists, within a struct, a list and a buffer too, and by no other") {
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

    const ReflectProbe::Lamp from{4.0f, 5, "porch", true};
    ReflectProbe::Lamp into;
    Reflect::copyFields(into, from);
    CHECK(into.brightness == 4.0f);
    CHECK(Reflect::same(into, from));
    CHECK(!into.lit);
}
