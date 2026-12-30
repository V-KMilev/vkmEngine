#pragma once

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "debug/error/engine_error_log.h"
#include "resource/asset/audio_clip_asset.h"
#include "resource/asset/texture_asset.h"
#include "resource/asset_type.h"
#include "resource/handle.h"

namespace Vkm::Engine {

class AssetFolder;
class AssetSet;
class ResourceManager;
class WorldAssets;

struct MeshAsset;
struct TableRow;
struct WorldReads;  ///< What the load of one world has prefetched, and which assets its build has used (WorldAssets).

using AssetNames = std::vector<std::pair<AssetType, std::string>>;  ///< By kind and name.

using DeferredReads = std::vector<std::function<void()>>;  ///< Reads of cooked files that a load put off (Loader::readingLater), until startReads().

using LoadFailures = std::vector<ErrorReport>;  ///< What a load could not bring in (Loader::reportFailure).

/**
 * @brief A function that brings the row of an asset up to date, by cooking what has changed.
 *
 * It must be safe on every thread. A load calls it for an asset whose row is missing or out of date, and for every mesh, because the row of a mesh does not show whether its levels of detail are up to date.
 *
 * @param folder The folder that has the files.
 * @param type   The kind that the load asked for.
 * @param name   The name that the load asked for.
 * @param use    How a texture is read. Ignored for every other kind.
 * @return True when the row is up to date now.
 */
using Cooker = bool (*)(AssetFolder& folder, AssetType type, const std::string& name, const TextureUse& use);

/**
 * @brief Install the function that cooks what a load asks for.
 *
 * Call it before any asset loads.
 *
 * @param cooker Null, as at the start, means that nothing is cooked.
 */
void setCooker(Cooker cooker);

/**
 * @brief Whether a cooker is installed.
 *
 * Such a host makes the lightmap coordinates of the meshes that its worlds hold fixed, and logs one that it cannot make.
 */
bool cooks();

/// Whether a read of @p name in @p folder finds it: its table has a row for it, or a host that cooks has its file.
bool canRead(const AssetFolder& folder, const std::string& name);

/// Whether no asset of @p folder can load: this host does not cook, and the folder has no table.
bool loadsNothing(const AssetFolder& folder);

/**
 * @brief The row that a load takes an asset from: for a mesh the one with lightmap coordinates (LIGHTMAP_USE) when there is one, and else the one of its name and its use.
 *
 * @param folder The folder with the asset.
 * @param type   Its kind.
 * @param name   Its name.
 * @param use    How a texture is read. Ignored for every other kind.
 * @return None when there is no such row. In a host that cooks, also none when the files have changed since.
 */
std::optional<TableRow> servingRow(
    AssetFolder& folder,
    AssetType type,
    const std::string& name,
    const TextureUse& use
);

/**
 * @brief How assets are loaded: into which graph, from which folder, when the files are read, for which world, and where failures are noted.
 *
 * A Loader made from a graph reads the project's folder, with the files of meshes and textures on the thread pool. The functions below return a copy with one thing changed.
 */
class Loader {
    public:
        /**
         * @brief The plain Loader into @p resources.
         *
         * Not explicit, because most callers pass just a graph.
         */
        Loader(ResourceManager& resources);
        ~Loader() = default;

        Loader(const Loader& other) = default;
        Loader& operator=(const Loader& other) = default;

        Loader(Loader && other) = default;
        Loader& operator=(Loader && other) = default;

    public:
        /**
         * @brief A Loader of the engine's own folder.
         *
         * Its assets are hidden and named by their full path, so that they never meet a name of the project.
         */
        static Loader engine(ResourceManager& resources);

        /// A copy that reads meshes and textures on the calling thread, so that the asset is complete when the load returns.
        Loader readingNow() const;

        /// A copy that puts the reads of meshes and textures into @p reads, for their owner to start with startReads().
        Loader readingLater(DeferredReads& reads) const;

