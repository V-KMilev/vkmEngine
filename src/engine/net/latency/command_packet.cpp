#include "net/latency/command_packet.h"

#include <algorithm>

#include "vkm_log/assert.h"
#include "vkm_network/link.h"
#include "vkm_network/quantize.h"

#include "io/project/tick_rate.h"
#include "net/wire/protocol.h"
#include "net/wire/quantize.h"

namespace Vkm::Engine {

namespace {

constexpr uint32_t PAYLOAD_SIZE_BITS = bitsFor(MAX_COMMAND_PAYLOAD);  ///< Of a command's payload length.

constexpr size_t WIDEST_COMMAND_BITS = MAX_INPUT_ACTIONS * (1 + NET_AXIS_BITS)
    + 1 + 2 * MAX_INPUT_ACTIONS
    + 1 + Quantize::ROTATION_FIELD_BITS
    + 1 + PAYLOAD_SIZE_BITS + 8 * MAX_COMMAND_PAYLOAD;  ///< As writeCommand() writes it: the axes, the edges, the view and the payload, each with the bits that say whether it is there.

constexpr size_t MORE_BITS = 1;  ///< Says before each command that it follows, and after the last that none does.

constexpr size_t PACKET_BITS = Network::MAX_PAYLOAD * 8;

constexpr size_t MOST_PER_PACKET = static_cast<size_t>(Config::MAX_TICK_RATE / NET_COMMAND_RATE) + 1;  ///< The most ticks between two packets.

// One more, as the headers take less than a command.
static_assert(
    (2 * MOST_PER_PACKET + 1) * WIDEST_COMMAND_BITS <= PACKET_BITS,
    "a packet has room for the commands of the one before it, whatever they hold"
);

// @p newer is the command written before this one, or null. What is the same as in that one takes one bit.
void writeCommand(
    Network::BitWriter& out,
    const InputCommand& command,
    const InputCommand* newer,
    uint32_t actionCount
) {
    for (uint32_t action = 0; action < actionCount; ++action) {
        const uint32_t code  = Network::toSigned(command.axis[action], 1.0f, NET_AXIS_BITS);
        const bool     moved = Network::fromSigned(code, 1.0f, NET_AXIS_BITS) != 0.0f;
        out.writeBool(moved);
        if (moved) out.writeBits(code, NET_AXIS_BITS);
    }

    const bool edges = (command.pressed | command.released) != 0;
    out.writeBool(edges);
    if (edges) {
        out.writeBits(command.pressed, actionCount);
        out.writeBits(command.released, actionCount);
    }

    const bool sameView = newer && newer->view == command.view;
    out.writeBool(sameView);
    if (!sameView) Quantize::writeRotation(out, command.view);

    const uint32_t size    = std::min<uint32_t>(command.payloadSize, MAX_COMMAND_PAYLOAD);
    const bool samePayload = newer && newer->payloadSize == size
        && std::equal(command.payload.begin(), command.payload.begin() + size, newer->payload.begin());
    out.writeBool(samePayload);
    if (!samePayload) {
        out.writeBits(size, PAYLOAD_SIZE_BITS);
        for (uint32_t b = 0; b < size; ++b) out.writeU8(command.payload[b]);
    }
}

// Fills all of @p command but its tick. False when it is malformed, such as one that is the same as none.
bool readCommand(
    Network::BitReader& in,
    InputCommand& command,
    const InputCommand* newer,
    uint32_t actionCount
) {
    for (uint32_t action = 0; action < actionCount; ++action) {
        command.axis[action] = in.readBool()
            ? Network::fromSigned(in.readBits(NET_AXIS_BITS), 1.0f, NET_AXIS_BITS)
            : 0.0f;
    }
    if (in.readBool()) {
        command.pressed  = in.readBits(actionCount);
        command.released = in.readBits(actionCount);
    }

    const bool sameView = in.readBool();
    if (sameView && !newer) return false;
    command.view = sameView ? newer->view : Quantize::readRotation(in);

    const bool samePayload = in.readBool();
    if (samePayload && !newer) return false;
    if (samePayload) {
        command.payload     = newer->payload;
        command.payloadSize = newer->payloadSize;
    } else {
        // The length comes from the network, so it is checked before it indexes anything.
        const uint32_t size = in.readBits(PAYLOAD_SIZE_BITS);
        if (in.failed() || size > MAX_COMMAND_PAYLOAD) return false;
        command.payloadSize = static_cast<uint8_t>(size);
        for (uint32_t b = 0; b < size; ++b) command.payload[b] = in.readU8();
    }
    return !in.failed();
}

} // namespace

void writeCommands(
    Network::BitWriter& out,
    const std::vector<InputCommand>& commands,
    uint32_t heard,
    uint32_t actionCount
) {
    // The newest first, as the oldest are the ones that most packets carried before.
    const InputCommand* newer = nullptr;
    for (auto it = commands.rbegin(); it != commands.rend() && it->tick > heard; ++it) {
        const size_t tickBits = newer ? 0 : 32;
        if (out.bitCount() + MORE_BITS + tickBits + WIDEST_COMMAND_BITS + MORE_BITS > PACKET_BITS) break;

        out.writeBool(true);
        // The reader gives each of the others the tick before the last one's.
        if (!newer) out.writeU32(it->tick);
        writeCommand(out, *it, newer, actionCount);
        newer = &*it;
    }
    out.writeBool(false);
}

bool readCommands(Network::BitReader& in, uint32_t actionCount, std::vector<InputCommand>& out) {
    out.clear();
    while (in.readBool()) {
        const InputCommand* newer = out.empty() ? nullptr : &out.back();
        InputCommand command;
        command.tick = newer ? newer->tick - 1 : in.readU32();
        // The first tick of a world is one.
        if (command.tick == 0 || !readCommand(in, command, newer, actionCount)) return false;
        out.push_back(command);
    }
    std::reverse(out.begin(), out.end());
    return !in.failed();
}

InputCommand asSent(const InputCommand& command, uint32_t actionCount) {
    thread_local std::vector<uint8_t> t_bytes;
    Network::BitWriter writer(t_bytes, Network::MAX_PAYLOAD);
    writeCommand(writer, command, nullptr, actionCount);

    InputCommand sent;
    sent.tick = command.tick;
    Network::BitReader reader(t_bytes.data(), t_bytes.size());
    const bool read = readCommand(reader, sent, nullptr, actionCount);
    VKM_ASSERT(read, "a command reads back as it was written");
    return sent;
}

} // namespace Vkm::Engine
