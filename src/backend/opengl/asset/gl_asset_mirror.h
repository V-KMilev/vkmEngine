#pragma once

#include <cstdint>
#include <deque>
#include <memory>
#include <optional>
#include <variant>
#include <vector>

#include "vkm_opengl/buffer/buffer.h"
#include "vkm_opengl/buffer/stream_ring.h"

#include "core/frame_job.h"
#include "resource/asset/mesh_asset.h"
#include "resource/asset/material_asset.h"
#include "resource/asset/texture_asset.h"
#include "resource/asset/font_asset.h"

#include "asset/gl_mesh.h"
#include "asset/gl_material.h"
#include "asset/gl_asset_programs.h"
#include "asset/gl_asset_texture.h"
#include "asset/gl_image.h"
#include "asset/gl_layer_maps.h"
#include "asset/gl_texture_pages.h"

namespace Vkm::OpenGL {
    class Texture;
}

namespace Vkm::Engine {

struct ObjectDraw;
struct RenderObjects;
struct RenderView;
struct UIDrawData;
class GLSpentTextures;
class ResourceManager;

/**
 * @brief GPU-side mirror of the assets a frame references, one table per kind, indexed by handle.id().
 *
 * An asset goes up ahead of the frame that first draws it, or at once in that frame where it is not up yet.
 */
class GLAssetMirror {
    public:
        /**
         * @brief Uploads through @p programs, every mirror's.
         *
         * @param programs The backend's, outliving this mirror.
         * @param spent    Takes layered materials' and the decals' arrays out of use; the backend's, outliving this mirror.
         */
        GLAssetMirror(GLAssetPrograms& programs, GLSpentTextures& spent);
        ~GLAssetMirror();

        GLAssetMirror(const GLAssetMirror& other) = delete;
        GLAssetMirror& operator=(const GLAssetMirror& other) = delete;

        GLAssetMirror(GLAssetMirror && other) = delete;
        GLAssetMirror& operator=(GLAssetMirror && other) = delete;

    public:
        /**
         * @brief Uploads or refreshes every asset @p view references: what the frame draws at once, the rest by the jobs ahead of need.
         *
         * @param view      Its drawables, decals and overlay name the assets.
         * @param resources Resolves the handles to the assets to upload; the jobs read it until endFrame().
         */
        void sync(const RenderView& view, const ResourceManager& resources);

        /**
         * @brief Ends the frame: the jobs answer none until the next sync(), the uploads' streams turn, and the pools free what they let go RETIRE_FRAMES frame ends ago.
         *
         * Call it after the frame's own stream has ended.
         */
        void endFrame();

        /**
         * @brief The jobs that do ahead of need what sync() leaves: Uploads puts assets up; Fills fills layered materials' arrays and the decal arrays.
         *
         * They run between sync() and endFrame(), outside every pass.
         */
        FrameJob uploadsJob() { return {*this, &GLAssetMirror::uploadsNext, &GLAssetMirror::uploadsRun}; }
        FrameJob fillsJob()   { return {*this, &GLAssetMirror::fillsNext, &GLAssetMirror::fillsRun}; }

        /// Where its textures' pixels are, for a picture that is no asset of the graph.
        GLTexturePages&       texturePages()       { return m_pages; }
        const GLTexturePages& texturePages() const { return m_pages; }

        /**
         * @brief How much is left ahead of need now: assets in the queue, layered materials whose arrays have a piece to make or fill, and the decal arrays where they have one.
         *
         * @return The count after the last sync() and the pieces its jobs have done since.
         */
        uint32_t deferred() const;

        /// The number of the newest asset that entered the queue: each that enters takes the next.
        uint64_t queued() const { return m_queued; }

        /**
         * @brief How many of the assets queued by @p mark are neither up nor gone.
         *
         * A layered material counts once more until its arrays are whole.
         *
         * @param mark What queued() answered.
         * @return The count after the last sync() and its jobs' pieces since. What enters later adds nothing.
         */
        uint32_t leftUpTo(uint64_t mark) const;

