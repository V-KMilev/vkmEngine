#pragma once

#include <memory>
#include <string>
#include <type_traits>

#include "resource/handle.h"

namespace Vkm::Engine {

/**
 * @brief A name held through one pointer, which is null while there is no name. A copy copies the text.
 */
class MissingName {
    public:
        MissingName() = default;
        ~MissingName() = default;

        MissingName(const MissingName& other) : m_name(copyOf(other)) {}
        MissingName& operator=(const MissingName& other) {
            if (this != &other) m_name = copyOf(other);
            return *this;
        }

        MissingName(MissingName && other) noexcept = default;
        MissingName& operator=(MissingName && other) noexcept = default;

    public:
        /// Keep @p name. An empty one keeps nothing.
        MissingName& operator=(const std::string& name) {
            m_name = name.empty() ? nullptr : std::make_unique<std::string>(name);
            return *this;
        }

        bool empty() const { return !m_name; }

        /// The name kept, or an empty string.
        const std::string& str() const {
            static const std::string s_none;
            return m_name ? *m_name : s_none;
        }

    private:
        static std::unique_ptr<std::string> copyOf(const MissingName& other) {
            return other.m_name ? std::make_unique<std::string>(*other.m_name) : nullptr;
        }

    private:
        std::unique_ptr<std::string> m_name;
};

/**
 * @brief A component's or a behavior's reference to an asset, such as `AssetRef<AudioClipAsset> footstep;`. It is used as the handle it holds: `resources().get(footstep)`.
 *
 * @tparam T The asset struct it refers to, which must have an ASSET_TYPE (resource/asset_type.h).
 */
template<typename T>
struct AssetRef : Handle<T> {
    MissingName missingName;  ///< The name a file gave for an asset that was not found, kept for the next save. Empty while the handle names an asset.

    AssetRef() = default;

    /// Refer to the asset @p handle names. A name kept before is dropped.
    AssetRef(Handle<T> handle) : Handle<T>(handle) {}
};

static_assert(
    sizeof(AssetRef<int>) == 16,
    "an asset reference is its handle and one pointer: components walked every frame hold them"
);

/// Whether T is an AssetRef.
template<typename T> struct IsAssetRef              : std::false_type {};
template<typename A> struct IsAssetRef<AssetRef<A>> : std::true_type  {};

} // namespace Vkm::Engine
