#include "net/message_bodies.h"

#include "base/container/slot_allocator.h"
#include "net/latency/command_packet.h"
#include "net/latency/pacing.h"
#include "net/wire/project_path.h"

namespace Vkm::Engine {

void HelloBody::write(Network::BitWriter& out) const {
    out.writeU32(schema);
    out.writeU64(game);
    out.writeU64(world);
    out.writeU16(tickRate);
}

void HelloBody::read(Network::BitReader& in) {
    schema   = in.readU32();
    game     = in.readU64();
    world    = in.readU64();
    tickRate = in.readU16();
}

void RefuseBody::write(Network::BitWriter& out) const {
    out.writeU8(static_cast<uint8_t>(reason));
}

void RefuseBody::read(Network::BitReader& in) {
    reason = static_cast<NetRefusal>(in.readU8());
}

void WelcomeBody::write(Network::BitWriter& out) const {
    out.writeU16(player);
    out.writeU8(worldGeneration);
    out.writeBool(current);
}

void WelcomeBody::read(Network::BitReader& in) {
    player          = in.readU16();
    worldGeneration = in.readU8();
    current         = in.readBool();
}

void WorldBody::write(Network::BitWriter& out) const {
    out.writeU8(generation);
    out.writeU64(fingerprint);
    writeProjectPath(path, out);
}

void WorldBody::read(Network::BitReader& in) {
    generation  = in.readU8();
    fingerprint = in.readU64();
    path        = readProjectPath(in);
}

void SnapshotHeader::write(Network::BitWriter& out) const {
    out.writeU8(worldGeneration);
    out.writeU8(driveGeneration);
    out.writeBits(slot, SlotAllocator::CLAIMED_INDEX_BITS);
    out.writeBits(ground, SlotAllocator::CLAIMED_INDEX_BITS);
    out.writeU32(serverTick);
    out.writeU32(confirmedTick);
    out.writeU32(heard);
    out.writeBits(lowWater, NET_QUEUE_DEPTH_BITS);
}

void SnapshotHeader::read(Network::BitReader& in) {
    worldGeneration = in.readU8();
    driveGeneration = in.readU8();
    slot            = in.readBits(SlotAllocator::CLAIMED_INDEX_BITS);
    ground          = in.readBits(SlotAllocator::CLAIMED_INDEX_BITS);
    serverTick      = in.readU32();
    confirmedTick   = in.readU32();
    heard           = in.readU32();
    lowWater        = in.readBits(NET_QUEUE_DEPTH_BITS);
}

void CommandPreamble::write(Network::BitWriter& out) const {
    const uint32_t whole = drawnTick > 0.0 ? static_cast<uint32_t>(drawnTick) : 0u;
    const double   past  = drawnTick > 0.0 ? drawnTick - static_cast<double>(whole) : 0.0;
    out.writeU8(worldGeneration);
    out.writeU8(driveGeneration);
    out.writeU32(whole);
    out.writeBits(static_cast<uint32_t>(past * NET_DRAWN_FRACTION_MAX), NET_DRAWN_FRACTION_BITS);
}

void CommandPreamble::read(Network::BitReader& in) {
    worldGeneration = in.readU8();
    driveGeneration = in.readU8();

    const uint32_t whole    = in.readU32();
    const uint32_t fraction = in.readBits(NET_DRAWN_FRACTION_BITS);
    drawnTick = static_cast<double>(whole) + static_cast<double>(fraction) / NET_DRAWN_FRACTION_MAX;
}

} // namespace Vkm::Engine