        /**
         * @brief Whether @p handle's asset still waits for its first whole copy: it waits its turn, or it or a map of it is decoding.
         *
         * A material's maps, layers and arrays count with it.
         *
         * @param handle The mesh or the material, as the last sync() found it.
         * @return False for an empty or stale handle, for an asset that has a copy, and for a texture that cannot go up (textureFailed()).
         */
        bool isComing(const MeshHandle& handle) const;
        bool isComing(const MaterialHandle& handle) const;

        /**
         * @brief Uploads @p handle's material and every texture it binds, a layered one's layers with theirs.
         *
         * Outside a sync(), a layered one's arrays are filled at once too.
         *
         * @param handle    Material to upload; an empty handle does nothing.
         * @param resources Resolves the handle and its textures.
         */
        void ensureMaterial(const MaterialHandle& handle, const ResourceManager& resources);

        /**
         * @brief Drops every cached GPU object, for a replaced asset graph, which reuses handle indices, generations and versions.
         */
        void invalidate();

        /**
         * @brief Offers the frame's anisotropy to every texture page and layered material; pages and arrays made later take it too.
         *
         * Font atlases keep the font's own.
         *
         * @param maxAnisotropy Requested degree; clamped per texture to what the driver reports.
         */
        void setTextureAnisotropy(float maxAnisotropy);

        /**
         * @brief Uploads @p handle's texture outside a sync(), for a tool that shows it rather than draws it.
         *
         * @param handle Texture to upload; an empty handle does nothing.
         * @param resources Resolves the handle to its pixels.
         */
        void ensureTexture(const TextureHandle& handle, const ResourceManager& resources);

        /**
         * @brief Uploads @p mesh and @p material with its maps outside a sync(), for a caller drawing them alone; sync() tracks the frame's objects between calls.
         *
         * @param mesh      Mesh to upload; an empty handle does nothing.
         * @param material  Material to upload; the same.
         * @param resources Resolves both.
         */
        void ensureDrawn(
            const MeshHandle& mesh,
            const MaterialHandle& material,
            const ResourceManager& resources
        );

        /**
         * @brief Resolves a handle to its synced GPU object.
         *
         * Do not keep the pointer, or a texture's place, across a sync().
         *
         * @param handle The asset asked for.
         * @return Its GPU object; null for an empty or stale handle, and until a first upload is whole.
         */
        const GLMesh*         getMesh(const MeshHandle& handle) const;
        const GLMaterial*     getMaterial(const MaterialHandle& handle) const;
        const GLAssetTexture* getTexture(const TextureHandle& handle) const;
        const Vkm::OpenGL::Texture* getFontAtlas(const FontHandle& handle) const;

        /**
         * @brief Whether the mirror of @p handle holds its asset at @p version, its last piece up (RenderBackend::isUploaded).
         *
         * @param handle  The texture or mesh asked about.
         * @param version Its asset's version now.
         * @return True when that upload has happened.
         */
        bool isUploaded(const TextureHandle& handle, uint64_t version) const;
        bool isUploaded(const MeshHandle& handle, uint64_t version) const;

        /**
         * @brief Which upload @p handle's pixels came from (GLAssetTexture::uploadId).
         *
         * @param handle The texture asked about.
         * @return The upload, or 0 while getTexture() would answer null.
         */
        uint64_t textureUploadId(const TextureHandle& handle) const;

        /**
         * @brief Whether @p handle came with pixels that cannot go up (findTextureFault) and none have since.
         *
         * getTexture() answers the copy drawn before, if any.
         *
         * @param handle The texture asked about.
         * @return False while it is still loading, and until a sync saw it.
         */
        bool textureFailed(const TextureHandle& handle) const;

        /**
         * @brief The magenta and black checker bound where a texture is missing: the engine's own (EngineImages::MISSING), nearest with no mips.
         *
         * @return The placeholder texture; one that samples black when the engine's folder does not serve it.
         */
        const GLAssetTexture& missingTexture() const { return *m_missingTexture; }

        /// What a layered material, or a decal, draws with until its arrays are filled: white albedo, flat normals, and ones for occlusion, roughness and metallic.
        const GLLayerMaps& neutralMaps() const { return m_neutralMaps; }

