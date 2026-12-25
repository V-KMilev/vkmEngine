#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "vkm_log/assert.h"

#include "base/container/slot_allocator.h"
#include "base/container/sparse_set.h"
#include "base/container/storage_index.h"
#include "base/free_name.h"
#include "resource/asset_set.h"
#include "resource/asset_type.h"
#include "resource/resource.h"
#include "resource/handle.h"

namespace Vkm::Engine {

struct AnimationClipAsset;
class AsyncLoadQueue;
struct SkeletonAsset;
struct TextureUse;

/**
 * @brief Assets taken out of a manager (ResourceManager::dropWorldAssets).
 *
 * They are destroyed when this object is, on the thread that destroys it.
 */
class TakenAssets {
    public:
        TakenAssets();
        ~TakenAssets();

        TakenAssets(const TakenAssets& other) = delete;
        TakenAssets& operator=(const TakenAssets& other) = delete;

        TakenAssets(TakenAssets && other) noexcept;
        TakenAssets& operator=(TakenAssets && other) noexcept;

    public:
        /// How many assets it holds.
        size_t size() const;

    private:
        friend class ResourceManager;

        struct Values;  ///< One vector for each row of VKM_ASSET_KINDS.

    private:
        std::unique_ptr<Values> m_values;  ///< Null in an object that was moved from.
};

/**
 * @brief Owns every asset of the engine's kinds (VKM_ASSET_KINDS).
 *
 * Code refers to an asset by a typed handle, and using any other type is a compile error.
 */
class ResourceManager {
    public:
        ResourceManager();
        ~ResourceManager();

        ResourceManager(const ResourceManager& other) = delete;
        ResourceManager& operator=(const ResourceManager& other) = delete;

        ResourceManager(ResourceManager && other) = delete;
        ResourceManager& operator=(ResourceManager && other) = delete;

    public:
        /**
         * @brief Add an asset under its name, and give it a new uid.
         *
         * If an asset of the kind already has the name, this one **replaces its contents in place**, and the handle stays the same.
         *
         * @tparam ResourceType The asset type.
         * @param resource The asset to add, moved from. One without a name gets a free one ("asset", "asset (2)" and so on).
         * @return The asset's handle, the existing one on a replace. A skeleton or a clip with a fault (findSkeletonFault, findClipFault) gives an invalid handle and a log line, and changes nothing.
         */
        template<typename ResourceType>
        auto add(ResourceType && resource) {
            using T = std::remove_cv_t<std::remove_reference_t<ResourceType>>;
            Slot<T>& slot = slotOf<T>();
            if (refused(resource)) return Handle<T>{};

            if (resource.m_name.empty()) ensureUniqueName(slot, resource.m_name, resource);

            std::string filed = fileKey(resource.m_name, resource);
            if (const auto taken = slot.nameIndex.find(filed); taken != slot.nameIndex.end()) {
                return replaceAt<T>(slot, taken->second, std::forward<ResourceType>(resource));
            }

            StorageIndex key = slot.allocator.allocate();
            // Set on the stored asset and not on the argument, as a copy does not take the identity.
            Resource& stored = slot.storage.add(key.index, std::forward<ResourceType>(resource));
            stored.m_uid         = mintUid();
            stored.m_version     = 1;
            stored.m_readVersion = 0;
            stored.m_changes.clear();
            slot.nameIndex.emplace(std::move(filed), key.index);
            added<T>();

            return Handle<T>{key};
        }

        /**
         * @brief Set the asset's name, then add() it.
         *
         * @tparam ResourceType The asset type.
         * @param resource The asset to add, moved from.
         * @param name     The name to give it.
         * @return The handle of the asset that now has @p name.
         */
        template<typename ResourceType>
        auto add(ResourceType && resource, std::string name) {
            resource.m_name = std::move(name);
            return add(std::forward<ResourceType>(resource));
        }

