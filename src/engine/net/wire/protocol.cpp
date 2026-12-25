#include "net/wire/protocol.h"

namespace Vkm::Engine {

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