        /// The maps of the materials the view's decals lay (DecalSet::materials), a layer each (decalLayerOf()).
        const GLLayerMaps& decalMaps() const { return m_decalMaps; }

        /**
         * @brief @p handle's layer of decalMaps().
         *
         * @return None for a material no decal has laid since its layer went to another, and for one past GLTexturePages::MOST_LAYERS in a frame.
         */
        std::optional<uint32_t> decalLayerOf(const MaterialHandle& handle) const;

        /**
         * @brief What a draw showing @p handle binds: its GPU copy once its pixels arrived, else the missing checker.
         *
         * @param handle The texture asked for.
         * @return The copy, with what it was uploaded as (GLAssetTexture::isColor).
         */
        const GLAssetTexture& textureOrMissing(const TextureHandle& handle) const;

        /**
         * @brief Moves at each upload or removal of a mesh.
         *
         * Counts from 1.
         */
        uint64_t meshesRevision() const { return m_meshesRevision; }

        /// Moves with meshesRevision(), and when an upload or removal changes a material's GLMaterial::cut().
        uint64_t castersRevision() const { return m_castersRevision; }

        /// Moves with castersRevision(), and at each upload or removal that changes a material's GLMaterial::look(), or takes a material away.
        uint64_t looksRevision() const { return m_looksRevision; }

    private:
        /**
         * @brief One asset's GPU copy, versioned, at its handle's id in its kind's table.
         *
         * @tparam GLT The GL resource type stored (GLMesh, GLMaterial, GLAssetTexture, GLImage).
         */
        template <typename GLT>
        struct Slot {
            std::unique_ptr<GLT>  gl;                       ///< The copy drawn: null until a first upload is whole.
            std::unique_ptr<GLT>  coming;                   ///< A mesh or a texture going up a piece at a time (putPiece()), of the version walked; it takes gl's place once whole.
            uint64_t              version    = 0;           ///< The asset version last brought up; 0 for none.
            uint64_t              walked     = 0;           ///< The asset version the last walk found (queueStale()); 0 for none.
            uint64_t              checked    = 0;           ///< The sync stamp it was last checked under.
            uint64_t              turn       = 0;           ///< The number it last entered the queue by (Owed::turn); 0 for never.
            uint32_t              generation = UINT32_MAX;  ///< Its handle's; a mismatch means the slot was recycled. No handle has the empty slot's.
            bool                  owed       = false;       ///< Whether it waits its turn in m_owed.
            bool                  whole      = false;       ///< Whether a mesh or a texture goes up in one piece: it changed while its pieces came.
            bool                  refused    = false;       ///< Whether its pixels could not go up (findTextureFault), and none have since.
            std::vector<uint32_t> readers;                  ///< The ids of the materials that read it, now or before, in rising order.
        };

        /// An asset waiting its turn to go up ahead of need.
        struct Owed {
            std::variant<MeshHandle, MaterialHandle, TextureHandle, FontHandle> asset;
            uint64_t                                                            turn = 0;  ///< Its number in the queue, rising along it.
        };

        /// What the jobs count their pieces in (FrameJob::Piece::meter).
        enum class Meter : uint8_t {
            MeshPage,     ///< Uploads: a mesh page made and laid out, in its bytes.
            TexturePage,  ///< Uploads: a texture page made and laid out, in its bytes.
            BlockPage,    ///< Uploads: a page of materials' blocks made, in its bytes.
            Block,        ///< Uploads: a material's block, one.
            Mesh,         ///< Uploads: a mesh's bytes written into the pool.
            Carried,      ///< Uploads: a texture's bytes carried, rows of a level.
            Built,        ///< Uploads: a texture's texels built, rows of a level of a chain built at upload.
            Whole,        ///< Uploads: a texture's bytes carried in one piece, all of it or the regions it changed in, its chain built over them.
            Font,         ///< Uploads: a font's atlas carried in one piece, its levels made over it, in its texels.
            Array,        ///< Fills: a layered material's array made, in texels of its layers' chains.
            Layer,        ///< Fills: a layer of one filled, in texels of its chain.
        };