        /// A copy that loads for the build of @p world: it takes what that has prefetched, and notes every asset that it returns.
        Loader building(WorldAssets& world) const;

        /**
         * @brief A copy that also adds each failure to @p failures.
         *
         * A read that fails on the thread pool is not in the list, but is reported when its result arrives (awaitAsyncLoads).
         */
        Loader notingFailures(LoadFailures& failures) const;

        /**
         * @brief Report something that this load could not bring in, and note it for notingFailures().
         *
         * Call it on the thread of the load.
         *
         * @param category The subsystem that found it.
         * @param source   What could not be loaded.
         * @param message  The reason, and what was kept.
         */
        void reportFailure(const char* category, std::string source, std::string message) const;

        /**
         * @brief Report an asset that this load could not bring in, the first time that the graph misses it (ResourceManager::noteMissing), and note it once for notingFailures().
         *
         * Call it on the thread of the load.
         *
         * Nothing is said where nothing loads (loadsNothing), as the host says that once.
         *
         * @param type What was asked for.
         * @param name Its name in the folder.
         * @param use  How a texture is read. Ignored for every other kind.
         * @param why  The reason, and what was kept.
         */
        void reportMissing(
            AssetType type,
            const std::string& name,
            const TextureUse& use,
            std::string why
        ) const;

        /// The graph that the assets are loaded into.
        ResourceManager& resources() const { return *m_resources; }

        /// The folder that the assets are read from.
        AssetFolder& folder() const { return *m_folder; }

        /// Whether this reads the engine's own folder.
        bool isEngine() const;

        /// The name that the asset @p name has in the graph: the same, or the full path for an asset of the engine.
        std::string graphName(const std::string& name) const;

        /// Whether meshes and textures are read on the calling thread.
        bool readsNow() const { return m_readsNow; }

        /// Where the reads of meshes and textures are put, or null when they start at once.
        DeferredReads* later() const { return m_later; }

        /// The world that this loads for, or null.
        WorldReads* world() const { return m_world; }

