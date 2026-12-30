#include "net/message_bodies.h"

#include <algorithm>
#include <cmath>

#include "base/container/slot_allocator.h"
#include "base/reflect/field_count.h"
#include "net/latency/command_packet.h"
#include "net/latency/pacing.h"
#include "net/wire/project_path.h"
#include "net/wire/schema.h"

namespace Vkm::Engine {

namespace {

static_assert(Reflect::FIELD_COUNT<WeatherGround> == 5, "a value added to WeatherGround goes in writeCourse and in readCourse");

// A course names no entity.
void writeCourse(const WeatherCourse& course, Network::BitWriter& out) {
    auto none = [](EntityId) { return 0u; };
    Detail::encodeComponent(course.from, out, EntityNamer(none));
    Detail::encodeComponent(course.to, out, EntityNamer(none));
    for (const double value : {course.start, course.travel.x, course.travel.y}) out.writeF64(value);
    for (const float value : {course.ground.wet, course.ground.pools, course.ground.snow, course.ground.deep, course.ground.ice}) out.writeF32(value);
}

bool readCourse(WeatherCourse& course, Network::BitReader& in) {
    auto none  = [](uint32_t) { return EntityId{}; };
    bool sound = Detail::decodeField(course.from, in, EntityResolver(none));
    sound = Detail::decodeField(course.to, in, EntityResolver(none)) && sound;
    for (double* value : {&course.start, &course.travel.x, &course.travel.y}) {
        *value = in.readF64();
        sound = std::isfinite(*value) && sound;
    }
    for (float* value : {&course.ground.wet, &course.ground.pools, &course.ground.snow, &course.ground.deep, &course.ground.ice}) {
        *value = in.readF32();
        sound = std::isfinite(*value) && sound;
        *value = std::clamp(*value, 0.0f, value == &course.ground.deep ? WeatherSettings::DEEPEST_SNOW : 1.0f);
    }
    course.from.limit();
    course.to.limit();
    return sound;
}

} // namespace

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
    out.writeBool(weather.has_value());
    if (weather) writeCourse(*weather, out);
}

bool SnapshotHeader::read(Network::BitReader& in) {
    worldGeneration = in.readU8();
    driveGeneration = in.readU8();
    slot            = in.readBits(SlotAllocator::CLAIMED_INDEX_BITS);
    ground          = in.readBits(SlotAllocator::CLAIMED_INDEX_BITS);
    serverTick      = in.readU32();
    confirmedTick   = in.readU32();
    heard           = in.readU32();
    lowWater        = in.readBits(NET_QUEUE_DEPTH_BITS);
    weather.reset();
    return !in.readBool() || readCourse(weather.emplace(), in);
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