        /// What the Uploads job does with the asset first in turn.
        enum class Way : uint8_t {
            None,     ///< None waits, or the first waits for a frame whose stream holds it.
            Room,     ///< Its page first, which the job makes (Plan::room).
            Block,    ///< A material's block, whole.
            Whole,    ///< Whole into the copy drawn: a band at the most, one that changed while its pieces came (Slot::whole), or a font's atlas.
            Regions,  ///< A texture's changed regions into the copy drawn: a band at the most.
            Pieces,   ///< A mesh or a texture a piece at a time beside the copy drawn (Slot::coming).
        };

        /// A page to make, of the pool its meter names: the mesh pool, the texture pages or the materials' blocks.
        struct Growth {
            Meter                meter    = Meter::MeshPage;       ///< MeshPage, TexturePage or BlockPage.
            VertexLayout         layout   = VertexLayout::Static;  ///< A mesh page's layout.
            uint32_t             vertices = 0;                     ///< The vertices of the mesh a mesh page is made for; none when made ahead.
            uint32_t             indices  = 0;                     ///< Its indices; none when made ahead.
            GLTexturePages::Kind kind;                             ///< A texture page's kind.
            uint32_t             layers   = 0;                     ///< Its layers.
        };

        /// What the Uploads job does next: the way, and the piece it is.
        struct Plan {
            Way             way = Way::None;
            FrameJob::Piece piece;
            Growth          room;  ///< The page made first, of Way::Room.
        };

        /// A piece of a layered material's arrays, or of the decal arrays where material is empty.
        struct Fill {
            MaterialHandle    material;
            GLLayerMaps::Work work;
        };

    private:
        /// The table of the copies of @p handle's kind.
        std::vector<Slot<GLMesh>>&         tableOf(const MeshHandle&)     { return m_meshes; }
        std::vector<Slot<GLMaterial>>&     tableOf(const MaterialHandle&) { return m_materials; }
        std::vector<Slot<GLAssetTexture>>& tableOf(const TextureHandle&)  { return m_textures; }
        std::vector<Slot<GLImage>>&        tableOf(const FontHandle&)     { return m_fontAtlases; }

        /// The maps @p handle's material lays as a layer, as their copies are now, one that failed or was removed as the checker; none while it has no copy.
        GLLayerMaps::Layer layerOf(const MaterialHandle& handle) const;

        /**
         * @brief The maps each of @p materials lays (layerOf()), good until the next call.
         *
         * @tparam Materials A layered material's layers, or the materials the decal arrays hold.
         */
        template <typename Materials>
        const GLLayerMaps::Layers& layersOf(const Materials& materials) const;

        /// Gives each of @p materials but a null one a layer of the decal arrays: the one it holds, else one no material of @p materials holds, else a new one.
        void claimDecalLayers(const std::vector<MaterialHandle>& materials);

        /**
         * @brief Whether @p handle's texture, or its material or a map that binds, is still to get its first whole copy.
         *
         * A material's layers are not asked.
         */
        bool lacksCopy(const TextureHandle& handle) const;
        bool lacksCopy(const MaterialHandle& handle) const;

        /// Starts a round of checks, outside every pass: lets go of what the graph no longer has, and makes the missing checker the first time.
        void beginChecks(const ResourceManager& resources);

        /// Lets go of the copies of assets the graph no longer has, where it changed since the last look.
        void releaseRemovedAssets(const ResourceManager& resources);

        /// Lets go of each copy of an @p AssetT the graph no longer holds.
        template <typename AssetT>
        void releaseRemoved(const ResourceManager& resources);

        /// Brings up at once what the frame draws.
        void syncSources(const RenderView& view, const ResourceManager& resources);

        /// Brings up at once what the camera sees of @p objects.
        void syncVisible(const RenderObjects& objects, const ResourceManager& resources);

        /// Brings up at once the font atlases and images @p overlay draws.
        void syncOverlay(const UIDrawData& overlay, const ResourceManager& resources);

        /// Queues what of the graph is behind, where the graph changed since the last walk.
        void queueChanged(const ResourceManager& resources);

