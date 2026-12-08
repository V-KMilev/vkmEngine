#pragma once

#include <cstddef>
#include <cstdint>
#include <iterator>
#include <string_view>
#include <type_traits>

#include "base/reflect/enum_names.h"

namespace Vkm::Engine {

/**
 * @brief The list of asset kinds, as X(tag, C++ type, serialized name, section, cooked kind).
 *
 * The section is the key that a scene file lists the kind's assets under.
 *
 * The name, the section and the cooked kind are part of the file formats, so they must not change. Rows may be reordered (docs/recipes/add-an-asset-kind.md).
 */
#define VKM_ASSET_KINDS(X)                                                \
    X(Mesh,          MeshAsset,          "mesh",          meshes,    1) \
    X(Texture,       TextureAsset,       "texture",       textures,  2) \
    X(Material,      MaterialAsset,      "material",      materials, 6) \
    X(Skeleton,      SkeletonAsset,      "skeleton",      skeletons, 3) \
    X(AnimationClip, AnimationClipAsset, "animationClip", clips,     4) \
    X(AudioClip,     AudioClipAsset,     "audioClip",     sounds,    5) \
    X(Terrain,       TerrainAsset,       "terrain",       terrains,  7) \
    X(Font,          FontAsset,          "font",          fonts,     8)

/**
 * @brief The asset kinds, with one enumerator for each row of VKM_ASSET_KINDS.
 */
#define VKM_ASSET_ENUMERATOR(tag, type, name, dir, cooked) tag,
enum class AssetType : uint8_t {
    VKM_ASSET_KINDS(VKM_ASSET_ENUMERATOR)

    Count
};
#undef VKM_ASSET_ENUMERATOR

#define VKM_ASSET_FORWARD_DECL(tag, type, name, dir, cooked) struct type;
VKM_ASSET_KINDS(VKM_ASSET_FORWARD_DECL)
#undef VKM_ASSET_FORWARD_DECL

inline constexpr AssetType ASSET_DEPENDENCY_ORDER[] = {
    AssetType::Texture,
    AssetType::Material,
    AssetType::Skeleton,
    AssetType::AnimationClip,
    AssetType::Mesh,
    AssetType::AudioClip,
    AssetType::Font,
    AssetType::Terrain,
};  ///< The order in which the kinds load and cook: each comes after the kinds it refers to.

static_assert([] {
    for (size_t kind = 0; kind < static_cast<size_t>(AssetType::Count); ++kind) {
        size_t seen = 0;
        for (const AssetType type : ASSET_DEPENDENCY_ORDER) seen += static_cast<size_t>(type) == kind ? 1 : 0;
        if (seen != 1) return false;
    }
    return std::size(ASSET_DEPENDENCY_ORDER) == static_cast<size_t>(AssetType::Count);
}(), "each VKM_ASSET_KINDS row needs one place in ASSET_DEPENDENCY_ORDER");

#define VKM_ASSET_ROW(tag, type, name, dir, cooked) {name, #dir, cooked},
static_assert([] {
    const struct {
        std::string_view name;
        std::string_view section;
        uint16_t         cooked;
    } rows[] = {VKM_ASSET_KINDS(VKM_ASSET_ROW)};
    for (size_t a = 0; a < std::size(rows); ++a) {
        if (rows[a].cooked == 0) return false;
        for (size_t b = a + 1; b < std::size(rows); ++b) {
            if (rows[a].name == rows[b].name || rows[a].section == rows[b].section || rows[a].cooked == rows[b].cooked) return false;
        }
    }
    return true;
}(), "each VKM_ASSET_KINDS row needs a name, a section and a nonzero cooked kind of its own");
#undef VKM_ASSET_ROW

/**
 * @brief The AssetType of an asset struct, or Count for a type that is not in VKM_ASSET_KINDS.
 */
template<typename Asset>
inline constexpr AssetType ASSET_TYPE = AssetType::Count;

#define VKM_ASSET_TRAIT(tag, type, name, dir, cooked) \
    template<> inline constexpr AssetType ASSET_TYPE<type> = AssetType::tag;
VKM_ASSET_KINDS(VKM_ASSET_TRAIT)
#undef VKM_ASSET_TRAIT

/**
 * @brief The number that a cooked file of @p Asset has in its header, or 0 for a type that is not an asset kind.
 */
template<typename Asset>
inline constexpr uint16_t COOKED_KIND = 0;

#define VKM_COOKED_KIND_TRAIT(tag, type, name, dir, cooked) \
    template<> inline constexpr uint16_t COOKED_KIND<type> = cooked;
VKM_ASSET_KINDS(VKM_COOKED_KIND_TRAIT)
#undef VKM_COOKED_KIND_TRAIT

/// One row of VKM_ASSET_KINDS as a value, with the asset struct as Type.
template<typename Asset>
struct AssetKind {
    using Type = Asset;
};

/**
 * @brief Call @p fn with the AssetKind of @p type, for a kind that is only known at run time.
 *
 * @tparam Fn Callable that takes any AssetKind and returns the same type for each.
 * @return What @p fn returns, or a value-initialized result for Count.
 */
template<typename Fn>
constexpr auto withAssetKind(AssetType type, Fn&& fn) {
    switch (type) {
#define VKM_WITH_ASSET_KIND(tag, Asset, name, dir, cooked) case AssetType::tag: return fn(AssetKind<Asset>{});
        VKM_ASSET_KINDS(VKM_WITH_ASSET_KIND)
#undef VKM_WITH_ASSET_KIND
        case AssetType::Count: break;
    }
    using Result = decltype(fn(AssetKind<MeshAsset>{}));
    if constexpr (!std::is_void_v<Result>) return Result{};
}

/**
 * @brief Call @p fn with the AssetKind of each row of VKM_ASSET_KINDS, in order.
 *
 * @tparam Fn Callable that takes any AssetKind.
 */
template<typename Fn>
void forEachAssetKind(Fn&& fn) {
#define VKM_EACH_ASSET_KIND(tag, Asset, name, dir, cooked) fn(AssetKind<Asset>{});
    VKM_ASSET_KINDS(VKM_EACH_ASSET_KIND)
#undef VKM_EACH_ASSET_KIND
}

/**
 * @brief The number that a cooked file of @p type has in its header.
 */
constexpr uint16_t cookedKindOf(AssetType type) {
    return withAssetKind(type, [](auto kind) { return COOKED_KIND<typename decltype(kind)::Type>; });
}

} // namespace Vkm::Engine

#define VKM_ASSET_NAME(tag, type, name, dir, cooked) name,
VKM_ENUM_NAMES(::Vkm::Engine::AssetType, VKM_ASSET_KINDS(VKM_ASSET_NAME))
#undef VKM_ASSET_NAME
