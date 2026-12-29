#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <set>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <nlohmann/json.hpp>

#include "vkm_log/logger.h"

#include "base/reflect/reflect.h"
#include "base/reflect/enum_names.h"
#include "base/utf8.h"
#include "ecs/entity.h"
#include "resource/asset_ref.h"

/**
 * @brief Turns a reflected struct into JSON and back, field by field, under the names of its VKM_REFLECT block.
 *
 * A field missing from the JSON keeps its value.
 *
 * The context names the assets and the entities. It also says what a value of the wrong type does: throw, or leave the field as it was with a warning.
 */
namespace Vkm::Engine::ReflectJson {

// A new type of field needs a new pair here.
nlohmann::json leafToJson(bool v);
nlohmann::json leafToJson(int v);
nlohmann::json leafToJson(uint16_t v);
nlohmann::json leafToJson(uint32_t v);
nlohmann::json leafToJson(float v);
nlohmann::json leafToJson(const std::string& s);
nlohmann::json leafToJson(const glm::vec2& v);
nlohmann::json leafToJson(const glm::vec3& v);
nlohmann::json leafToJson(const glm::vec4& v);
nlohmann::json leafToJson(const glm::quat& q);

void leafFromJson(const nlohmann::json& j, bool& v);
void leafFromJson(const nlohmann::json& j, int& v);
void leafFromJson(const nlohmann::json& j, uint16_t& v);
void leafFromJson(const nlohmann::json& j, uint32_t& v);
void leafFromJson(const nlohmann::json& j, float& v);
void leafFromJson(const nlohmann::json& j, std::string& s);
void leafFromJson(const nlohmann::json& j, glm::vec2& v);
void leafFromJson(const nlohmann::json& j, glm::vec3& v);
void leafFromJson(const nlohmann::json& j, glm::vec4& v);
void leafFromJson(const nlohmann::json& j, glm::quat& q);

// Its sixteen numbers, column by column.
nlohmann::json leafToJson(const glm::mat4& m);
void leafFromJson(const nlohmann::json& j, glm::mat4& m);

// A text too long for the buffer is cut after the last whole character that fits, with a warning.
template<std::size_t N>
inline nlohmann::json leafToJson(const char (&v)[N]) { return std::string(v); }
template<std::size_t N>
inline void leafFromJson(const nlohmann::json& j, char (&v)[N]) {
    const std::string s    = j.get<std::string>();
    const std::size_t kept = Utf8::fittingPrefix(s, N - 1);
    s.copy(v, kept);
    v[kept] = '\0';
    if (kept < s.size()) {
        LOG_WARNING_C(
            "IO",
            "'%s' is longer than the %zu bytes its field holds; cut to '%s'",
            s.c_str(),
            N - 1,
            v
        );
    }
}

/**
 * @brief The context for plain data in a scene, which names no assets and no entities.
 *
 * A value of the wrong type throws.
 */
struct PlainData {
    static constexpr bool KEEPS_WRONG_FIELDS = false;

    const char* source = "";     ///< The file, for the warnings.
    bool        silent = false;  ///< Logs nothing of what does not read.

