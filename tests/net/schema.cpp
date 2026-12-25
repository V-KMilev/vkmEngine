// The fingerprint of what a build replicates, and how doubles, lists and strings are sent.

#include <cstdint>
#include <string>
#include <vector>

#include "net/player_id.h"
#include "net/wire/schema.h"

#include "harness/check.h"

// One type as two builds might declare it, with the same name on the wire.
namespace WireSchema {

enum class Hue : uint8_t { Red, Green, Count };
enum class HueSwapped : uint8_t { Green, Red, Count };

namespace Floats {
struct Points {
    float points = 0.0f;
};
} // namespace Floats

namespace Doubles {
struct Points {
    double points = 0.0;
};
} // namespace Doubles

namespace Pairs {
struct Points {
    glm::vec2 points = {0.0f, 0.0f};
};
} // namespace Pairs

namespace Ints {
struct Points {
    int32_t points = 0;
};
} // namespace Ints

namespace Counts {
struct Points {
    uint32_t points = 0;
};
} // namespace Counts

namespace Shorts {
struct Points {
    uint16_t points = 0;
};
} // namespace Shorts

namespace Before {
struct Paint {
    Hue hue = Hue::Red;
};
} // namespace Before

namespace After {
struct Paint {
    HueSwapped hue = HueSwapped::Green;
};
} // namespace After

namespace FloatList {
struct Points {
    std::vector<float> points;
};
} // namespace FloatList

namespace IntList {
struct Points {
    std::vector<int32_t> points;
};
} // namespace IntList

struct Goal {
    Vkm::Engine::PlayerId by   = Vkm::Engine::NO_PLAYER;
    int16_t               lead = 0;
};

struct Mark {
    glm::vec3             at = {0.0f, 0.0f, 0.0f};
    Vkm::Engine::EntityId on;
};

struct Marks {
    uint32_t          count = 0;
    std::vector<Mark> latest;
};

} // namespace WireSchema

VKM_REFLECT_BEGIN(::WireSchema::Floats::Points)
    VKM_F(points)
VKM_REFLECT_END()

VKM_REFLECT_BEGIN(::WireSchema::Doubles::Points)
    VKM_F(points)
VKM_REFLECT_END()

VKM_REFLECT_BEGIN(::WireSchema::Pairs::Points)
    VKM_F(points)
VKM_REFLECT_END()

VKM_REFLECT_BEGIN(::WireSchema::Ints::Points)
    VKM_F(points)
VKM_REFLECT_END()

VKM_REFLECT_BEGIN(::WireSchema::Counts::Points)
    VKM_F(points)
VKM_REFLECT_END()

VKM_REFLECT_BEGIN(::WireSchema::Shorts::Points)
    VKM_F(points)
VKM_REFLECT_END()

VKM_ENUM_NAMES(::WireSchema::Hue, "Red", "Green")
VKM_ENUM_NAMES(::WireSchema::HueSwapped, "Green", "Red")

VKM_REFLECT_BEGIN(::WireSchema::Before::Paint)
    VKM_F(hue)
VKM_REFLECT_END()

VKM_REFLECT_BEGIN(::WireSchema::After::Paint)
    VKM_F(hue)
VKM_REFLECT_END()

VKM_REFLECT_BEGIN(::WireSchema::FloatList::Points)
    VKM_F(points)
VKM_REFLECT_END()

VKM_REFLECT_BEGIN(::WireSchema::IntList::Points)
    VKM_F(points)
VKM_REFLECT_END()

VKM_REFLECT_BEGIN(::WireSchema::Goal)
    VKM_F(by)
    VKM_F(lead)
VKM_REFLECT_END()

VKM_REFLECT_BEGIN(::WireSchema::Mark)
    VKM_F(at)
    VKM_F(on)
VKM_REFLECT_END()

VKM_REFLECT_BEGIN(::WireSchema::Marks)
    VKM_F(count)
    VKM_F(latest)
VKM_REFLECT_END()

using namespace Vkm::Engine;
using namespace WireSchema;

namespace {

template <typename T>
uint32_t fingerprintOf() {
    NetSchema::clear();
    NetSchema::replicate<T>();
    return NetSchema::fingerprint();
}

// What the other end reads of a component that names no entity.
template <typename T>
T readElsewhere(const T& sent) {
    std::vector<uint8_t> bytes;
    Vkm::Network::BitWriter writer(bytes, MAX_COMPONENT_BYTES);
    auto noSlot = [](EntityId) { return 0u; };
    Detail::encodeComponent(sent, writer, EntityNamer(noSlot));
    REQUIRE(!writer.overflowed());

    T read;
    Vkm::Network::BitReader reader(bytes.data(), bytes.size());
    auto noEntity = [](uint32_t) { return EntityId{}; };
    Detail::decodeComponent(read, reader, EntityResolver(noEntity));
    CHECK(!reader.failed());
    return read;
}

} // namespace

