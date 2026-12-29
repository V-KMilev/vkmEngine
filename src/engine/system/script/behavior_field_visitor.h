#pragma once

#include <cstddef>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include "base/container/storage_index.h"
#include "ecs/entity.h"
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

/// A list field (std::vector), whatever its elements are.
class ListField {
    public:
        template<typename E>
        explicit ListField(std::vector<E>& list)
            : m_list(&list)
            , m_size([](const void* at) { return static_cast<const std::vector<E>*>(at)->size(); })
            , m_resize([](void* at, std::size_t count) { static_cast<std::vector<E>*>(at)->resize(count); })
            , m_erase([](void* at, std::size_t index) {
                std::vector<E>& held = *static_cast<std::vector<E>*>(at);
                held.erase(held.begin() + static_cast<std::ptrdiff_t>(index));
            })
        {}

        std::size_t size() const { return m_size(m_list); }

        /// An added element holds its type's defaults.
        void resize(std::size_t count) const { m_resize(m_list, count); }

        void erase(std::size_t index) const { m_erase(m_list, index); }

    private:
        void* m_list;
        std::size_t (*m_size)(const void* list);
        void        (*m_resize)(void* list, std::size_t count);
        void        (*m_erase)(void* list, std::size_t index);
};

/**
 * @brief The base class for code that goes through the reflected fields of a behavior.
 *
 * The field() overloads are the only list of supported simple types.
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
        virtual void field(const FieldInfo& info, EntityId& value)    = 0;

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

        /**
         * @brief Begin a field that is a list.
         *
         * Each element is then visited as a field of its own, with the list's @p info: its range and tip are the elements'.
         *
         * @param info The list's field.
         * @param list Change its length here, or in endList(), after the elements.
         * @return Whether to visit the elements and then call endList(). With false, neither happens.
         */
        virtual bool beginList(const FieldInfo& info, ListField list) = 0;

        /**
         * @brief End the list whose beginList() returned true.
         */
        virtual void endList() = 0;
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
