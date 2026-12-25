// The largest that each part of a packet can be must fit where it goes.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

#include <glm/gtc/quaternion.hpp>

#include "vkm_network/bit_stream.h"
#include "vkm_network/link.h"

#include "base/container/slot_allocator.h"
#include "base/fnv1a.h"
#include "ecs/component/net/net_spawn.h"
#include "ecs/component/physics/character_controller.h"
#include "ecs/component/physics/ragdoll.h"
#include "ecs/component/physics/rigidbody.h"
#include "ecs/component/scene/transform.h"
#include "ecs/scene.h"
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

TEST("a replicated coordinate travels anywhere a body may be, one past the world as its edge, one no number as zero, each said once") {
    // A coordinate beyond the world arrives as the edge of the wire's range.
    const float world   = Vkm::Physics::MAX_EXTENT;
    const float tests[] = {NAN, 0.0f, 1.2345f, -511.999f, 600.0f, -999.5f, world, 1500.0f, -2.0e6f, INFINITY};
    for (const float value : tests) {
        std::vector<uint8_t> bytes;
        BitWriter out(bytes, sizeof(float));
        Quantize::writePosition(out, value);
        BitReader in(bytes.data(), bytes.size());
        const float expected = std::isfinite(value) ? std::min(std::max(value, -world), world) : 0.0f;
        CHECK(std::abs(Quantize::readPosition(in) - expected) <= Quantize::POSITION_STEP);
    }
    CHECK(countInLog("A replicated coordinate in meters, 1500, is outside the") == 1);
    CHECK(countInLog("outside the") == 1);
    CHECK(countInLog("travels as zero") == 1);
}

TEST("a replicated speed or spin travels up to the physics' fastest, one past it as the fastest, and none as exactly none") {
    const auto carried = [](const glm::vec3& value, size_t* bits = nullptr) {
        std::vector<uint8_t> bytes;
        BitWriter out(bytes, sizeof(value));
        Quantize::writeVelocity(out, value);
        if (bits) *bits = out.bitCount();
        BitReader in(bytes.data(), bytes.size());
        return Quantize::readVelocity(in);
    };
    const float fastest = Vkm::Physics::MAX_SPEED;
    const float step    = Quantize::VELOCITY_STEP;
    // Over the longest tick, what the rounding loses moves a body by less than a step of its position.
    CHECK(step / static_cast<float>(Config::MIN_TICK_RATE) <= Quantize::POSITION_STEP);

    for (const float value : {fastest, -fastest, 250.0f, -200.5f, step, -0.5f * step, 0.01f}) {
        const glm::vec3 read = carried({0.0f, value, 0.0f});
        CHECK_NEAR(read.y, value, 0.5f * step);
        CHECK(read.x == 0.0f);
        CHECK(read.z == 0.0f);
    }
    CHECK(carried(glm::vec3(fastest)) == glm::vec3(fastest));
    CHECK(carried(glm::vec3(-fastest)) == glm::vec3(-fastest));

    size_t none = 0;
    CHECK(carried(glm::vec3(0.0f, 0.1f * step, -0.1f * step), &none) == glm::vec3(0.0f));
    CHECK(none == 1);

    CHECK(countInLog("the wire carries") == 0);
    CHECK(carried({2.0f * fastest, -INFINITY, NAN}) == glm::vec3(fastest, 0.0f, 0.0f));
    CHECK(carried({0.0f, -3.0f * fastest, 0.0f}) == glm::vec3(0.0f, -fastest, 0.0f));
    CHECK(countInLog("A replicated speed in meters or radians a second, 2000, is outside") == 1);
    CHECK(countInLog("the wire carries") == 1);
    CHECK(countInLog("travels as zero") == 1);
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
    record([](BitWriter& out) { SnapshotHeader{1, 2, 3, 4, 5, 6, 1}.write(out); });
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
    scene.add(first, NetSpawn{"prefabs/crate.json", Transform{}, {{4, 9}}});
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
    CHECK(NET_PROTOCOL == 20);
    CHECK(bytes == 0xc843790e9c09212cull);
}