        /**
         * @brief Queues each @p AssetT whose copy is behind; one already queued keeps its place.
         *
         * Lists the layered materials on the way.
         */
        template <typename AssetT>
        void queueStale(const ResourceManager& resources);

        /**
         * @brief Brings up a single asset at once, unless this round checked it.
         *
         * @tparam AssetT The asset kind @p handle names.
         * @param handle    The asset to check; an empty handle does nothing.
         * @param resources Resolves the handle to the asset.
         * @return True when checked now; false for an empty handle, or one this round checked.
         */
        template <typename AssetT>
        bool ensure(const Handle<AssetT>& handle, const ResourceManager& resources);

        /// The slot of @p table @p handle's asset takes, emptied where it was another's.
        template <typename GLT, typename AssetT>
        static Slot<GLT>& slotFor(std::vector<Slot<GLT>>& table, const Handle<AssetT>& handle);

        /// The slot of @p table that is @p handle's asset's; null for an empty, unsynced or stale handle.
        template <typename GLT, typename AssetT>
        static const Slot<GLT>* slotOf(const std::vector<Slot<GLT>>& table, const Handle<AssetT>& handle);

        /// Whether @p asset is a mesh or a texture still decoding, with nothing to put up: its copy is behind once it lands.
        template <typename AssetT>
        static bool isDecoding(const AssetT& asset);

        /// Brings @p handle's copy up to its asset at once, where it is behind.
        template <typename AssetT>
        void refresh(const Handle<AssetT>& handle, const ResourceManager& resources);

        /**
         * @brief Records @p slot as holding @p asset as it is now, and tells what rests on its copy (noteUp()).
         *
         * Adds slots, so no reference to one holds past it.
         */
        template <typename GLT, typename AssetT>
        void settle(Slot<GLT>& slot, const Handle<AssetT>& handle, const AssetT& asset, const ResourceManager& resources);

        /// Brings what rests on the copy of @p handle up to it: the revisions, and the materials that read it, a material itself first.
        void noteUp(const MeshHandle& handle, const ResourceManager& resources);
        void noteUp(const MaterialHandle& handle, const ResourceManager& resources);
        void noteUp(const TextureHandle& handle, const ResourceManager& resources);
        void noteUp(const FontHandle&, const ResourceManager&) {}

        /// The same, as the copy of @p slot's asset goes.
        void noteGone(const Slot<GLMesh>& slot);
        void noteGone(const Slot<GLMaterial>& slot);
        void noteGone(const Slot<GLAssetTexture>& slot);
        void noteGone(const Slot<GLImage>&) {}

        /// Adds the material of id @p material to the readers of @p read's copy, where the graph holds it.
        template <typename AssetT>
        void addReader(const Handle<AssetT>& read, uint32_t material, const ResourceManager& resources);

        /// Has each material in @p readers take its maps and layers as their copies are now (GLMaterial::follow), and moves the revisions for what that changed.
        void follow(const std::vector<uint32_t>& readers);
        void follow(uint32_t material);

        /// Brings a copy up at once: whole, the rest of one coming (putUp()), or a texture's changed regions alone.
        void bringUp(Slot<GLImage>& slot, const FontHandle& handle, const FontAsset& asset);
        void bringUp(Slot<GLMaterial>& slot, const MaterialHandle& handle, const MaterialAsset& asset);
        void bringUp(Slot<GLMesh>& slot, const MeshHandle& handle, const MeshAsset& asset);
        void bringUp(Slot<GLAssetTexture>& slot, const TextureHandle& handle, const TextureAsset& asset);

        /// Whether @p asset's pixels cannot go up (findTextureFault), said once while they cannot; never for another kind.
        template <typename GLT, typename AssetT>
        static bool refuses(Slot<GLT>&, const AssetT&) { return false; }
        static bool refuses(Slot<GLAssetTexture>& slot, const TextureAsset& asset);

        /**
         * @brief The room that writing @p asset's changed regions takes in the pages' stream (StreamRing::roomFor()).
         *
         * Not after pixels were refused.
         *
         * @return None where it goes up whole.
         */
        static std::optional<uint64_t> regionBytes(const Slot<GLAssetTexture>& slot, const TextureAsset& asset);

