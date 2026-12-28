#pragma once

#include <cstddef>
#include <memory>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <vector>

#include "base/reflect/reflect.h"
#include "base/reflect/enum_names.h"
#include "io/scene/prefab_ref.h"
#include "resource/asset_ref.h"
#include "resource/asset_type.h"
#include "system/script/behavior_base.h"
#include "system/script/behavior_field_visitor.h"
#include "base/reflect/field_info.h"
#include "system/script/behavior_registry.h"
#include "system/script/module/module_entry.h"

namespace Vkm::Engine {

namespace Detail {

/**
 * @brief Pass one reflected field to the function of a BehaviorFieldVisitor that fits its type.
 *
 * A type with a field() overload is visited as one value, even when it is reflected.
 *
 * @tparam V The field's type. One that no branch accepts does not compile.
 * @param visitor Receives the field.
 * @param info The field's name, with the tip and the range from its VKM_F row.
 * @param value The visitor can change it.
 */
template<typename V>
void visitField(BehaviorFieldVisitor& visitor, const FieldInfo& info, V& value);

/// Pass one field of @p object to @p visitor.
template<typename T, typename F>
void visitOneField(BehaviorFieldVisitor& visitor, const F& field, T& object) {
    // From a string literal in VKM_F, so data() ends with a zero.
    visitField(visitor, FieldInfo{field.name.data(), field.tip, field.min, field.max}, object.*(field.ptr));
}

/// Pass every reflected field of @p object to @p visitor, in the order of the reflect block.
template<typename T>
void visitFieldsOf(BehaviorFieldVisitor& visitor, T& object) {
    std::apply(
        [&](const auto&... field) { (visitOneField(visitor, field, object), ...); },
        Reflect::Traits<T>::fields()
    );
}

template<typename V>
void visitField(BehaviorFieldVisitor& visitor, const FieldInfo& info, V& value) {
    if constexpr (std::is_enum_v<V>) {
        static_assert(
            Reflect::HAS_ENUM_NAMES<V>,
            "Behavior: enum field needs a VKM_ENUM_NAMES registration."
        );
        using Names = Reflect::EnumNames<V>;
        int index = static_cast<int>(value);
        visitor.enumField(info, index, Names::values, Names::count);
        value = static_cast<V>(index);
    } else if constexpr (VISITOR_SUPPORTS_FIELD<V>) {
        visitor.field(info, value);
    } else if constexpr (IsAssetRef<V>::value) {
        static_assert(
            ASSET_TYPE<typename V::Asset> != AssetType::Count,
            "Behavior: AssetRef names an asset kind no file serves. Only kinds with an "
            "ASSET_TYPE (resource/asset_type.h) can be authored."
        );
        visitor.assetField(info, AssetField{ASSET_TYPE<typename V::Asset>, value.key, value.missingName});
    } else if constexpr (std::is_same_v<V, PrefabRef>) {
        visitor.prefabField(info, value.path);
    } else if constexpr (Reflect::IS_REFLECTED<V>) {
        if (visitor.beginStruct(info)) {
            visitFieldsOf(visitor, value);
            visitor.endStruct();
        }
    } else if constexpr (Reflect::IsVector<V>::value) {
        if (visitor.beginList(info, ListField(value))) {
            for (std::size_t i = 0; i < value.size(); ++i) {
                if constexpr (std::is_same_v<V, std::vector<bool>>) {
                    // Its elements are bits, with no bool to point at.
                    bool element = value[i];
                    visitField(visitor, info, element);
                    value[i] = element;
                } else {
                    visitField(visitor, info, value[i]);
                }
            }
            visitor.endList();
        }
    } else {
        static_assert(
            Reflect::DEPENDENT_FALSE<V>,
            "Behavior: a reflected field must be float, int, bool, std::string, "
            "glm::vec2, glm::vec3, glm::vec4, glm::quat, an EntityId, an enum registered with "
            "VKM_ENUM_NAMES, an AssetRef<Asset>, a PrefabRef, a struct with its own reflect block, "
            "or a std::vector of these. "
            "Keep anything else as runtime state: leave it out of the VKM_BEHAVIOR block."
        );
    }
}

/// Whether T has a VKM_BEHAVIOR block.
template<typename T, typename = void>
inline constexpr bool IS_LISTED = false;

template<typename T>
inline constexpr bool IS_LISTED<T, std::void_t<decltype(Reflect::Traits<T>::vkm_listed)>> = true;

} // namespace Detail

/**
 * @brief The base class of every behavior, which needs a VKM_BEHAVIOR block.
 *
 * It makes typeName(), visitFields() and clone() from it.
 *
 * Scenes store the class name, without its namespace, and the names of the fields, so renaming one loses what was saved.
 */
template<typename Derived>
class Behavior : public BehaviorBase {
    public:
        const char* typeName() const override { return reflectedName(); }

        void visitFields(BehaviorFieldVisitor& visitor) override {
            Detail::visitFieldsOf(visitor, static_cast<Derived&>(*this));
        }

        std::unique_ptr<BehaviorBase> clone() const override {
            auto copy = std::make_unique<Derived>();
            Reflect::copyFields(*copy, static_cast<const Derived&>(*this));
            return copy;
        }

    private:
        /**
         * @brief The name of Derived from its reflect block.
         *
         * A function, because Derived is not yet complete here.
         *
         * @return Reflect::Traits<Derived>::NAME.
         */
        static constexpr const char* reflectedName() {
            static_assert(
                Detail::IS_LISTED<Derived>,
                "This behavior has no VKM_BEHAVIOR block. Below the class, at global scope, write "
                "VKM_BEHAVIOR(::YourNamespace::YourBehavior), one VKM_F(field) per authored "
                "field, then VKM_REFLECT_END() - with no fields between them if it has none."
            );
            if constexpr (Detail::IS_LISTED<Derived>) return Reflect::Traits<Derived>::NAME;
            else return "";
        }
};

/**
 * @brief Add T to this module's list when the module is loaded.
 *
 * The registry is filled later, by vkmRegisterBehaviors.
 *
 * @return Always true, because it sets a static variable.
 */
template<typename T>
bool listModuleBehavior() {
    vkmModuleBehaviors().push_back([] { return BehaviorRegistry::add<T>(); });
    return true;
}

} // namespace Vkm::Engine

/**
 * @brief Starts the reflect block of a behavior, and registers the behavior in its module.
 *
 * Write it below the class, at global scope, with the VKM_F rows and VKM_REFLECT_END() after it. A behavior whose header no .cpp includes is not registered.
 */
#define VKM_BEHAVIOR(Type) \
    VKM_REFLECT_TRAITS(Type, static inline const bool vkm_listed = ::Vkm::Engine::listModuleBehavior<Type>();)