        /**
         * @brief Find an asset by its name, or make it and add it.
         *
         * An existing one is left as it is.
         *
         * @tparam T The asset type.
         * @param name The name to look for, and to give to what @p make returns.
         * @param make Callable that returns a T, called only when no asset has @p name.
         * @return The handle of the asset called @p name.
         */
        template<typename T, typename Make>
        Handle<T> findOrAdd(const std::string& name, Make&& make) {
            if (const Handle<T> found = findByName<T>(name)) return found;
            return add(T(std::forward<Make>(make)()), name);
        }

        /**
         * @brief add() for a hidden asset (Resource::isHidden): the user does not see it, and scenes do not save it.
         *
         * @tparam ResourceType The asset type.
         * @param resource The asset to add, moved from.
         * @param name     The name to give it.
         * @return The handle of the hidden asset.
         */
        template<typename ResourceType>
        auto addPrivate(ResourceType && resource, std::string name) {
            resource.m_hidden = true;
            resource.m_name   = std::move(name);
            return add(std::forward<ResourceType>(resource));
        }

        /**
         * @brief Remove an asset, with its name and its handle.
         *
         * @tparam T Deduced from the handle.
         * @param handle The asset to remove, which must exist. One that names none asserts in a debug build and does nothing in a release build.
         */
        template<typename T>
        void remove(const Handle<T>& handle) {
            Slot<T>& slot   = slotOf<T>();
            const bool live = VKM_GUARD(
                slot.allocator.has(handle.key),
                "ResourceManager::remove: slot %u is not live",
                handle.key.index
            );
            if (!live) return;

            extract(slot, handle.key.index);
        }

        /**
         * @brief Whether the asset a handle names still exists.
         *
         * @tparam T Deduced from the handle.
         * @param handle Any handle, valid or not.
         * @return True when the asset exists.
         */
        template<typename T>
        bool isAlive(const Handle<T>& handle) const {
            return slotOf<T>().allocator.has(handle.key);
        }

        /**
         * @brief The asset a handle names.
         *
         * Use tryGet() when it may not exist.
         *
         * @tparam T Deduced from the handle.
         * @param handle The asset's handle. The asset must exist.
         * @return The stored asset.
         */
        template<typename T>
        const T& get(const Handle<T>& handle) const {
            const Slot<T>& slot = slotOf<T>();
            VKM_ASSERT(slot.allocator.has(handle.key), "ResourceManager::get invalid handle");
            return slot.storage.get(handle.key.index);
        }

        /**
         * @brief The asset a handle names, or null when it names none.
         *
         * @tparam T Deduced from the handle.
         * @param handle Any handle, valid or not.
         * @return The asset, or nullptr.
         */
        template<typename T>
        const T* tryGet(const Handle<T>& handle) const {
            const Slot<T>& slot = slotOf<T>();
            if (!slot.allocator.has(handle.key)) return nullptr;
            return &slot.storage.get(handle.key.index);
        }

        /**
         * @brief The asset a handle names, to change it, or null when it names none.
         *
         * Call commit() after the change.
         *
         * @tparam T Deduced from the handle.
         * @param handle Any handle, valid or not.
         * @return The asset, or nullptr.
         */
        template<typename T>
        T* tryEdit(const Handle<T>& handle) {
            static_assert(!HELD_WHOLE<T>, "a skeleton or a clip changes whole, through add or swapValue");
            Slot<T>& slot = slotOf<T>();
            if (!slot.allocator.has(handle.key)) return nullptr;
            return &slot.storage.get(handle.key.index);
        }

        /**
         * @brief The asset a handle names, to change it.
         *
         * Call commit() after the change. To change the name, use rename().
         *
         * @tparam T Deduced from the handle.
         * @param handle The asset's handle. The asset must exist.
         * @return The stored asset.
         */
        template<typename T>
        T& edit(const Handle<T>& handle) {
            static_assert(!HELD_WHOLE<T>, "a skeleton or a clip changes whole, through add or swapValue");
            Slot<T>& slot = slotOf<T>();
            VKM_ASSERT(slot.allocator.has(handle.key), "ResourceManager::edit invalid handle");
            return slot.storage.get(handle.key.index);
        }