        /// Write @p asset's changed regions over the copy drawn (regionBytes()).
        static void putRegions(Slot<GLAssetTexture>& slot, const TextureAsset& asset);

        /// Puts a mesh or a texture up at once: the rest of the copy coming where it is current, else whole into the copy drawn (putAll()).
        template <typename GLT, typename AssetT, typename Pool>
        static void putUp(Slot<GLT>& slot, const AssetT& asset, Pool& pool);

        /**
         * @brief Puts a mesh or a texture whole into the copy drawn.
         *
         * A texture keeps its layer; a mesh takes another range, as frames in flight may draw the old (GLMeshPool::remove).
         */
        template <typename GLT, typename AssetT, typename Pool>
        static void putAll(Slot<GLT>& slot, const AssetT& asset, Pool& pool);

        /**
         * @brief Puts up the next piece of a mesh or a texture beside the copy drawn, within @p most, which replaces it once whole.
         *
         * @return Its units done.
         */
        template <typename GLT, typename AssetT, typename Pool>
        static uint64_t putPiece(Slot<GLT>& slot, const AssetT& asset, Pool& pool, uint64_t most);

        /// Lets go of the queue's first assets with nothing to put up: up, gone, decoding or refused.
        void dropSettled();

        /// What the Uploads job does next, with the asset first in turn.
        Plan planFront();

        /// Whether @p handle's asset, queued by @p turn, has anything to put up; one with none is let go of.
        template <typename AssetT>
        bool needsUpload(const Handle<AssetT>& handle, uint64_t turn);

        /// How each kind goes up ahead of need, as its asset and its copies are now.
        Plan wayOf(Slot<GLMaterial>& slot, const MaterialAsset& asset);
        Plan wayOf(Slot<GLMesh>& slot, const MeshAsset& asset);
        Plan wayOf(Slot<GLAssetTexture>& slot, const TextureAsset& asset);
        Plan wayOf(Slot<GLImage>& slot, const FontAsset& asset);

        /**
         * @brief Does the piece @p plan names of the first asset, within @p most.
         *
         * @return Its units done, at least one.
         */
        uint64_t runFront(const Plan& plan, uint64_t most);

        /// The same, by kind.
        uint64_t uploadPiece(Slot<GLMaterial>& slot, const MaterialHandle& handle, const MaterialAsset& asset, Way way, uint64_t most);
        uint64_t uploadPiece(Slot<GLMesh>& slot, const MeshHandle& handle, const MeshAsset& asset, Way way, uint64_t most);
        uint64_t uploadPiece(Slot<GLAssetTexture>& slot, const TextureHandle& handle, const TextureAsset& asset, Way way, uint64_t most);
        uint64_t uploadPiece(Slot<GLImage>& slot, const FontHandle& handle, const FontAsset& asset, Way way, uint64_t most);

        /**
         * @brief How many layers the next page of @p kind gets: one for each texture of the queue that waits for its first copy.
         *
         * In play at least as many as the kind's pages hold already, as the textures may come one by one.
         */
        uint32_t layersFor(const GLTexturePages::Kind& kind) const;

        /// The page the Uploads job makes ahead of its next upload: the next of the mesh pool or of the materials' blocks past FILL_MARK; none while none is due.
        std::optional<Growth> growth() const;

        /// The bytes of the page @p growth makes.
        uint64_t bytesOf(const Growth& growth) const;

        /// The Uploads job's piece that makes @p room, the page the first asset needs.
        Plan roomFor(const Growth& room) const;

        /**
         * @brief Makes @p growth's page.
         *
         * @return Its bytes.
         */
        uint64_t make(const Growth& growth);

        /// Makes the next page of materials' blocks.
        void growBlocks();

        /// The next piece of @p layered's arrays; none while a layer's map is to come (lacksCopy()).
        std::optional<GLLayerMaps::Work> fillOf(const MaterialHandle& layered) const;

        /// The next piece for the Fills job: the one whose layer was filled longest ago, of a layered material's arrays or the decal arrays.
        std::optional<Fill> nextFill() const;