    /// Says that the enum at @p path has no value called @p name, so it stays as it was.
    void unknownName(const char* path, const std::string& name) const {
        if (silent) return;
        LOG_WARNING_C("IO", "%s: '%s' has no choice called '%s' in this build; leaving it as it was", source, path, name.c_str());
    }
};

/**
 * @brief Read an enumerator by its name.
 *
 * One that this build lacks goes to the context's unknownName() and leaves @p v as it was, and the answer is false.
 *
 * @param path The field's path, as childPath() makes it.
 */
template<typename E, typename Ctx>
bool enumFromJson(const nlohmann::json& j, E& v, const Ctx& ctx, const char* path) {
    const std::string name = j.get<std::string>();
    if (Reflect::enumFromNameChecked(name, v)) return true;
    ctx.unknownName(path, name);
    return false;
}

// Enums that have VKM_ENUM_NAMES.
template<typename E>
inline nlohmann::json leafToJson(E v) {
    static_assert(std::is_enum_v<E>, "a leaf is a number, string, glm value, char buffer or named enum");
    return Reflect::enumName(v);
}

/**
 * @brief The context for plain data in a project's own file.
 *
 * A value of the wrong type leaves its field as it was, with a warning.
 */
struct OwnFile : PlainData {
    static constexpr bool KEEPS_WRONG_FIELDS = true;
};

template<typename T, typename Ctx>
nlohmann::json saveFields(const T& obj, const Ctx& ctx);
template<typename T, typename Ctx>
void loadFields(const nlohmann::json& j, T& obj, const Ctx& ctx, const char* path = nullptr);
template<typename V, typename Ctx>
void valueFromJson(const nlohmann::json& j, V& val, const Ctx& ctx, const char* field);

/**
 * @brief Add @p step to a path, after a dot: "levels.2.mesh".
 *
 * @param parent Null or empty at the top.
 * @param step   A field's key or an element's index.
 * @return The longer path.
 */
inline std::string childPath(const char* parent, const std::string& step) {
    return (parent && *parent) ? std::string(parent) + "." + step : step;
}

constexpr const char* ENUM_NAMES = "one of";  ///< The key under which a shape has the names of an enum. No field can be called so.

/**
 * @brief Every key that a save of a @p V can write, whatever its value.
 *
 * A list holds one element, and an enum is `{"one of": [its names]}`.
 *
 * @param ctx Writes an entity, which is none here.
 */
template<typename V, typename Ctx>
nlohmann::json shapeOf(const Ctx& ctx) {
    if constexpr (IsAssetRef<V>::value) {
        return "";
    } else if constexpr (std::is_same_v<V, EntityId>) {
        return ctx.entityToJson(V{});
    } else if constexpr (Reflect::IsVector<V>::value) {
        return nlohmann::json::array({shapeOf<typename V::value_type>(ctx)});
    } else if constexpr (Reflect::IsTextMap<V>::value) {
        return nlohmann::json::object();
    } else if constexpr (Reflect::IsOptional<V>::value) {
        return shapeOf<typename V::value_type>(ctx);
    } else if constexpr (Reflect::IS_REFLECTED<V>) {
        nlohmann::json out = nlohmann::json::object();
        V value{};
        Reflect::forEachField(value, [&](std::string_view name, auto& field) {
            out[std::string(name)] = shapeOf<std::remove_reference_t<decltype(field)>>(ctx);
        });
        return out;
    } else if constexpr (std::is_enum_v<V>) {
        return {{ENUM_NAMES, Reflect::EnumNames<V>::values}};
    } else {
        const V value{};
        return leafToJson(value);
    }
}

/// The names that an enum can have, or null where @p shape is not the shape of an enum.
inline const nlohmann::json* enumNames(const nlohmann::json& shape) {
    const auto names = shape.find(ENUM_NAMES);
    return names != shape.end() ? &*names : nullptr;
}

/// Whether @p value is one of the names that enumNames() returned.
inline bool isOneOf(const nlohmann::json& names, const nlohmann::json& value) {
    return std::find(names.begin(), names.end(), value) != names.end();
}

using UnknownNames = std::set<std::pair<std::string, std::string>>;  ///< The path of an enum, with a name there that this build does not have.

/**
 * @brief Find the keys that @p read has and @p written does not, at any depth.
 *
 * A list's elements are compared with the first one in @p written.
 *
 * @param read    The value as a file has it.
 * @param written The same value as this build writes it, or its shape (shapeOf).
 * @param path    The path of both, as childPath() makes it.
 * @param out     Receives the path of each such key. The elements of a list share the list's path.
 * @param names   Receives the unknown names of the enums, which only a shape can tell. Null drops them.
 */
inline void unreadKeys(
    const nlohmann::json& read,
    const nlohmann::json& written,
    const std::string& path,
    std::set<std::string>& out,
    UnknownNames* names = nullptr
) {
    if (const nlohmann::json* known = enumNames(written)) {
        if (names && read.is_string() && !isOneOf(*known, read)) names->emplace(path, read.get<std::string>());
    } else if (read.is_object() && written.is_object()) {
        for (const auto& [key, value] : read.items()) {
            const auto held = written.find(key);
            const std::string step = childPath(path.c_str(), key);
            if (held == written.end()) out.insert(step);
            else                       unreadKeys(value, *held, step, out, names);
        }
    } else if (read.is_array() && written.is_array() && !written.empty()) {
        for (const nlohmann::json& element : read) unreadKeys(element, written.front(), path, out, names);
    }
}

/**
 * @brief Turn a value of any kind into JSON.
 *
 * An asset or an entity becomes its name.
 */
template<typename V, typename Ctx>
nlohmann::json valueToJson(const V& val, const Ctx& ctx) {
    if constexpr (IsAssetRef<V>::value) {
        static_assert(!std::is_base_of_v<PlainData, Ctx>, "an AssetRef<T> needs a context that names assets");
        return ctx.assetToJson(val);
    } else if constexpr (std::is_same_v<V, EntityId>) {
        static_assert(!std::is_base_of_v<PlainData, Ctx>, "an EntityId needs a context that names entities");
        return ctx.entityToJson(val);
    } else if constexpr (Reflect::IsVector<V>::value) {
        nlohmann::json arr = nlohmann::json::array();
        for (const auto& element : val) arr.push_back(valueToJson(element, ctx));
        return arr;
    } else if constexpr (Reflect::IsTextMap<V>::value) {
        nlohmann::json obj = nlohmann::json::object();
        for (const auto& [key, element] : val) obj[key] = valueToJson(element, ctx);
        return obj;
    } else if constexpr (Reflect::IsOptional<V>::value) {
        return valueToJson(*val, ctx);
    } else if constexpr (Reflect::IS_REFLECTED<V>) {
        return saveFields(val, ctx);
    } else {
        return leafToJson(val);
    }
}

/**
 * @brief Read an element of a list or a map from JSON.
 *
 * @param path The element's path, as childPath() makes it.
 * @return Whether it was read. Where wrong fields are kept, an element with any part that is wrong is not, with a warning, so it alone is left out.
 */
template<typename V, typename Ctx>
bool elementFromJson(const nlohmann::json& j, V& element, const Ctx& ctx, const std::string& path) {
    if constexpr (Ctx::KEEPS_WRONG_FIELDS) {
        try {
            valueFromJson(j, element, PlainData{ctx.source, ctx.silent}, path.c_str());
        } catch (const nlohmann::json::exception&) {
            if (!ctx.silent) LOG_WARNING_C("IO", "%s: '%s' holds a value of the wrong type; leaving it out", ctx.source, path.c_str());
            return false;
        }
    } else {
        valueFromJson(j, element, ctx, path.c_str());
    }
    return true;
}

/**
 * @brief Read a value of any kind from JSON.
 *
 * @param j     As valueToJson() writes it.
 * @param val   Receives the value. A list or a map replaces all that it held.
 * @param ctx   Finds an asset or an entity by its name.
 * @param field The value's path, as childPath() makes it. It decides how a texture there is read (textureUseOf).
 */
template<typename V, typename Ctx>
void valueFromJson(const nlohmann::json& j, V& val, const Ctx& ctx, const char* field) {
    if constexpr (IsAssetRef<V>::value) {
        static_assert(!std::is_base_of_v<PlainData, Ctx>, "an AssetRef<T> needs a context that names assets");
        ctx.assetFromJson(j, val, field);
    } else if constexpr (std::is_same_v<V, EntityId>) {
        static_assert(!std::is_base_of_v<PlainData, Ctx>, "an EntityId needs a context that names entities");
        ctx.entityFromJson(j, val);
    } else if constexpr (Reflect::IsVector<V>::value) {
        const nlohmann::json::array_t& elements = j.get_ref<const nlohmann::json::array_t&>();
        val.clear();
        val.reserve(elements.size());
        for (size_t i = 0; i < elements.size(); ++i) {
            typename V::value_type item{};
            if (elementFromJson(elements[i], item, ctx, childPath(field, std::to_string(i)))) val.push_back(std::move(item));
        }
    } else if constexpr (Reflect::IsTextMap<V>::value) {
        val.clear();
        for (const auto& [key, element] : j.get_ref<const nlohmann::json::object_t&>()) {
            typename V::mapped_type item{};
            if (elementFromJson(element, item, ctx, childPath(field, key))) val.emplace(key, std::move(item));
        }
    } else if constexpr (Reflect::IsOptional<V>::value) {
        typename V::value_type item{};
        if constexpr (std::is_enum_v<typename V::value_type>) {
            if (!enumFromJson(j, item, ctx, field)) return;
        } else {
            valueFromJson(j, item, ctx, field);
        }
        val = std::move(item);
    } else if constexpr (Reflect::IS_REFLECTED<V>) {
        loadFields(j, val, ctx, field);
    } else if constexpr (std::is_enum_v<V>) {
        enumFromJson(j, val, ctx, field);
    } else {
        leafFromJson(j, val);
    }
}

/**
 * @brief Write one field of a reflected struct, but not an empty optional.
 *
 * It is apart from the loop over the fields, so that fields of one type share one compiled function.
 */
template<typename V, typename Ctx>
void saveField(nlohmann::json& out, std::string_view name, const V& val, const Ctx& ctx) {
    if constexpr (Reflect::IsOptional<V>::value) {
        if (!val) return;
    }
    out[std::string(name)] = valueToJson(val, ctx);
}

/**
 * @brief Read one field of a reflected struct, if @p j has it.
 *
 * @param path The struct's path, as childPath() makes it.
 */
template<typename V, typename Ctx>
void loadField(const nlohmann::json& j, std::string_view name, V& val, const Ctx& ctx, const char* path) {
    const std::string key(name);
    const auto it = j.find(key);
    if (it == j.end()) return;
    const std::string field = childPath(path, key);
    if constexpr (Ctx::KEEPS_WRONG_FIELDS) {
        try {
            valueFromJson(*it, val, ctx, field.c_str());
        } catch (const nlohmann::json::exception&) {
            if (!ctx.silent) LOG_WARNING_C(
                "IO",
                "%s: '%s' holds a value of the wrong type; leaving the field as it was",
                ctx.source,
                field.c_str()
            );
        }
    } else {
        valueFromJson(*it, val, ctx, field.c_str());
    }
}

template<typename T, typename Ctx>
nlohmann::json saveFields(const T& obj, const Ctx& ctx) {
    nlohmann::json out = nlohmann::json::object();
    Reflect::forEachField(obj, [&](std::string_view name, const auto& val) {
        saveField(out, name, val, ctx);
    });
    return out;
}

template<typename T, typename Ctx>
void loadFields(const nlohmann::json& j, T& obj, const Ctx& ctx, const char* path) {
    if (!j.is_object()) {
        // A value of the wrong type, like any other: get_ref throws.
        if constexpr (Ctx::KEEPS_WRONG_FIELDS) {
            const char* where = path ? path : "its top level";
            if (!ctx.silent) LOG_WARNING_C("IO", "%s: %s holds no object; leaving it as it was", ctx.source, where);
        } else {
            (void)j.get_ref<const nlohmann::json::object_t&>();
        }
        return;
    }
    Reflect::forEachField(obj, [&](std::string_view name, auto& val) { loadField(j, name, val, ctx, path); });
    if constexpr (Reflect::HAS_FIELDS_READ<T>) Reflect::Traits<T>::fieldsRead(obj);
}

/**
 * @brief Turn plain data into JSON.
 *
 * @param obj A reflected struct, or a list of them.
 * @return An object for a struct, an array for a list.
 */
template<typename T>
nlohmann::json toJson(const T& obj) {
    return valueToJson(obj, OwnFile{});
}

/**
 * @brief Read into @p obj the fields that @p j has.
 *
 * One of the wrong type keeps its value, with a warning.
 *
 * @param j      As toJson() writes it. Anything but an object changes nothing.
 * @param obj    A reflected struct.
 * @param source The file, for the warnings.
 */
template<typename T>
void fromJson(const nlohmann::json& j, T& obj, const std::string& source) {
    OwnFile file;
    file.source = source.c_str();
    loadFields(j, obj, file);
}

/**
 * @brief Read as fromJson() does and give no warnings, for a file that fromJson() has read before.
 *
 * @param j   As toJson() writes it.
 * @param obj A reflected struct.
 */
template<typename T>
void fromJsonAgain(const nlohmann::json& j, T& obj) {
    OwnFile file;
    file.silent = true;
    loadFields(j, obj, file);
}

} // namespace Vkm::Engine::ReflectJson