TEST("a field that changes its kind or an enum that changes its order is another build to the fingerprint") {
    CHECK(fingerprintOf<Floats::Points>() == fingerprintOf<Floats::Points>());
    CHECK(fingerprintOf<Floats::Points>() != fingerprintOf<Ints::Points>());
    CHECK(fingerprintOf<Floats::Points>() != fingerprintOf<Doubles::Points>());
    CHECK(fingerprintOf<Doubles::Points>() != fingerprintOf<Pairs::Points>());
    CHECK(fingerprintOf<Ints::Points>() != fingerprintOf<Counts::Points>());
    CHECK(fingerprintOf<Counts::Points>() != fingerprintOf<Shorts::Points>());
    CHECK(fingerprintOf<Before::Paint>() != fingerprintOf<After::Paint>());
    CHECK(fingerprintOf<FloatList::Points>() != fingerprintOf<Floats::Points>());
    CHECK(fingerprintOf<FloatList::Points>() != fingerprintOf<IntList::Points>());
}

TEST("a replicated type is named on the wire by its reflect block") {
    NetSchema::clear();
    NetSchema::replicate<Floats::Points>();
    NetSchema::replicate<Before::Paint>();
    CHECK(NetSchema::indexOf("Points") == 0);
    CHECK(NetSchema::indexOf("Paint") == 1);
}

TEST("a double field keeps its value to the last bit, as a time of a server that has run for a year needs") {
    const Doubles::Points sent{365.0 * 24.0 * 3600.0 + 1.0 / 60.0};
    CHECK(readElsewhere(sent).points == sent.points);
}

TEST("an integer of 16 bits keeps its value and its sign, as the number of the player who scored") {
    const Goal read = readElsewhere(Goal{65535, -300});
    CHECK(read.by == 65535);
    CHECK(read.lead == -300);
}

TEST("a list field travels element by element, each entity in it named as the two ends call it, and replaces the list held whole") {
    Scene sender;
    Scene receiver;
    const EntityId struck = sender.createEntity();
    const EntityId held   = receiver.createEntity();

    Marks sent;
    sent.count  = 7;
    sent.latest = {{{1.0f, 2.0f, 3.0f}, struck}, {{4.0f, 5.0f, 6.0f}, {}}};
    std::vector<uint8_t> bytes;
    Vkm::Network::BitWriter writer(bytes, MAX_COMPONENT_BYTES);
    auto bySlot = [](EntityId entity) { return entity.slot() + 100; };
    Detail::encodeComponent(sent, writer, EntityNamer(bySlot));
    REQUIRE(!writer.overflowed());

    // Longer than the one sent.
    Marks read;
    read.latest.resize(5);
    Vkm::Network::BitReader reader(bytes.data(), bytes.size());
    auto byName = [&](uint32_t name) { return name == struck.slot() + 100 ? held : EntityId{}; };
    Detail::decodeComponent(read, reader, EntityResolver(byName));
    CHECK(!reader.failed());
    CHECK(read.count == 7u);
    REQUIRE(read.latest.size() == 2u);
    CHECK(read.latest[0].at == glm::vec3(1.0f, 2.0f, 3.0f));
    CHECK(read.latest[0].on == held);
    CHECK(read.latest[1].at == glm::vec3(4.0f, 5.0f, 6.0f));
    CHECK(!read.latest[1].on);
}

TEST("a string past MAX_LIST_ELEMENTS bytes travels cut where a character starts, never inside one") {
    // 254 bytes, then a character of two bytes that crosses the limit.
    const std::string sent = std::string(MAX_LIST_ELEMENTS - 1, 'a') + "\xC3\xA9";
    std::vector<uint8_t> bytes;
    Vkm::Network::BitWriter writer(bytes, MAX_COMPONENT_BYTES);
    auto bySlot = [](EntityId entity) { return entity.slot(); };
    Detail::encodeField(sent, writer, EntityNamer(bySlot));
    REQUIRE(!writer.overflowed());

    std::string read;
    Vkm::Network::BitReader reader(bytes.data(), bytes.size());
    auto none = [](uint32_t) { return EntityId{}; };
    Detail::decodeField(read, reader, EntityResolver(none));
    CHECK(!reader.failed());
    CHECK(read == std::string(MAX_LIST_ELEMENTS - 1, 'a'));
}
