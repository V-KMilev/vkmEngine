// The largest that each part of a packet can be must fit where it goes.

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include <glm/gtc/quaternion.hpp>

#include "vkm_network/bit_stream.h"
#include "vkm_network/link.h"

#include "base/container/slot_allocator.h"
#include "base/fnv1a.h"
#include "ecs/component/net/net_jumps.h"
#include "ecs/component/net/net_spawn.h"
#include "ecs/component/physics/character_controller.h"
#include "ecs/component/physics/ragdoll.h"
#include "ecs/component/physics/rigidbody.h"
#include "ecs/component/scene/transform.h"
#include "ecs/scene.h"
#include "ecs/settings/weather_course.h"
#include "input/input_command.h"
#include "io/project/tick_rate.h"
#include "net/latency/command_packet.h"
#include "net/latency/timing.h"
#include "net/message_bodies.h"
#include "net/replication/silence.h"
#include "net/replication/snapshot.h"
#include "net/wire/codecs.h"
#include "net/wire/project_path.h"
#include "net/wire/protocol.h"
#include "net/wire/quantize.h"
#include "net/wire/schema.h"

#include "harness/check.h"
#include "harness/scratch.h"

// Named, because Clang warns of an unused NAME in an anonymous namespace.
namespace WireRecord {

enum class Kind : uint8_t { First, Second, Count };

struct Part {
    float size = 0.0f;
};

// A field of each kind that a game's component may have.
struct EveryField {
    bool                  open  = true;
    int32_t               count = -3;
    uint32_t              seed  = 7;
    float                 speed = 1.5f;
    double                ends  = 100.25;
    Kind                  kind  = Kind::Second;
    glm::vec2             aim{0.5f, -0.5f};
    glm::quat             turn{0.0f, 1.0f, 0.0f, 0.0f};
    std::string           name  = "red";
    Vkm::Engine::EntityId owner;
    std::vector<Part>     parts{Part{2.0f}, Part{4.0f}};
};

} // namespace WireRecord

VKM_ENUM_NAMES(::WireRecord::Kind, "First", "Second")

VKM_REFLECT_BEGIN(::WireRecord::Part)
    VKM_F(size)
VKM_REFLECT_END()

VKM_REFLECT_BEGIN(::WireRecord::EveryField)
    VKM_F(open)
    VKM_F(count)
    VKM_F(seed)
    VKM_F(speed)
    VKM_F(ends)
    VKM_F(kind)
    VKM_F(aim)
    VKM_F(turn)
    VKM_F(name)
    VKM_F(owner)
    VKM_F(parts)
VKM_REFLECT_END()

using namespace Vkm::Engine;
using namespace Vkm::Network;
using Vkm::Test::countInLog;

namespace {

float carriedPosition(float value) {
    std::vector<uint8_t> bytes;
    BitWriter out(bytes, sizeof(float));
    Quantize::writePosition(out, value);
    BitReader in(bytes.data(), bytes.size());
    return Quantize::readPosition(in);
}

glm::vec3 carriedVelocity(const glm::vec3& value, size_t* bits = nullptr) {
    std::vector<uint8_t> bytes;
    BitWriter out(bytes, sizeof(value));
    Quantize::writeVelocity(out, value);
    if (bits) *bits = out.bitCount();
    BitReader in(bytes.data(), bytes.size());
    return Quantize::readVelocity(in);
}

float carriedSpeed(float value) {
    const glm::vec3 read = carriedVelocity({0.0f, value, 0.0f});
    CHECK(read.x == 0.0f);
    CHECK(read.z == 0.0f);
    return read.y;
}

struct Quantity {
    const char* name;  ///< As the log calls it.
    float       most;
    float       off;   ///< The furthest that it may arrive from what was sent.
    float       (*carried)(float value);
};

constexpr float SPEED_STEP = Quantize::VELOCITY_STEP;

constexpr Quantity QUANTITIES[] = {
    {"coordinate in meters",               Vkm::Physics::MAX_EXTENT, Quantize::POSITION_STEP, carriedPosition},
    {"speed in meters or radians a second", Vkm::Physics::MAX_SPEED, 0.5f * SPEED_STEP,       carriedSpeed},
};

} // namespace

