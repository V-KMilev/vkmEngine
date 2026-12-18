#pragma once

#include <cstddef>
#include <string>
#include <type_traits>
#include <utility>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include "base/container/storage_index.h"
#include "resource/asset_ref.h"
#include "base/reflect/field_info.h"
#include "resource/asset_type.h"

namespace Vkm::Engine {

/// An AssetRef field, whatever kind of asset it names.
struct AssetField {
    AssetType     type;         ///< The kind that the field can name.
    StorageIndex& key;          ///< Null when the field names no asset.
    MissingName&  missingName;  ///< A name that a file gave and that no asset has (AssetRef::missingName).
};

/**
 * @brief The base class for code that goes through the reflected fields of a behavior. The field() overloads are the only list of supported simple types.
 */
class BehaviorFieldVisitor {
    public:
        BehaviorFieldVisitor() = default;
        virtual ~BehaviorFieldVisitor() = default;

        BehaviorFieldVisitor(const BehaviorFieldVisitor& other) = delete;
        BehaviorFieldVisitor& operator=(const BehaviorFieldVisitor& other) = delete;

        BehaviorFieldVisitor(BehaviorFieldVisitor && other) = delete;
        BehaviorFieldVisitor& operator=(BehaviorFieldVisitor && other) = delete;

    public:
        virtual void field(const FieldInfo& info, float& value)       = 0;
        virtual void field(const FieldInfo& info, int& value)         = 0;
        virtual void field(const FieldInfo& info, bool& value)        = 0;
        virtual void field(const FieldInfo& info, glm::vec2& value)   = 0;
        virtual void field(const FieldInfo& info, glm::vec3& value)   = 0;
        virtual void field(const FieldInfo& info, glm::vec4& value)   = 0;
        virtual void field(const FieldInfo& info, glm::quat& value)   = 0;
        virtual void field(const FieldInfo& info, std::string& value) = 0;

        /**
         * @brief Visit an enum field, as an index into the table of its names.
         *
         * Save the name and never the number, so that a scene stays valid when the enum's values change their order.
         *
         * @param info  The field's name, tip and range.
         * @param index Change it to set the field.
         * @param names The names of the values, in order.
         * @param count How many names there are.
         */
        virtual void enumField(
            const FieldInfo& info,
            int& index,
            const char* const* names,
            std::size_t count
        ) = 0;

        /**
         * @brief Visit a field that names an asset (AssetRef).
         *
         * A file holds the asset's name (ResourceManager::nameOf, loadAsset).
         *
         * @param info  The field's name, tip and range.
         * @param asset Change its key and its missing name to set the field.
         */
        virtual void assetField(const FieldInfo& info, AssetField asset) = 0;

        /**
         * @brief Visit a field that names a prefab file (PrefabRef).
         *
         * @param info The field's name, tip and range.
         * @param path From the project's root, empty for none. Change it to set the field.
         */
        virtual void prefabField(const FieldInfo& info, std::string& path) = 0;

        /**
         * @brief Begin a field that is a reflected struct.
         *
         * @param info The struct's field.
         * @return Whether to visit the fields inside and then call endStruct(). With false, neither happens.
         */
        virtual bool beginStruct(const FieldInfo& info) = 0;

        /**
         * @brief End the struct whose beginStruct() returned true.
         */
        virtual void endStruct() = 0;
};

/**
 * @brief Whether BehaviorFieldVisitor has a field() overload for V&.
 *
 * @tparam V The field's type.
 */
template<typename V, typename = void>
inline constexpr bool VISITOR_SUPPORTS_FIELD = false;

template<typename V>
inline constexpr bool VISITOR_SUPPORTS_FIELD<
    V,
    std::void_t<decltype(
        std::declval<BehaviorFieldVisitor&>().field(std::declval<const FieldInfo&>(), std::declval<V&>())
    )>
> = true;

} // namespace Vkm::Engine
