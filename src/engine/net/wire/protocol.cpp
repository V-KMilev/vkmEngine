#include "net/wire/protocol.h"

namespace Vkm::Engine {

const char* toString(NetRefusal reason) {
    switch (reason) {
        case NetRefusal::Full:     return "the server is full";
        case NetRefusal::Mismatch: return "a different build or world";
        case NetRefusal::Declined: return "the game declined the connection";
        case NetRefusal::TickRate: return "the server ticks at a different rate";
        default:                   return "no reason given";
    }
}

void writeKind(Network::BitWriter& out, NetMessage kind) {
    out.writeU8(static_cast<uint8_t>(kind));
}

bool readKind(Network::BitReader& in, NetMessage& kind) {
    const uint8_t raw = in.readU8();
    if (in.failed() || raw == 0 || raw >= static_cast<uint8_t>(NetMessage::Count)) return false;
    kind = static_cast<NetMessage>(raw);
    return true;
}

} // namespace Vkm::Engine