TEST("a position or a speed past the most that the physics has travels as that, and no number as zero") {
    for (const Quantity& each : QUANTITIES) {
        const std::string said = std::string("A replicated ") + each.name;
        for (const float value : {0.0f, 0.01f, SPEED_STEP, -0.5f * SPEED_STEP, 1.2345f, -200.5f, 250.0f, -511.999f, 600.0f, -999.5f, each.most, -each.most}) {
            CHECK_NEAR(each.carried(value), value, each.off);
        }
        CHECK(countInLog(said) == 0);

        CHECK(each.carried(1500.0f) == each.carried(each.most));
        CHECK(each.carried(-2.0e6f) == each.carried(-each.most));
        for (const float value : {INFINITY, -INFINITY, NAN}) CHECK(each.carried(value) == each.carried(0.0f));
        CHECK(countInLog(said + ", 1500, is outside the") == 1);
        CHECK(countInLog(said) == 2);
    }

    const float fastest = Vkm::Physics::MAX_SPEED;
    CHECK(carriedVelocity(glm::vec3(fastest)) == glm::vec3(fastest));
    CHECK(carriedVelocity(glm::vec3(-fastest)) == glm::vec3(-fastest));
    // What stands still stays exactly still, and costs next to nothing.
    size_t none = 0;
    CHECK(carriedVelocity({0.0f, 0.1f * SPEED_STEP, -0.1f * SPEED_STEP}, &none) == glm::vec3(0.0f));
    CHECK(none == 1);
    // Over the longest tick, what the rounding loses moves a body by less than a step of its position.
    CHECK(SPEED_STEP / static_cast<float>(Config::MIN_TICK_RATE) <= Quantize::POSITION_STEP);
}

namespace {

std::vector<InputCommand> widestCommands(uint32_t count) {
    std::vector<InputCommand> commands(count);
    for (uint32_t i = 0; i < count; ++i) {
        InputCommand& command = commands[i];
        command.tick        = i + 1;
        command.pressed     = 1u << (i % MAX_INPUT_ACTIONS);
        command.released    = ~command.pressed;
        command.view        = glm::angleAxis(0.1f * static_cast<float>(i + 1), glm::vec3(0.0f, 1.0f, 0.0f));
        command.payloadSize = static_cast<uint8_t>(MAX_COMMAND_PAYLOAD);
        command.axis.fill(0.5f);
        command.payload.fill(static_cast<uint8_t>(i));
    }
    return commands;
}

std::vector<InputCommand> received(const std::vector<InputCommand>& commands, uint32_t heard) {
    std::vector<uint8_t> payload;
    BitWriter writer(payload, MAX_PAYLOAD);
    writeKind(writer, NetMessage::Command);
    CommandPreamble preamble;
    preamble.worldGeneration = UINT8_MAX;
    preamble.drawnTick       = 1.0e9 + 0.5;
    preamble.write(writer);
    writeCommands(writer, commands, heard, MAX_INPUT_ACTIONS);
    REQUIRE(!writer.overflowed());

    BitReader reader(payload.data(), payload.size());
    NetMessage kind = NetMessage::Snapshot;
    REQUIRE(readKind(reader, kind));
    preamble.read(reader);
    std::vector<InputCommand> read;
    REQUIRE(readCommands(reader, MAX_INPUT_ACTIONS, read));
    return read;
}

bool same(const InputCommand& a, const InputCommand& b) {
    return a.tick == b.tick && a.axis == b.axis && a.pressed == b.pressed && a.released == b.released
        && a.view == b.view && a.payload == b.payload && a.payloadSize == b.payloadSize;
}

} // namespace

TEST("a command packet holds every command the server has not heard, or the newest as far as it has room, each as a client runs it") {
    const uint32_t sent = historyTicks(Config::MAX_TICK_RATE, 1.0f);
    const std::vector<InputCommand> commands = widestCommands(sent);

    const std::vector<InputCommand> three = received(commands, sent - 3);
    REQUIRE(three.size() == 3);
    const std::vector<InputCommand> full = received(commands, 0);
    // Those of the packet before it too, at the highest tick rate.
    CHECK(full.size() >= 2 * Config::MAX_TICK_RATE / static_cast<size_t>(NET_COMMAND_RATE));
    CHECK(full.size() < sent);
    for (const std::vector<InputCommand>& read : {three, full}) {
        for (size_t i = 0; i < read.size(); ++i) {
            const InputCommand& command = commands[sent - read.size() + i];
            CHECK(same(read[i], asSent(command, MAX_INPUT_ACTIONS)));
        }
    }
    CHECK(received(commands, sent).empty());

    // What each has in common with the next takes a bit, so a held key and a still view fill far fewer.
    std::vector<InputCommand> still = commands;
    for (InputCommand& command : still) {
        const uint32_t tick = command.tick;
        command      = InputCommand{};
        command.tick = tick;
    }
    CHECK(received(still, sent - 200).size() == 200);
}

TEST("a command packet whose first command is of tick zero, or says the same as one before it, does not decode") {
    const auto decodes = [](uint32_t tick, bool sameView) {
        std::vector<uint8_t> bytes;
        BitWriter writer(bytes, MAX_PAYLOAD);
        writer.writeBool(true);
        writer.writeU32(tick);
        // No axis and no edge.
        for (uint32_t action = 0; action < MAX_INPUT_ACTIONS; ++action) writer.writeBool(false);
        writer.writeBool(false);
        writer.writeBool(sameView);
        if (!sameView) Quantize::writeRotation(writer, InputCommand{}.view);
        // An empty payload, and the end.
        writer.writeU64(0);
        BitReader reader(bytes.data(), bytes.size());
        std::vector<InputCommand> read;
        return readCommands(reader, MAX_INPUT_ACTIONS, read);
    };
    CHECK(decodes(1, false));
    CHECK(!decodes(0, false));
    CHECK(!decodes(1, true));
}