        /**
         * @brief Give an asset another name.
         *
         * Unlike add(), it never replaces the asset that has the name.
         *
         * @param handle  The asset to rename.
         * @param newName The name wanted. An empty one becomes "asset", and one in use gets a " (N)" suffix.
         */
        template<typename T>
        void rename(const Handle<T>& handle, std::string newName) {
            Slot<T>& slot = slotOf<T>();
            VKM_ASSERT(slot.allocator.has(handle.key), "ResourceManager::rename invalid handle");
            T& res = slot.storage.get(handle.key.index);
            // The old name goes first, so that renaming an asset to its own name does not collide with itself.
            dropNameIndex(slot, fileKey(res.m_name, res), handle.key.index);
            ensureUniqueName(slot, newName, res);
            res.m_name = std::move(newName);
            slot.nameIndex[fileKey(res.m_name, res)] = handle.key.index;
            changed<T>();
        }

        /**
         * @brief Exchange the contents of an asset with a value, and commit the change.
         *
         * Each keeps its own name, uid, version and hidden flag. The asset takes the value's Resource::cooked, unless that is 0.
         *
         * @tparam T Deduced from the handle.
         * @param handle The asset to change, which must exist.
         * @param value  The new contents. It receives the old ones.
         * @return Whether the contents were exchanged. False with a log line for a skeleton or a clip with a fault and for a texture read for another use, and false when @p value is the asset itself.
         */
        template<typename T>
        bool swapValue(const Handle<T>& handle, T& value) {
            Slot<T>& slot = slotOf<T>();
            VKM_ASSERT(slot.allocator.has(handle.key), "ResourceManager::swapValue invalid handle");
            T& target = slot.storage.get(handle.key.index);
            if (&target == &value || refused(value) || changesUse(target, value)) return false;

            using std::swap;
            if (value.m_cooked == 0) swap(target.m_cooked, value.m_cooked);
            swap(target, value);
            swap(target.m_version,     value.m_version);
            swap(target.m_readVersion, value.m_readVersion);
            swap(target.m_uid,         value.m_uid);
            swap(target.m_hidden,      value.m_hidden);
            swap(target.m_name,        value.m_name);
            target.change();
            value.m_changes.clear();
            changed<T>();
            return true;
        }

        /**
         * @brief Move the asset's version on after a change.
         *
         * Whatever read the asset then reads all of it again.
         *
         * @tparam T Deduced from the handle.
         * @param handle The changed asset, which must exist.
         */
        template<typename T>
        void commit(const Handle<T>& handle) {
            Slot<T>& slot = slotOf<T>();
            VKM_ASSERT(slot.allocator.has(handle.key), "ResourceManager::commit invalid handle");
            slot.storage.get(handle.key.index).change();
            changed<T>();
        }

        /**
         * @brief commit() for a change that lies in a part of the asset's grid: the texels of a texture's first level, or a terrain's vertices.
         *
         * A reader can then read only those again (Resource::changedSince).
         *
         * @tparam T Deduced from the handle.
         * @param handle  The changed asset, which must exist.
         * @param regions Everything that changed since the last commit. An empty list, or one with only empty regions, says that nothing changed.
         */
        template<typename T>
        void commit(const Handle<T>& handle, std::vector<GridRegion> regions) {
            Slot<T>& slot = slotOf<T>();
            VKM_ASSERT(slot.allocator.has(handle.key), "ResourceManager::commit invalid handle");
            slot.storage.get(handle.key.index).change(std::move(regions));
            changed<T>();
        }

        /**
         * @brief commit() of a change that lies in @p region alone.
         *
         * An empty region says that nothing changed.
         */
        template<typename T>
        void commit(const Handle<T>& handle, const GridRegion& region) {
            commit(handle, std::vector<GridRegion>{region});
        }

