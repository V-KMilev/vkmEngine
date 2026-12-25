#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include "vkm_network/bit_stream.h"

#include "base/reflect/reflect.h"
#include "base/reflect/enum_names.h"
#include "base/utf8.h"
#include "ecs/scene.h"
#include "io/scene/entity_mapping.h"

namespace Vkm::Engine {

inline constexpr uint32_t MAX_COMPONENT_BYTES = 512;  ///< The most bytes that one component of one entity may take in a snapshot. A larger one is left out and logged. The largest NetSpawn fits (tests/net/packets.cpp).
inline constexpr size_t   MAX_LIST_ELEMENTS   = 255;  ///< The most elements of a list field, or bytes of a string, that are sent. The rest is cut off, a string between two characters.

namespace Detail {

/**
 * @brief Give one of the two buffers that sameOnWire() encodes into on this thread.
 *
 * @param second Which of the two.
 * @return The buffer, kept for its capacity.
 */
std::vector<uint8_t>& wireScratch(bool second);

/// Whether T has a codec of its own (netEncode), found here or by argument-dependent lookup.
template<typename T, typename = void>
inline constexpr bool HAS_OWN_CODEC = false;

template<typename T>
inline constexpr bool HAS_OWN_CODEC<
    T,
    std::void_t<decltype(netEncode(std::declval<const T&>(), std::declval<Network::BitWriter&>()))>
> = true;

/// How many floats a vector or quaternion field is sent as; zero for any other type.
template<typename V>
inline constexpr int FLOATS = 0;
template<> inline constexpr int FLOATS<glm::vec2> = 2;
template<> inline constexpr int FLOATS<glm::vec3> = 3;
template<> inline constexpr int FLOATS<glm::vec4> = 4;
template<> inline constexpr int FLOATS<glm::quat> = 4;

/**
 * @brief Write one field of a type that is sent field by field.
 *
 * @tparam V A float, a double, an integer of 16 or 32 bits, a bool, an enum with VKM_ENUM_NAMES, a glm vector or quaternion, a string, an EntityId, a reflected struct, or a std::vector of one of these except bool.
 * @param name Gives the slot that the writing end has an EntityId at.
 */
template<typename V>
void encodeField(const V& value, Network::BitWriter& out, const EntityNamer& name) {
    if constexpr (std::is_same_v<V, bool>) {
        out.writeBool(value);
    } else if constexpr (std::is_same_v<V, float>) {
        out.writeF32(value);
    } else if constexpr (std::is_same_v<V, double>) {
        out.writeF64(value);
    } else if constexpr (std::is_integral_v<V> && sizeof(V) == 2) {
        out.writeU16(static_cast<uint16_t>(value));
    } else if constexpr (std::is_integral_v<V> && sizeof(V) == 4) {
        out.writeU32(static_cast<uint32_t>(value));
    } else if constexpr (std::is_enum_v<V>) {
        static_assert(Reflect::HAS_ENUM_NAMES<V>, "an enum field travels as its index: VKM_ENUM_NAMES it");
        out.writeU8(static_cast<uint8_t>(value));
    } else if constexpr (FLOATS<V> > 0) {
        for (int i = 0; i < FLOATS<V>; ++i) out.writeF32(value[i]);
    } else if constexpr (std::is_same_v<V, std::string>) {
        const size_t length = Utf8::fittingPrefix(value, MAX_LIST_ELEMENTS);
        out.writeU8(static_cast<uint8_t>(length));
        for (size_t i = 0; i < length; ++i) out.writeU8(static_cast<uint8_t>(value[i]));
    } else if constexpr (std::is_same_v<V, EntityId>) {
        out.writeU32(name(value));
    } else if constexpr (Reflect::IsVector<V>::value) {
        static_assert(
            !std::is_same_v<V, std::vector<bool>>,
            "a std::vector<bool> has no wire form: its elements are bits, not bools; list a struct or an int"
        );
        const size_t count = std::min(value.size(), MAX_LIST_ELEMENTS);
        out.writeU8(static_cast<uint8_t>(count));
        for (size_t i = 0; i < count; ++i) encodeField(value[i], out, name);
    } else if constexpr (Reflect::IS_REFLECTED<V>) {
        Reflect::forEachField(value, [&](std::string_view, const auto& field) {
            encodeField(field, out, name);
        });
    } else {
        static_assert(
            Reflect::DEPENDENT_FALSE<V>,
            "this field has no wire form: use a type that encodeField names, or give the component a codec"
        );
    }
}

/**
 * @brief Read one field that encodeField() wrote.
 *
 * @p resolve turns an entity's slot into an EntityId. An enum value that this build does not know leaves the field as it was.
 *
 * @return False for an enum value that this build does not know, a number that is not finite, or text that is not UTF-8. A component is taken all the same, a message is not (PlayerMessageEvent::as).
 */
template<typename V>
bool decodeField(V& value, Network::BitReader& in, const EntityResolver& resolve) {
    bool valid = true;
    if constexpr (std::is_same_v<V, bool>) {
        value = in.readBool();
    } else if constexpr (std::is_same_v<V, float>) {
        value = in.readF32();
        valid = std::isfinite(value);
    } else if constexpr (std::is_same_v<V, double>) {
        value = in.readF64();
        valid = std::isfinite(value);
    } else if constexpr (std::is_integral_v<V> && sizeof(V) == 2) {
        value = static_cast<V>(in.readU16());
    } else if constexpr (std::is_integral_v<V> && sizeof(V) == 4) {
        value = static_cast<V>(in.readU32());
    } else if constexpr (std::is_enum_v<V>) {
        const uint8_t index = in.readU8();
        valid = index < Reflect::EnumNames<V>::count;
        if (valid) value = static_cast<V>(index);
    } else if constexpr (FLOATS<V> > 0) {
        for (int i = 0; i < FLOATS<V>; ++i) {
            value[i] = in.readF32();
            valid    = std::isfinite(value[i]) && valid;
        }
    } else if constexpr (std::is_same_v<V, std::string>) {
        value.resize(in.readU8());
        for (char& c : value) c = static_cast<char>(in.readU8());
        valid = Utf8::isValid(value);
    } else if constexpr (std::is_same_v<V, EntityId>) {
        value = resolve(in.readU32());
    } else if constexpr (Reflect::IsVector<V>::value) {
        value.resize(in.readU8());
        for (auto& element : value) valid = decodeField(element, in, resolve) && valid;
    } else if constexpr (Reflect::IS_REFLECTED<V>) {
        Reflect::forEachField(value, [&](std::string_view, auto& field) {
            valid = decodeField(field, in, resolve) && valid;
        });
    }
    return valid;
}

/**
 * @brief The letter that layoutOf() writes for a field of type V.
 *
 * Two types of the same size need different letters.
 */
template<typename V>
constexpr char wireKind() {
    if constexpr (std::is_same_v<V, bool>)             return 'b';
    else if constexpr (std::is_same_v<V, float>)       return 'f';
    else if constexpr (std::is_same_v<V, double>)      return 'd';
    else if constexpr (std::is_enum_v<V>)              return 'e';
    else if constexpr (std::is_integral_v<V>)          return std::is_signed_v<V> ? 'i' : 'u';
    else if constexpr (std::is_same_v<V, glm::quat>)   return 'q';
    else if constexpr (std::is_same_v<V, std::string>) return 's';
    else if constexpr (std::is_same_v<V, EntityId>)    return 'n';
    else                                               return 'v';
}

template<typename T>
void layoutOf(std::string& out);

/// Write the layout of one value of type V: a reflected struct as its fields in braces, a list as its element in brackets, and anything else as its size and letter.
template<typename V>
void layoutOfKind(std::string& out) {
    if constexpr (Reflect::IS_REFLECTED<V>) {
        out += '{';
        layoutOf<V>(out);
        out += '}';
    } else if constexpr (Reflect::IsVector<V>::value) {
        out += '[';
        layoutOfKind<typename V::value_type>(out);
        out += ']';
    } else {
        out += ':';
        out += std::to_string(sizeof(V));
        out += wireKind<V>();
    }
    // An enum is sent as its index, which means another value once the order of the names changes.
    if constexpr (std::is_enum_v<V>) {
        for (size_t i = 0; i < Reflect::EnumNames<V>::count; ++i) {
            out += ',';
            out += Reflect::EnumNames<V>::values[i];
        }
    }
}

/// Write each field's name and what layoutOfKind() writes for its type.
template<typename T>
void layoutOf(std::string& out) {
    const T sample{};
    Reflect::forEachField(sample, [&](std::string_view name, const auto& field) {
        out += name;
        layoutOfKind<std::decay_t<decltype(field)>>(out);
        out += ';';
    });
}

/**
 * @brief Write @p value with its own netEncode(), or else field by field from its reflect block.
 *
 * @p name gives the slot of an EntityId.
 */
template<typename T>
void encodeComponent(const T& value, Network::BitWriter& out, const EntityNamer& name) {
    if constexpr (Detail::HAS_OWN_CODEC<T>) {
        netEncode(value, out);
    } else {
        static_assert(Reflect::IS_REFLECTED<T>, "a replicated type needs a codec or a reflect block");
        const auto each = [&](std::string_view, const auto& field) { Detail::encodeField(field, out, name); };
        Reflect::forEachField(value, each);
    }
}

/**
 * @brief Read into @p value what encodeComponent() wrote.
 *
 * @p resolve turns an entity's slot into an EntityId.
 */
template<typename T>
void decodeComponent(T& value, Network::BitReader& in, const EntityResolver& resolve) {
    if constexpr (Detail::HAS_OWN_CODEC<T>) {
        netDecode(value, in);
    } else {
        const auto each = [&](std::string_view, auto& field) { Detail::decodeField(field, in, resolve); };
        Reflect::forEachField(value, each);
    }
}

/**
 * @brief Whether two values encode to the same bits, so that the wire cannot tell them apart.
 *
 * @param a A value of a type the wire encodes (encodeComponent).
 * @param b Another of its type.
 * @return True when their encodings match bit for bit, and each entity in them is the same one.
 */
template <typename T>
bool sameOnWire(const T& a, const T& b) {
    std::vector<uint8_t>& first  = Detail::wireScratch(false);
    std::vector<uint8_t>& second = Detail::wireScratch(true);
    Network::BitWriter one(first, MAX_COMPONENT_BYTES);
    Network::BitWriter two(second, MAX_COMPONENT_BYTES);
    // Both values are from this end, so a slot means the same entity in both, if its generation is the same too.
    std::vector<uint32_t> generations;
    auto bySlot = [&generations](EntityId entity) {
        generations.push_back(entity.generation());
        return entity.slot();
    };
    const EntityNamer name(bySlot);
    encodeComponent(a, one, name);
    const auto ofA = static_cast<std::ptrdiff_t>(generations.size());
    encodeComponent(b, two, name);
    const auto ofB = generations.begin() + ofA;
    const bool sameBits = one.bitCount() == two.bitCount() && first == second;
    return sameBits && std::equal(generations.begin(), ofB, ofB, generations.end());
}

} // namespace Detail

/**
 * @brief Take from @p incoming the fields that travel exactly, when the wire cannot tell the two values apart.
 *
 * This one takes nothing: a type whose codec sends a field exactly has an overload of its own.
 *
 * @param held     The value this end has, which is otherwise kept.
 * @param incoming The value the snapshot carried.
 */
template <typename T>
void netCopyExact(T& held, const T& incoming) {
    (void)held;
    (void)incoming;
}

/**
 * @brief One replicated component type, as the functions that the wire needs of it.
 */
struct NetType {
    std::string name;  ///< The name in its reflect block.