TEST("the widest NetSpawn, its longest path and every slot named, fits the room one component takes") {
    NetSpawn spawn;
    spawn.prefab      = std::string(NET_PROJECT_PATH_MAX - 5, 'p') + ".json";
    spawn.at.position = glm::vec3(-1.0f, 2.0f, 3.0f);
    spawn.at.rotation = glm::angleAxis(1.0f, glm::vec3(0.0f, 0.0f, 1.0f));
    spawn.at.scale    = glm::vec3(NET_MAX_SCALE);
    for (uint32_t i = 0; i < NET_SPAWN_MAX_SLOTS; ++i) {
        spawn.slots[UINT32_MAX - i] = SlotAllocator::MAX_CLAIMED_INDEX - i;
    }
    REQUIRE(isSayable(spawn));

    std::vector<uint8_t> bytes;
    BitWriter writer(bytes, MAX_COMPONENT_BYTES);
    netEncode(spawn, writer);
    CHECK(!writer.overflowed());
}

TEST("the bytes of each packet are those recorded with the protocol's number, so that a change of the wire raises it") {
    uint64_t bytes = FNV1A_OFFSET_BASIS;
    const auto record = [&bytes](const auto& write) {
        std::vector<uint8_t> packet;
        BitWriter out(packet, MAX_PAYLOAD);
        write(out);
        REQUIRE(!out.overflowed());
        bytes = fnv1a64Bytes(packet.data(), packet.size(), bytes);
    };
    record([](BitWriter& out) { HelloBody{1, 2, 3, 60}.write(out); });
    record([](BitWriter& out) { RefuseBody{NetRefusal::Declined}.write(out); });
    record([](BitWriter& out) { WelcomeBody{1, 2, true}.write(out); });
    record([](BitWriter& out) { WorldBody{1, 2, "scenes/yard.json"}.write(out); });
    record([](BitWriter& out) { SnapshotHeader{1, 2, 3, 4, 5, 6, 7, 1, std::nullopt}.write(out); });
    WeatherSettings rain;
    rain.rain = 0.5f;
    record([&](BitWriter& out) { SnapshotHeader{1, 2, 3, 4, 5, 6, 7, 1, WeatherCourse{{}, rain, 8.0, {9.0, 10.0}, {0.25f, 0.5f, 0.75f, 0.4f, 0.6f}}}.write(out); });
    record([](BitWriter& out) { CommandPreamble{1, 2, 3.5}.write(out); });

    InputCommand command;
    command.tick        = 9;
    command.axis[1]     = -0.5f;
    command.pressed     = 1;
    command.released    = 2;
    command.view        = glm::quat(0.0f, 0.0f, 1.0f, 0.0f);
    command.payload[0]  = 7;
    command.payloadSize = 1;
    record([&](BitWriter& out) { writeCommands(out, {command}, 8, 3); });

    registerEngineNetTypes();
    NetSchema::replicate<WireRecord::EveryField>();
    Scene scene;
    const EntityId first = scene.createEntity(), second = scene.createEntity();
    scene.add(first, Transform{glm::vec3(1.0f, -2.0f, 0.5f), glm::quat(0.0f, 0.0f, 1.0f, 0.0f), glm::vec3(2.0f)});
    scene.add(first, NetSpawn{"prefabs/crate.json", Transform{}, {{4, 9}}, 8});
    scene.add(first, NetJumps{3});
    scene.add(first, WireRecord::EveryField{}).owner = second;
    Rigidbody body;
    body.linearVelocity  = glm::vec3(1.0f, 0.0f, -2.0f);
    body.angularVelocity = glm::vec3(0.0f, 3.0f, 0.0f);
    body.teleports       = 1;
    scene.add(second, Transform{});
    scene.add(second, body);
    CharacterController walker;
    walker.grounded = true;
    scene.add(second, walker);
    scene.add(second, Ragdoll{});
    NetSilenceMap silence;
    silence.build(scene);
    NetBaseline told(2);
    record([&](BitWriter& out) { writeSnapshot(scene, silence, 1, 1, {}, told, out); });
    // What is taken off, and an end.
    scene.remove<Ragdoll>(second);
    scene.destroyEntity(first);
    silence.build(scene);
    record([&](BitWriter& out) { writeSnapshot(scene, silence, 2, 2, {}, told, out); });

    // When the bytes change, raise NET_PROTOCOL and record both.
    CHECK(NET_PROTOCOL == 22);
    CHECK(bytes == 0x6b43504b6284f8adull);
}