        /**
         * @brief Note that an asset holds exactly what its file's read gave it (Resource::isAsRead).
         *
         * No version or revision moves, and any later commit, swapValue or replace ends it.
         *
         * @tparam T Deduced from the handle.
         * @param handle The asset that was just read. It must exist.
         */
        template<typename T>
        void markRead(const Handle<T>& handle) {
            Slot<T>& slot = slotOf<T>();
            VKM_ASSERT(slot.allocator.has(handle.key), "ResourceManager::markRead invalid handle");
            T& asset = slot.storage.get(handle.key.index);
            asset.m_readVersion = asset.m_version;
        }

        /**
         * @brief Find an asset by its name.
         *
         * Of the textures, only one read as plain color is found, and not a cut-out (findTexture).
         *
         * @tparam T The asset type.
         * @param name The name to look for.
         * @return The handle, or an invalid one when no asset has the name.
         */
        template<typename T>
        Handle<T> findByName(const std::string& name) const {
            const Slot<T>& slot = slotOf<T>();
            // Only a texture's key is made from more than its name. Any other kind is looked up without a copy, so the lookup allocates nothing.
            const auto it = [&] {
                if constexpr (std::is_same_v<T, TextureAsset>) return slot.nameIndex.find(textureKey(name));
                else                                           return slot.nameIndex.find(name);
            }();
            if (it == slot.nameIndex.end()) return {};
            return Handle<T>{slot.allocator.handleAt(it->second)};
        }

        /**
         * @brief Find a texture by its name and the use it is read for.
         *
         * @param name The texture's name.
         * @param use  How it is read.
         * @return The handle, or an invalid one when there is no such texture.
         */
        Handle<TextureAsset> findTexture(const std::string& name, const TextureUse& use) const;

        /**
         * @brief The name of an asset of a kind known only at run time.
         *
         * @param type The asset's kind. Count gives an empty name.
         * @param key  The key of a handle of that kind.
         * @return The name, or an empty string when the asset does not exist.
         */
        std::string nameOf(AssetType type, StorageIndex key) const;

        /**
         * @brief Call @p fn with every asset of type T, in storage order.
         *
         * @tparam T  The asset type.
         * @tparam Fn Callable taking (Handle<T>, const T&).
         * @param fn Called for each asset. It must not add or remove a T.
         */
        template<typename T, typename Fn>
        void forEachOfType(Fn&& fn) const {
            const Slot<T>& slot = slotOf<T>();
            slot.storage.forEach([&](uint32_t index, const T& res) {
                fn(Handle<T>{slot.allocator.handleAt(index)}, res);
            });
        }

        /**
         * @brief How many assets of type T there are.
         *
         * @return The count.
         */
        template<typename T>
        size_t countOfType() const {
            return slotOf<T>().storage.size();
        }

        /**
         * @brief Whether an asset belongs to the world, so that a world's load keeps it only if the new world uses it.
         *
         * That is every asset but a hidden one and a font, which belongs to the project.
         *
         * @param type  The asset's kind.
         * @param asset The asset, which says whether it is hidden.
         * @return True for an asset of the world.
         */
        static bool isWorldAsset(AssetType type, const Resource& asset) {
            return type != AssetType::Font && !asset.isHidden();
        }

        /**
         * @brief Every asset of the world that is held now (isWorldAsset).
         *
         * @return The assets, as their handles' keys by kind.
         */
        AssetSet worldAssets() const;

        /// Says whether dropWorldAssets() removes the world asset of this kind and key.
        using Dropped = std::function<bool(AssetType type, StorageIndex key)>;

        /**
         * @brief Remove the world assets (isWorldAsset) that @p dropped names.
         *
         * The caller chooses where the result is destroyed.
         *
         * @param dropped Called once for each world asset. True removes it.
         * @return The removed assets.
         */
        TakenAssets dropWorldAssets(const Dropped& dropped);