    std::string layout;  ///< The names and types of its fields (Detail::layoutOf); empty when it has a codec.

    bool (*has)(const Scene&, EntityId) = nullptr;  ///< Whether this entity has the component.

    void (*appendHolders)(const Scene&, std::vector<EntityId>&) = nullptr;  ///< Append to the list every entity that has the component.

    void (*encodeWith)(const Scene&, EntityId, Network::BitWriter&, const EntityNamer&) = nullptr;  ///< encode() with a namer of the caller's.

    void (*decode)(Scene&, EntityId, Network::BitReader&, const EntityResolver&) = nullptr;  ///< Read the component onto this entity, and add it when it is missing. The resolver turns the writing end's slots into entities of this end. A value that does not decode is not taken over.

    void (*skip)(Network::BitReader&) = nullptr;  ///< Read past a component, onto no entity.

    void (*remove)(Scene&, EntityId) = nullptr;  ///< Remove the component from this entity.

    bool predicted = false;  ///< A client keeps its own value on what it predicts, and takes the server's on a correction (NetSchema::Predicted).

    /**
     * @brief Write this entity's component.
     *
     * Called only when has() is true. An entity that the component names is written as its slot, and as zero when it is gone, as its slot can belong to a new one.
     */
    void encode(const Scene& scene, EntityId entity, Network::BitWriter& out) const {
        auto bySlot = [&scene](EntityId named) { return scene.isAlive(named) ? named.slot() : 0u; };
        encodeWith(scene, entity, out, EntityNamer(bySlot));
    }
};

namespace Detail {

/**
 * @brief Add @p type to the schema.
 *
 * One past MAX_TYPES, or with a name that is taken, is refused and logged.
 */
void addType(NetType type);

/**
 * @brief Describe the type @p T to the wire, as NetSchema::replicate registers it.
 *
 * @tparam T A reflected component type.
 * @return Its row, not predicted.
 */
template <typename T>
NetType netTypeOf() {
    static_assert(Reflect::IS_REFLECTED<T>, "a replicated type is named by its reflect block");
    NetType type;
    type.name = Reflect::Traits<T>::NAME;
    if constexpr (!HAS_OWN_CODEC<T>) layoutOf<T>(type.layout);

    // They capture nothing, so each is a plain function pointer.
    type.has = [](const Scene& scene, EntityId entity) { return scene.has<T>(entity); };
    type.appendHolders = [](const Scene& scene, std::vector<EntityId>& holders) {
        scene.forEach<T>([&](EntityId entity, const T&) { holders.push_back(entity); });
    };
    type.encodeWith = [](
        const Scene& scene,
        EntityId entity,
        Network::BitWriter& writer,
        const EntityNamer& name
    ) {
        encodeComponent(scene.get<T>(entity), writer, name);
    };
    type.decode = [](
        Scene& scene,
        EntityId entity,
        Network::BitReader& reader,
        const EntityResolver& resolve
    ) {
        T* held = scene.tryGet<T>(entity);
        if (!held) {
            decodeComponent(scene.add<T>(entity, T{}), reader, resolve);
            return;
        }
        // When the wire cannot tell the incoming value from the one here, this one is kept, as it can be the exact one from the scene file.
        T incoming = *held;
        decodeComponent(incoming, reader, resolve);
        if (reader.failed()) return;
        if (sameOnWire(*held, incoming)) netCopyExact(*held, incoming);
        else                             *held = std::move(incoming);
    };
    type.skip = [](Network::BitReader& reader) {
        // Used again, so that a list in it keeps its room. A client reads on the frame's thread alone.
        static T s_spare;
        auto nobody = [](uint32_t) { return EntityId{}; };
        decodeComponent(s_spare, reader, EntityResolver(nobody));
    };
    type.remove = [](Scene& scene, EntityId entity) { scene.remove<T>(entity); };

    return type;
}

} // namespace Detail

/**
 * @brief The list of the component types that replicate, which both ends must have in the same order: on the wire a type is its index.
 *
 * A client with another fingerprint() is refused when it joins.
 *
 * ScriptModule::setupNetwork builds it from nothing: first the engine's types, and then the game's, from the module's vkmSetupNetwork.
 */
namespace NetSchema {

inline constexpr size_t MAX_TYPES = 32;  ///< The engine's own included. An entry of a snapshot has one bit for each, in a mask of 32 bits.

/// The type of Predicted, which picks the replicate() that a client predicts.
struct PredictedTag {
    explicit PredictedTag() = default;
};

/// Passed to replicate(), it makes a client predict the type on what it simulates, as it predicts movement (docs/net/using.md, "Predicted state").
inline constexpr PredictedTag Predicted{};

/**
 * @brief Make the components of type @p T replicate.
 *
 * Call it only from vkmSetupNetwork, as the list is built from nothing each time that runs.
 *
 * T is written and read by its own free functions, `netEncode(const T&, Network::BitWriter&)` and `netDecode(T&, Network::BitReader&)`, when they are visible where this is called. Without them it is sent field by field from its reflect block. A type with a codec needs a reflect block too, for its name, and that can be empty.
 *
 * @tparam T The component type.
 */
template <typename T>
void replicate() {
    Detail::addType(Detail::netTypeOf<T>());
}

/**
 * @brief Make the components of type @p T replicate, and let a client predict them on what it simulates: it keeps its own value, takes the server's on a correction, and runs it again with the ticks since.
 *
 * Call it only from vkmSetupNetwork.
 *
 * A predicted type travels field by field, with no codec of its own, as a client puts its own value back as the wire writes it.
 *
 * @tparam T The component type.
 */
template <typename T>
void replicate(PredictedTag) {
    static_assert(!Detail::HAS_OWN_CODEC<T>, "a predicted type travels field by field: give it no codec of its own");
    NetType type = Detail::netTypeOf<T>();
    type.predicted = true;
    Detail::addType(std::move(type));
}

/// The registered types, in their order on the wire.
const std::vector<NetType>& types();

/**
 * @brief Find the index of a type by its name.
 *
 * It searches the whole list.
 *
 * @param name A type's reflect block name (NetType::name).
 * @return The index, or -1 when no type has that name.
 */
int indexOf(std::string_view name);

/**
 * @brief A number that differs when two builds replicate different types, or a type with different fields.
 *
 * A type with a codec counts by its name alone. It finds honest mistakes, and is no protection against an attack.
 *
 * @return The fingerprint, which a Hello carries.
 */
uint32_t fingerprint();

/**
 * @brief List the names in their order, for the log.
 *
 * @return Separated by commas, or "nothing" when there are none.
 */
std::string describe();

/**
 * @brief Remove every type.
 *
 * Never call it during a session, as the types could get other indices.
 */
void clear();

} // namespace NetSchema

} // namespace Vkm::Engine
