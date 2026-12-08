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
#include "ecs/component/net/net_spawn.h"
#include "input/input_command.h"
#include "io/project/tick_rate.h"
#include "net/latency/command_packet.h"
#include "net/latency/timing.h"
#include "net/message_bodies.h"
#include "net/wire/codecs.h"
#include "net/wire/project_path.h"
#include "net/wire/protocol.h"
#include "net/wire/quantize.h"
#include "net/wire/schema.h"

#include "harness/check.h"
#include "harness/scratch.h"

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
        command = InputCommand{};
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