        /**
         * @brief Remove every asset but the fonts.
         *
         * Clear the scene first, as the manager does not know who holds handles.
         */
        void clear();

        /**
         * @brief Exchange all assets but the fonts with another manager, and the assets that each misses (noteMissing).
         *
         * A handle from before the swap names an asset of the OTHER manager.
         *
         * @param other The manager to exchange assets with.
         */
        void swap(ResourceManager& other) noexcept;

        /**
         * @brief Note that an asset was asked for and did not load.
         *
         * Only a failed load calls it, so a load that goes well pays nothing.
         *
         * @param type The kind that was asked for.
         * @param name The name that the asset would have here.
         * @param use  How a texture is read. Ignored for every other kind.
         * @return True when it was not missing yet, so that its failure is reported once.
         */
        bool noteMissing(AssetType type, const std::string& name, const TextureUse& use);

        /**
         * @brief Note that an asset has loaded, so that it is no longer missing (noteMissing).
         *
         * Nothing is looked up while nothing is missing.
         */
        void noteLoaded(AssetType type, const std::string& name, const TextureUse& use) {
            if (!m_missing.empty()) m_missing.erase(missingKey(type, name, use));
        }

        /// How many assets were asked for and did not load, and have not loaded since.
        size_t missingAssets() const { return m_missing.size(); }

        /**
         * @brief A number that moves whenever an asset of @p Kinds is added, committed, swapped, replaced, renamed or removed, and when the managers' assets are swapped.
         *
         * Without @p Kinds it covers every asset.
         *
         * @tparam Kinds The asset types whose changes move the number.
         * @return A number that never comes back once it has moved. Never 0, so a cache can use 0 for "not made yet".
         */
        template<typename... Kinds>
        uint64_t revision() const {
            if constexpr (sizeof...(Kinds) == 0) return m_revision;
            else                                 return std::max({m_kinds[placeOf<Kinds>()].any...});
        }

        /**
         * @brief revision() of one kind, except that adding an asset does not move it.
         *
         * Do not use it for a list of assets or for a lookup by name.
         *
         * @tparam T The asset type.
         * @return The number, as revision() describes it.
         */
        template<typename T>
        uint64_t revisionWithoutAdds() const {
            return m_kinds[placeOf<T>()].held;
        }

        /**
         * @brief A number that moves with every swap().
         *
         * Code that keeps handles or versions from one frame to the next drops them when it has moved, as the assets that came in use the same handles and versions again. While it stands, a whole handle names an asset, and the slot alone does not: the slot of a removed asset goes to the next one, under another generation and at the first version again.
         *
         * @return The number, never 0.
         */
        uint64_t epoch() const { return m_epoch; }

        /**
         * @brief The queue where reads on the pool put the meshes and textures they read for this manager, for AsyncLoaderSystem to take.
         *
         * Hold it weakly on the pool, so that a read for a manager that is gone is dropped.
         *
         * @return The queue, never null. swap() exchanges it with the assets.
         */
        const std::shared_ptr<AsyncLoadQueue>& loads() const { return m_loads; }

    private:
        /// Whether the kind changes only as a whole, through add() or swapValue(), which check it for faults.
        template<typename T>
        static constexpr bool HELD_WHOLE = std::is_same_v<T, SkeletonAsset>
            || std::is_same_v<T, AnimationClipAsset>;

        /**
         * @brief A Slot without its asset type.
         */
        class ISlot {
            public:
                ISlot() = default;
                virtual ~ISlot() = default;

                ISlot(const ISlot& other) = delete;
                ISlot& operator=(const ISlot& other) = delete;

                ISlot(ISlot && other) = delete;
                ISlot& operator=(ISlot && other) = delete;
        };

        /**
         * @brief The assets of one kind, with their handles and names.
         */
        template<typename T>
        struct Slot : ISlot {
            SlotAllocator                             allocator;
            SparseSet<T>                              storage;
            std::unordered_map<std::string, uint32_t> nameIndex;  ///< From the key of the asset's name (fileKey) to its slot index.
        };

