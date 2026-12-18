#define VKM_LOG_CATEGORY "NET"

#include "net/wire/schema.h"

#include <string_view>

#include "vkm_log/logger.h"

#include "base/fnv1a.h"
#include "input/input_command.h"
#include "net/wire/protocol.h"
#include "net/wire/quantize.h"

namespace Vkm::Engine {

namespace {

thread_local std::vector<uint8_t> t_scratch[2];

} // namespace

namespace Detail {

std::vector<uint8_t>& wireScratch(bool second) {
    return t_scratch[second ? 1 : 0];
}

} // namespace Detail

namespace {

// Two builds with the same types can still write them differently, with another position step for example.
uint32_t foldWireLayout(uint32_t hash) {
    const float scales[] = {
        Quantize::POSITION_STEP,
        Quantize::WORLD_EXTENT,
        Quantize::MAX_SPEED,
        NET_MAX_SCALE
    };
    const uint32_t widths[] = {
        Quantize::ROTATION_BITS,
        Quantize::VELOCITY_BITS,
        NET_AXIS_BITS,
        MAX_INPUT_ACTIONS
    };
    hash = fnv1a32(std::string_view(reinterpret_cast<const char*>(scales), sizeof(scales)), hash);
    return fnv1a32(std::string_view(reinterpret_cast<const char*>(widths), sizeof(widths)), hash);
}

// Made on first use, so it is there even for a type that registers while the statics of other files are made.
std::vector<NetType>& registered() {
    static std::vector<NetType> s_types;
    return s_types;
}

} // namespace

namespace Detail {

void addType(NetType type) {
    std::vector<NetType>& types = registered();
    if (types.size() >= NetSchema::MAX_TYPES) {
        LOG_ERROR(
            "'%s' is the %zu'th replicated type and a snapshot's mask holds %zu; it is not registered",
            type.name.c_str(),
            types.size() + 1,
            NetSchema::MAX_TYPES
        );
        return;
    }
    if (NetSchema::indexOf(type.name) >= 0) {
        LOG_ERROR("two component types registered as '%s'; the second is ignored", type.name.c_str());
        return;
    }
    types.push_back(std::move(type));
}

} // namespace Detail

namespace NetSchema {

const std::vector<NetType>& types() {
    return registered();
}

int indexOf(std::string_view name) {
    const std::vector<NetType>& types = registered();
    for (size_t i = 0; i < types.size(); ++i) {
        if (types[i].name == name) return static_cast<int>(i);
    }
    return -1;
}

uint32_t fingerprint() {
    uint32_t hash = foldWireLayout(FNV1A32_OFFSET_BASIS);
    for (const NetType& type : registered()) {
        hash = fnv1a32(type.name, hash);
        // A zero byte ends each name, so that names cut at another place do not give the same number.
        hash = fnv1a32(std::string_view("", 1), hash);
        hash = fnv1a32(type.layout, hash);
    }
    return hash;
}

std::string describe() {
    const std::vector<NetType>& types = registered();
    std::string text;
    for (size_t i = 0; i < types.size(); ++i) {
        if (i > 0) text += ", ";
        text += types[i].name;
    }
    return text.empty() ? "nothing" : text;
}

void clear() {
    registered().clear();
}

} // namespace NetSchema

} // namespace Vkm::Engine