    private:
        ResourceManager* m_resources = nullptr;
        AssetFolder*     m_folder    = nullptr;
        DeferredReads*   m_later     = nullptr;
        WorldReads*      m_world     = nullptr;
        LoadFailures*    m_failures  = nullptr;
        bool             m_readsNow  = false;
};

/**
 * @brief Load the asset called @p name with everything that it names, unless the graph holds it already.
 *
 * A mesh or a texture is a stub until its file is read. A mesh loads its levels of detail with it (loadLevels()). A reference inside the asset that loads nothing is left empty, and a texture is read as color (loadTexture() takes another use).
 *
 * @tparam Asset One of the kinds in VKM_ASSET_KINDS.
 * @param name   An empty name loads nothing.
 * @param loader How to load it.
 * @return The asset. An invalid handle, with the failure reported, when nothing serves the name or the file cannot be read. A mesh or a texture whose file cannot be read stays empty.
 */
template<typename Asset>
Handle<Asset> loadAsset(const std::string& name, const Loader& loader);

/**
 * @brief Load a texture that is read under @p use.
 *
 * Otherwise like loadAsset().
 *
 * @param name   An empty name loads nothing.
 * @param use    How the texture is read where it is used.
 * @param loader How to load it.
 * @return The texture, or an invalid handle with the failure reported.
 */
TextureHandle loadTexture(const std::string& name, const TextureUse& use, const Loader& loader);

/**
 * @brief Load the levels of detail of a mesh, as many as the cook has made from it.
 *
 * The load of the mesh calls it, and whoever puts a read mesh into the graph calls it again, because the read can have cooked them.
 *
 * @param mesh   The name of the full mesh.
 * @param loader How to load them.
 * @return What MeshAsset::levels takes.
 */
std::vector<Handle<MeshAsset>> loadLevels(const std::string& mesh, const Loader& loader);

/**
 * @brief Load an asset of a kind that is only known at run time.
 *
 * Otherwise like loadAsset().
 *
 * @param type   Count loads nothing and returns null.
 * @param name   An empty name loads nothing.
 * @param loader How to load it.
 * @return The key of its handle (Handle::key), valid for @p type. Null, with the failure reported, when it did not load.
 */
StorageIndex loadAsset(AssetType type, const std::string& name, const Loader& loader);

/**
 * @brief Read again, in place, the asset that the graph holds under @p name.
 *
 * Every handle still refers to it. One that can no longer be read stays as it was, which is reported.
 *
 * @param type   Count reads nothing.
 * @param name   The name that it was loaded by.
 * @param use    How a texture is read. Ignored for every other kind.
 * @param loader How to read it.
 * @return True when the graph holds the asset and it was read again. A mesh or a texture has only begun to be read, on the thread pool.
 */
bool reloadAsset(AssetType type, const std::string& name, const TextureUse& use, const Loader& loader);

/// The name that the engine's own asset @p name has in a graph: its full path.
std::string engineAssetName(const std::string& name);

/// Start every read in @p reads on the thread pool, and empty the list.
void startReads(DeferredReads& reads);

/**
 * @brief Read a texture at once on the calling thread, without putting it in any graph.
 *
 * @param folder The engine's or the project's.
 * @param name   The texture's path from the root of @p folder.
 * @param use    How to read it.
 * @return The texture. It has no pixels, and the reason is logged, when nothing serves the name or the file cannot be read.
 */
TextureAsset readTexture(AssetFolder& folder, const std::string& name, const TextureUse& use);

/**
 * @brief Read a sound at once on the calling thread, which may be any, without putting it in any graph.
 *
 * @param folder The engine's or the project's.
 * @param name   The sound's path from the root of @p folder.
 * @return The sound. It is empty, and the reason is logged, when nothing serves the name or the file cannot be read.
 */
AudioClipAsset readSound(AssetFolder& folder, const std::string& name);

/**
 * @brief The assets that the load of one world brings into a graph (SceneLoad).
 *
 * It prefetches what the world's file names, and notes every asset that the build uses.
 *
 * An asset that the graph holds is used as it is. One that has changed since its file was read (Resource::isAsRead) is read again in place by completeUsed().
 */
class WorldAssets {
    public:
        /**
         * @brief Note which assets the graph holds as their files gave them.
         *
         * Call it on the frame.
         *
         * @param resources The graph that the world is loaded into.
         */
        explicit WorldAssets(const ResourceManager& resources);
        ~WorldAssets();

        WorldAssets(const WorldAssets& other) = delete;
        WorldAssets& operator=(const WorldAssets& other) = delete;

        WorldAssets(WorldAssets && other) = delete;
        WorldAssets& operator=(WorldAssets && other) = delete;

    public:
        /**
         * @brief Read the cooked files of the assets that the graph does not hold yet, except meshes and textures.
         *
         * Call it off the frame. A file that cannot be read is left to the build, which reports why.
         *
         * @param names The assets that the world's file names (SceneSerializer::assetNames).
         */
        void prefetch(const AssetNames& names);

        /**
         * @brief Read every used asset that has changed since its file was read again, and add the assets that the used ones name.
         *
         * Call it on the frame, right before the new world replaces the old one.
         *
         * Meshes and textures are read on the thread pool, and their `loading` is true until then. An asset whose file cannot be read stays as it was.
         *
         * @param loader How the named assets are loaded.
         */
        void completeUsed(const Loader& loader);

        /**
         * @brief Every asset that the build asked for.
         *
         * After completeUsed(), every one that those name too.
         */
        const AssetSet& used() const;

        /// Every asset that the build has added to the graph.
        const AssetSet& added() const;

    private:
        friend class Loader;

    private:
        std::unique_ptr<WorldReads> m_reads;
};

} // namespace Vkm::Engine