        /// The value that m_revision had when one kind last changed.
        struct KindRevision {
            uint64_t any  = 1;  ///< After the last change of any sort, as revision() counts them.
            uint64_t held = 1;  ///< After the last change other than an add, as revisionWithoutAdds() counts them.
        };

    private:
        /**
         * @brief The slot of T.
         *
         * A type that is not an asset kind does not compile.
         */
        template<typename T>
        Slot<T>& slotOf() { return static_cast<Slot<T>&>(*m_slots[placeOf<T>()]); }

        /// @copydoc slotOf()
        template<typename T>
        const Slot<T>& slotOf() const { return static_cast<const Slot<T>&>(*m_slots[placeOf<T>()]); }

        /**
         * @brief The key that the name index files an asset under: the name, and for a texture also its use.
         *
         * @tparam T The asset type.
         * @param name  The asset's name.
         * @param asset The asset. Only a texture's use is read.
         * @return The name index's key.
         */
        template<typename T>
        static std::string fileKey(const std::string& name, const T& asset) {
            if constexpr (std::is_same_v<T, TextureAsset>) return textureKey(name, asset.use());
            else                                           return name;
        }

        /// fileKey() for a texture: its name and the spelling of its use, with a separator between.
        static std::string textureKey(const std::string& name, const TextureUse& use);

        /// textureKey() for a texture read as color.
        static std::string textureKey(const std::string& name);

        /// The key of a missing asset (noteMissing): its kind and fileKey().
        static std::string missingKey(AssetType type, const std::string& name, const TextureUse& use);

        /**
         * @brief Whether taking @p value's contents would change the use that the texture @p target is filed under, and log it if so.
         *
         * False for any other kind.
         */
        template<typename T>
        static bool changesUse(const T& target, const T& value) {
            if constexpr (std::is_same_v<T, TextureAsset>) return changedUse(target, value);
            else                                           return false;
        }

        /// changesUse() for a texture.
        static bool changedUse(const TextureAsset& target, const TextureAsset& value);

        /**
         * @brief The index of T in m_kinds.
         *
         * A type that is not an asset kind does not compile.
         */
        template<typename T>
        static constexpr size_t placeOf() {
            static_assert(ASSET_TYPE<T> != AssetType::Count, "not an asset kind the manager holds");
            return static_cast<size_t>(ASSET_TYPE<T>);
        }

        /// Note that an asset of kind T was added.
        template<typename T>
        void added() { m_kinds[placeOf<T>()].any = ++m_revision; }

        /// Note that an asset of kind T that was already there has changed.
        template<typename T>
        void changed() {
            added<T>();
            m_kinds[placeOf<T>()].held = m_revision;
        }

        /**
         * @brief Remove @p name from the name index if it still leads to @p index.
         *
         * @param slot  The kind's slot.
         * @param name  The key to remove, as fileKey() makes it.
         * @param index The slot index it should lead to.
         */
        template<typename T>
        static void dropNameIndex(Slot<T>& slot, const std::string& name, uint32_t index) {
            auto it = slot.nameIndex.find(name);
            if (it != slot.nameIndex.end() && it->second == index) {
                slot.nameIndex.erase(it);
            }
        }

        /**
         * @brief Remove an asset from its slot, with its name and its handle.
         *
         * @param slot  The kind's slot.
         * @param index The asset's slot index. The asset must exist.
         * @return The asset that was removed.
         */
        template<typename T>
        T extract(Slot<T>& slot, uint32_t index) {
            T& stored = slot.storage.get(index);
            dropNameIndex(slot, fileKey(stored.m_name, stored), index);
            T taken(std::move(stored));
            slot.storage.remove(index);
            slot.allocator.free(slot.allocator.handleAt(index));
            changed<T>();
            return taken;
        }

