#define VKM_LOG_CATEGORY "RESOURCE"

#include "resource/resource_manager.h"

#include <atomic>
#include <memory>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "resource/asset_type.h"
#include "resource/async_load_queue.h"
#include "resource/asset/animation_clip_asset.h"
#include "resource/asset/audio_clip_asset.h"
#include "resource/asset/font_asset.h"
#include "resource/asset/material_asset.h"
#include "resource/asset/mesh_asset.h"
#include "resource/asset/skeleton_asset.h"
#include "resource/asset/terrain_asset.h"
#include "resource/asset/texture_asset.h"

namespace Vkm::Engine {

namespace {

std::atomic<uint64_t> g_nextUid{0};

} // namespace

struct TakenAssets::Values {
#define VKM_TAKEN_KIND(tag, type, name, dir, cooked) std::declval<std::tuple<std::vector<type>>>(),
    using Kinds = decltype(std::tuple_cat(VKM_ASSET_KINDS(VKM_TAKEN_KIND) std::declval<std::tuple<>>()));
#undef VKM_TAKEN_KIND

    Kinds kinds;
};

TakenAssets::TakenAssets() : m_values(std::make_unique<Values>()) {}

TakenAssets::~TakenAssets() = default;

TakenAssets::TakenAssets(TakenAssets && other) noexcept = default;

TakenAssets& TakenAssets::operator=(TakenAssets && other) noexcept = default;

size_t TakenAssets::size() const {
    if (!m_values) return 0;
    return std::apply([](const auto&... kind) { return (kind.size() + ... + size_t{0}); }, m_values->kinds);
}

uint64_t ResourceManager::mintUid() {
    return ++g_nextUid;
}

std::string ResourceManager::textureKey(const std::string& name, const TextureUse& use) {
    // No name from a file or a field holds a newline, so the key splits in only one place.
    return name + '\n' + use.spelled();
}

std::string ResourceManager::textureKey(const std::string& name) {
    return textureKey(name, TextureUse{});
}

std::string ResourceManager::missingKey(AssetType type, const std::string& name, const TextureUse& use) {
    const std::string filed = type == AssetType::Texture ? textureKey(name, use) : name;
    return std::to_string(static_cast<int>(type)) + '\n' + filed;
}

bool ResourceManager::noteMissing(AssetType type, const std::string& name, const TextureUse& use) {
    return m_missing.insert(missingKey(type, name, use)).second;
}

bool ResourceManager::changedUse(const TextureAsset& target, const TextureAsset& value) {
    if (target.use() == value.use()) return false;
    LOG_ERROR(
        "Texture '%s' is read as %s; contents read as %s would file it apart from its name, so they are not taken",
        target.name().c_str(),
        target.use().spelled().c_str(),
        value.use().spelled().c_str()
    );
    return true;
}

Handle<TextureAsset> ResourceManager::findTexture(const std::string& name, const TextureUse& use) const {
    const Slot<TextureAsset>& slot = slotOf<TextureAsset>();
    const auto it = slot.nameIndex.find(textureKey(name, use));
    if (it == slot.nameIndex.end()) return {};
    return Handle<TextureAsset>{slot.allocator.handleAt(it->second)};
}

bool ResourceManager::refusedSkeleton(const SkeletonAsset& skeleton) {
    const std::string fault = findSkeletonFault(skeleton);
    if (fault.empty()) return false;
    LOG_ERROR(
        "Skeleton '%s' cannot be posed - %s; the manager does not take it",
        skeleton.name().c_str(),
        fault.c_str()
    );
    return true;
}

bool ResourceManager::refusedClip(const AnimationClipAsset& clip) {
    const std::string fault = findClipFault(clip);
    if (fault.empty()) return false;
    LOG_ERROR(
        "Clip '%s' cannot be played - %s; the manager does not take it",
        clip.name().c_str(),
        fault.c_str()
    );
    return true;
}

ResourceManager::ResourceManager()
    : m_loads(std::make_shared<AsyncLoadQueue>())
{
#define VKM_MAKE_SLOT(tag, type, name, dir, cooked) m_slots[placeOf<type>()] = std::make_unique<Slot<type>>();
    VKM_ASSET_KINDS(VKM_MAKE_SLOT)
#undef VKM_MAKE_SLOT
}

ResourceManager::~ResourceManager() = default;

void ResourceManager::clear() {
    ResourceManager empty;
    swap(empty);
}

void ResourceManager::swap(ResourceManager& other) noexcept {
    m_slots.swap(other.m_slots);
    // The reads under way land in the manager their assets went to.
    m_loads.swap(other.m_loads);
    m_missing.swap(other.m_missing);
    // The fonts go back to the manager that had them, as they belong to the project.
    m_slots[placeOf<FontAsset>()].swap(other.m_slots[placeOf<FontAsset>()]);
    for (ResourceManager* each : {this, &other}) {
        ++each->m_epoch;
        ++each->m_revision;
        each->m_kinds.fill({each->m_revision, each->m_revision});
    }
    LOG_INFO("Swap committed");
}

AssetSet ResourceManager::worldAssets() const {
    AssetSet world;
#define VKM_WORLD_KIND(tag, Asset, kindName, dir, cooked)                         \
    forEachOfType<Asset>([&](Handle<Asset> handle, const Asset& asset) {          \
        if (isWorldAsset(AssetType::tag, asset)) world.add(handle);               \
    });
    VKM_ASSET_KINDS(VKM_WORLD_KIND)
#undef VKM_WORLD_KIND
    return world;
}

template<typename T>
void ResourceManager::dropKind(const Dropped& dropped, std::vector<T>& into) {
    Slot<T>& slot = slotOf<T>();
    std::vector<uint32_t> gone;
    slot.storage.forEach([&](uint32_t index, const T& asset) {
        if (isWorldAsset(ASSET_TYPE<T>, asset) && dropped(ASSET_TYPE<T>, slot.allocator.handleAt(index))) {
            gone.push_back(index);
        }
    });
    into.reserve(into.size() + gone.size());
    for (const uint32_t index : gone) into.push_back(extract(slot, index));
}

TakenAssets ResourceManager::dropWorldAssets(const Dropped& dropped) {
    TakenAssets taken;
#define VKM_DROP_KIND(tag, Asset, kindName, dir, cooked) \
    dropKind<Asset>(dropped, std::get<std::vector<Asset>>(taken.m_values->kinds));
    VKM_ASSET_KINDS(VKM_DROP_KIND)
#undef VKM_DROP_KIND
    return taken;
}

std::string ResourceManager::nameOf(AssetType type, StorageIndex key) const {
    switch (type) {
#define VKM_NAME_OF(tag, Asset, kindName, dir, cooked)               \
        case AssetType::tag: {                                       \
            const Handle<Asset> handle{key};                         \
            return isAlive(handle) ? get(handle).name() : std::string(); \
        }
        VKM_ASSET_KINDS(VKM_NAME_OF)
#undef VKM_NAME_OF
        case AssetType::Count: break;
    }
    return {};
}

} // namespace Vkm::Engine