        /// The uploads job's next piece: of a page that is due (growth()), else of the asset first in the queue, a mesh, a texture, a material or a font.
        std::optional<FrameJob::Piece> uploadsNext();
        uint64_t uploadsRun(uint64_t most);

        /// The fills job's next piece: of a layered material's arrays or the decal arrays, the one whose layer was filled longest ago (nextFill()).
        std::optional<FrameJob::Piece> fillsNext();
        uint64_t fillsRun(uint64_t most);

    private:
        GLMeshPool                        m_meshPool;     ///< Every mesh's vertices and indices; outlives the table below.
        std::vector<Slot<GLMesh>>         m_meshes;
        Vkm::OpenGL::StreamRing           m_blocks;       ///< The stream every material's block goes through, BAND_BYTES a region; outlives the table below.
        std::deque<Vkm::OpenGL::Buffer>   m_blockPages;   ///< The pages of the materials' blocks, MATERIALS_PER_PAGE to one, a block at its material's handle id; outlives the table below.
        std::vector<Slot<GLMaterial>>     m_materials;
        GLAssetPrograms&                  m_programs;     ///< The backend's upload programs.
        GLSpentTextures&                  m_spent;        ///< The backend's textures out of use.
        GLTexturePages                    m_pages;        ///< Every texture's layer, and the anisotropy last given; outlives what is below.
        std::vector<Slot<GLAssetTexture>> m_textures;
        std::unique_ptr<GLAssetTexture>   m_missingTexture;  ///< See missingTexture(): of no asset, so kept through a graph's swap.
        GLLayerMaps                       m_neutralMaps{GLLayerMaps::Use::Layers};  ///< See neutralMaps(): of no asset either.
        GLLayerMaps                       m_decalMaps{GLLayerMaps::Use::Decals};    ///< See decalMaps(): kept through a graph's swap, as its layers are filled again.
        std::vector<Slot<GLImage>>        m_fontAtlases;  ///< SDF atlases by FontHandle; fonts carry pixels, not TextureAssets.

        std::deque<Owed>            m_owed;                 ///< What waits to go up ahead of need, first come, first served; only the first may be part way up.
        uint64_t                    m_queued          = 0;  ///< See queued().
        std::vector<MaterialHandle> m_layered;              ///< The graph's layered materials, as of the last walk.
        bool                        m_decoding        = false;  ///< Whether a mesh or a texture of the graph was still decoding at the last walk.
        bool                        m_covered         = false;  ///< Whether the loading screen hid the world at the last sync() (RenderView::loadingCovers).
        bool                        m_reading         = false;  ///< Whether the files of the world that comes up behind it were still being read then: it was not in place, or its stage Loads was not over.
        uint64_t                    m_walked          = 0;  ///< The uploaded kinds' ResourceManager::revision() at the last walk; 0 for none.
        uint64_t                    m_meshesRevision  = 1;  ///< See meshesRevision().
        uint64_t                    m_castersRevision = 1;  ///< See castersRevision().
        uint64_t                    m_looksRevision   = 1;  ///< See looksRevision().
        uint64_t                    m_syncStamp       = 0;  ///< The round of checks (beginChecks()); a slot checked under it is skipped.
        uint64_t                    m_held            = 0;  ///< The mirrored kinds' ResourceManager::revision() when removed assets were last let go of.
        std::vector<MaterialHandle> m_decalLayers;          ///< The material each layer of the decal arrays holds.
        std::vector<uint64_t>       m_decalLaid;            ///< The round of checks each of them was last laid in.
        std::vector<uint32_t>       m_decalLayerAt;         ///< By material handle id: its layer of the decal arrays + 1, 0 for none; checked against m_decalLayers.
        mutable GLLayerMaps::Layers m_layerScratch;         ///< What layersOf() answers, kept so that a frame's looks allocate nothing.
        bool                        m_saidDecalLayers = false;  ///< Whether the frame past MOST_LAYERS decal materials was logged.

        const ResourceManager* m_resources = nullptr;  ///< The graph from a sync() to its endFrame(): the jobs answer none without it.
};

} // namespace Vkm::Engine