        /**
         * @brief dropWorldAssets() for one kind.
         *
         * The removed assets go into @p into.
         */
        template<typename T>
        void dropKind(const Dropped& dropped, std::vector<T>& into);

        /**
         * @brief Put @p resource in place of an asset, which keeps its handle and name and gets a new uid.
         *
         * The version goes on from the old one, and whether the asset is hidden comes with the new contents.
         *
         * @tparam T            The asset type.
         * @tparam ResourceType The incoming value's type, T or a reference to one.
         * @param slot     The kind's slot.
         * @param index    The slot index of the asset to replace.
         * @param resource The new contents, moved from.
         * @return The asset's handle, the same as before.
         */
        template <typename T, typename ResourceType>
        Handle<T> replaceAt(Slot<T>& slot, uint32_t index, ResourceType && resource) {
            T& target = slot.storage.get(index);

            // First, as @p resource may be the stored asset itself, and moving from it would also move its name away.
            const uint64_t version     = target.m_version;
            const uint64_t readVersion = target.m_readVersion;
            std::string name = std::move(target.m_name);

            // Resource has no copy assignment.
            T incoming(std::forward<ResourceType>(resource));
            using std::swap;
            swap(target, incoming);

            target.m_name        = std::move(name);
            target.m_uid         = mintUid();
            target.m_version     = version;
            target.m_readVersion = readVersion;
            target.change();
            changed<T>();
            return Handle<T>{slot.allocator.handleAt(index)};
        }

        /**
         * @brief Change a name until it is not empty and no other asset in the slot has it.
         *
         * An empty one becomes "asset", and one in use gets the lowest free " (N)" suffix.
         *
         * @param slot  The kind's slot.
         * @param name  The name to change.
         * @param asset The asset that will have the name. A texture's use is part of its key.
         */
        template<typename T>
        static void ensureUniqueName(const Slot<T>& slot, std::string& name, const T& asset) {
            if (name.empty()) name = "asset";
            name = firstFreeName(name, [&](const std::string& candidate) {
                return slot.nameIndex.count(fileKey(candidate, asset)) > 0;
            });
        }

        /**
         * @brief Whether an asset has a fault and must not be added, logged if so.
         *
         * Only a skeleton or a clip can be refused.
         *
         * @tparam T The asset type.
         * @param asset The asset to check.
         * @return True when the asset must not be taken.
         */
        template<typename T>
        static bool refused(const T& asset) {
            if constexpr (std::is_same_v<T, SkeletonAsset>) {
                return refusedSkeleton(asset);
            } else if constexpr (std::is_same_v<T, AnimationClipAsset>) {
                return refusedClip(asset);
            } else {
                return false;
            }
        }

        /// refused() for a skeleton: whether findSkeletonFault() finds a fault.
        static bool refusedSkeleton(const SkeletonAsset& skeleton);

        /// refused() for a clip: whether findClipFault() finds a fault.
        static bool refusedClip(const AnimationClipAsset& clip);

        /**
         * @brief Give the next asset uid, which no asset in this process has had.
         *
         * It is defined in vkm_core and not in the header, as on Windows a module DLL that compiles add() would keep a count of its own.
         *
         * @return The uid.
         */
        static uint64_t mintUid();

    private:
        std::array<std::unique_ptr<ISlot>, static_cast<size_t>(AssetType::Count)> m_slots;    ///< The Slot of each kind, by AssetType. Never null.
        std::shared_ptr<AsyncLoadQueue>                                           m_loads;
        std::unordered_set<std::string>                                           m_missing;  ///< The assets that were asked for and did not load, by missingKey().

        uint64_t m_epoch    = 1;  ///< From 1, so that a cache can use 0 for "never synced".
        uint64_t m_revision = 1;  ///< From 1 for the same reason.

        std::array<KindRevision, static_cast<size_t>(AssetType::Count)> m_kinds;  ///< By AssetType. swap() does not exchange them, so no number comes back.
};

} // namespace Vkm::Engine
