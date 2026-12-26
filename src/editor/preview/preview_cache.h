#pragma once

#include <bitset>
#include <cstdint>
#include <functional>
#include <initializer_list>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#include "base/container/storage_index.h"
#include "core/frame_job.h"
#include "core/member_job.h"
#include "preview/kept_pictures.h"
#include "preview/preview_framing.h"
#include "resource/asset/material_asset.h"
#include "resource/asset/texture_asset.h"
#include "resource/asset_type.h"
#include "system/render/editor_render_hooks.h"

namespace Vkm::Engine {

class CommandStack;
class FrameWork;
class Resource;
class ResourceManager;

/**
 * @brief The cache of all previews.
 *
 * It decides when a picture is made again, and keeps thumbnails on disk (KeptPictures).
 *
 * Ask for a thumbnail in each frame that shows it, with thumbnail(), picture() or texturePicture(). One that is out of date is asked of the disk, and drawn when the disk has none that fits. Each of the two is a piece of the frame's work ahead of need (FrameWork), or waits for a frame with room. During play and while a gesture is open, no picture is read from the disk, and those drawn then are not kept.
 */
class PreviewCache {
    public:
        /// A library asset that a thumbnail shows.
        struct Pictured {
            AssetType       type  = AssetType::Count;
            const Resource* asset = nullptr;
        };

        /**
         * @brief Gives what a thumbnail draws, empty when there is nothing to show.
         *
         * It is called only when the thumbnail is asked of the disk or drawn. A draw without a material stands for the mesh's own (MeshAsset::material) while that is not loaded: the disk is asked for a picture with it, and none is drawn.
         */
        using Figure = std::function<std::vector<PreviewDraw>()>;

    public:
        explicit PreviewCache(EditorRenderHooks& hooks);
        ~PreviewCache() = default;

        PreviewCache(const PreviewCache& other) = delete;
        PreviewCache& operator=(const PreviewCache& other) = delete;

        PreviewCache(PreviewCache && other) = delete;
        PreviewCache& operator=(PreviewCache && other) = delete;

    public:
        /**
         * @brief The preview key of an asset's thumbnail.
         *
         * @param type The asset's kind.
         * @param id   The slot of its handle.
         * @return The key, never 0 and unlike that of any other kind.
         */
        static uint64_t thumbnailKey(AssetType type, uint32_t id);

        /**
         * @brief The preview key of the viewport in an asset's editor.
         *
         * @param type The asset's kind.
         * @param key  Only its slot is used.
         * @return The key, unlike that of any thumbnail.
         */
        static uint64_t viewportKey(AssetType type, StorageIndex key);

        /**
         * @brief The preview key of a prefab's picture.
         *
         * @param path The prefab file, relative to the project's root.
         * @return The key, unlike that of any asset.
         */
        static uint64_t prefabKey(const std::string& path);

        /**
         * @brief The preview key of an asset that is not in memory.
         *
         * @param type The asset's kind.
         * @param name The asset's name in the library.
         * @return The key, unlike that of any other kind.
         */
        static uint64_t libraryKey(AssetType type, const std::string& name);

        /**
         * @brief A stamp of @p material as a picture shows it: which material it is and at which version, and the same of its maps.
         *
         * @param resources Holds the material and its maps.
         * @param material  One that is not loaded gives 0.
         * @return The stamp.
         */
        static uint64_t materialStamp(const ResourceManager& resources, MaterialHandle material);

        /// Whether no map of @p material is still being read.
        static bool mapsRead(const ResourceManager& resources, const MaterialAsset& material);

        /**
         * @brief The picture of a viewport, drawn again when @p version, the stage or a material changes.
         *
         * @param resources Holds what the request draws.
         * @param req       What to draw, already framed.
         * @param version   A stamp of the picture's content and framing.
         * @return The latest picture, or 0 while there is none.
         */
        GpuTextureId viewport(ResourceManager& resources, PreviewRequest req, uint64_t version);

        /**
         * @brief The picture of the texture viewer, drawn again when @p version changes.
         *
         * @param resources Holds the texture.
         * @param req       What to show, under a viewportKey().
         * @param version   A stamp of the texture and the view.
         * @return The latest picture, or 0 while the texture has no pixels.
         */
        GpuTextureId textureViewport(
            const ResourceManager& resources,
            const TexturePictureRequest& req,
            uint64_t version
        );

        /**
         * @brief The picture that @p key has now, up to date or not.
         *
         * @param key The key of a thumbnail or a viewport.
         * @return The picture, or 0 for none.
         */
        GpuTextureId latest(uint64_t key) const { return m_hooks.previewTexture(key); }

        /**
         * @brief A thumbnail that is drawn by the GPU.
         *
         * @param resources Holds what @p figure draws.
         * @param key       The thumbnail's key.
         * @param stamp     Everything that the picture shows. An asset beside the thumbnail's own is told by its Resource::uid, as another can take its slot.
         * @param figure    What to draw.
         * @param pictured  The library assets that the draws do not name, the thumbnail's own first. Empty to never keep the picture.
         * @param framed    The distance, in framed distances.
         * @return The picture, which is the old one until the new one is there, or 0 while there is none.
         */
        GpuTextureId thumbnail(
            ResourceManager& resources,
            uint64_t key,
            uint64_t stamp,
            const Figure& figure,
            std::initializer_list<Pictured> pictured,
            float framed = PreviewFraming{}.distance
        );

        /**
         * @brief Whether the thumbnail of @p key is drawn next, and not asked of the disk.
         *
         * A Figure asks it before it loads an asset, so that nothing is loaded for a picture that the disk has.
         *
         * @param key The thumbnail's key.
         */
        bool isToBeDrawn(uint64_t key) const;

        /**
         * @brief A thumbnail whose pixels the CPU makes.
         *
         * @param resources Holds the asset.
         * @param key       The thumbnail's key.
         * @param stamp     As for thumbnail().
         * @param pictured  The asset that the thumbnail is of.
         * @param paint     Makes THUMB_SIZE x THUMB_SIZE RGBA8 pixels, with the bottom row first.
         * @return As for thumbnail().
         */
        GpuTextureId picture(
            const ResourceManager& resources,
            uint64_t key,
            uint64_t stamp,
            Pictured pictured,
            const std::function<std::vector<uint8_t>()>& paint
        );

        /**
         * @brief The thumbnail of a texture (textureTile).
         *
         * @param resources Holds the texture.
         * @param key       The thumbnail's key.
         * @param stamp     As for thumbnail().
         * @param texture   The texture.
         * @return As for thumbnail().
         */
        GpuTextureId texturePicture(
            ResourceManager& resources,
            uint64_t key,
            uint64_t stamp,
            TextureHandle texture
        );

        /**
         * @brief The kept picture of an asset that is not in memory.
         *
         * The disk is asked for it once.
         *
         * @param key  The asset's libraryKey().
         * @param type The asset's kind.
         * @param name The asset's name in the library.
         * @return The picture, or 0 while it is being read or when none fits.
         */
        GpuTextureId libraryPicture(uint64_t key, AssetType type, const std::string& name);

        /**
         * @brief Whether libraryPicture() may still bring the picture of @p key.
         *
         * @param key The asset's libraryKey().
         * @return False once the disk has answered.
         */
        bool coming(uint64_t key) const;

        /**
         * @brief Draw a picture that plays, in every frame with room for it.
         *
         * Call reserve() before it.
         *
         * @param resources Holds what the request draws.
         * @param req       What to draw. The cache sets its key, its size and its view.
         * @return The latest picture, or 0 when it has none.
         */
        GpuTextureId playing(ResourceManager& resources, PreviewRequest req);

        /**
         * @brief Keep this frame's room for a picture that plays.
         *
         * No thumbnail is drawn in the frame.
         */
        void reserve();

        /// Release the playing picture.
        void stopPlaying();

        /**
         * @brief Release the picture of @p key.
         *
         * Call it when what shows the picture closes.
         *
         * @param key The key.
         */
        void evict(uint64_t key);

        /**
         * @brief Release the thumbnail under an asset's key when it is of another asset, one that had the slot before.
         *
         * Call it before the asset's own thumbnail is asked for.
         *
         * @param type  The asset's kind.
         * @param asset The key of its handle.
         */
        void evictOther(AssetType type, StorageIndex asset);

        /**
         * @brief Release every picture when the asset graph has been replaced, and delete the kept ones that nothing reads (KeptPictures::removeUnread).
         *
         * @param graph The ResourceManager::epoch now.
         */
        void follow(uint64_t graph);

        /**
         * @brief Begin a frame: pass finished pictures between the GPU and the disk.
         *
         * @param work    The frame's work ahead of need. It outlives the frame.
         * @param history The undo history of the open world. It outlives the frame.
         * @param playing Whether a play session runs.
         */
        void onFrameBegin(FrameWork& work, const CommandStack& history, bool playing);

        /// Whether what a picture shows now stays past this frame (world_stamp.h).
        bool settled() const;

    public:
        static constexpr uint32_t THUMB_SIZE = 256;  ///< In pixels.

    private:
        /// The kinds of piece, each a FrameWork meter.
        enum Meter : uint8_t {
            ASKED,    ///< A thumbnail asked of the disk.
            LAID,     ///< A kept picture uploaded.
            DRAWN,    ///< A thumbnail drawn by the GPU.
            PAINTED,  ///< A thumbnail whose pixels the CPU makes.
            PLAYING,  ///< The picture that plays.
            METERS
        };

        /// How far a key's picture is.
        enum class Step : uint8_t {
            Ask,      ///< The disk is to be asked for it.
            Waiting,  ///< The disk has not answered yet.
            Draw,     ///< The disk has none that fits, so it is to be drawn.
            Made,     ///< It is there, or there is nothing to show.
        };

        /**
         * @brief The state of one key.
         *
         * A look is a stamp combined with the look of the stage (looked()).
         */
        struct Shown {
            uint64_t look       = 0;           ///< The look that its step is about.
            uint64_t made       = 0;           ///< The PictureMaking::hash of its picture. 0 when it could not be kept.
            uint64_t asked      = 0;           ///< The PictureMaking::hash last asked of the disk. 0 for none.
            uint32_t generation = UINT32_MAX;  ///< Of the handle of the asset that a thumbnail is of (evictOther). No handle has the empty entry's.
            Step     step       = Step::Ask;
        };

        /// What a draw tells of the picture it made.
        struct Drawn {
            bool                 whole = true;  ///< Whether everything that it shows was loaded. If not, it is not kept.
            std::vector<uint8_t> pixels;        ///< Empty when the GPU made them.
        };

        /// A picture that is being read back from the GPU.
        struct Keeping {
            PictureMaking making;  ///< Empty for one released since, which is not kept.
            PictureMaking next;    ///< Of a newer picture of the same key, to be read back after this one. Empty for none.
        };

        /// The last comparison of an asset in memory with the library.
        struct InMemory {
            uint64_t version  = 0;  ///< The asset's Resource::version then.
            uint64_t revision = 0;  ///< The AssetFolder::revision then.
            uint64_t key      = 0;  ///< What KeptPictures::keyInMemory returned.
        };

    private:
        /**
         * @brief Combine @p stamp with the current look of the stage.
         *
         * @param stamp The stamp of what the picture shows.
         * @return The value for Shown::look.
         */
        uint64_t looked(uint64_t stamp) const;

        /// A hash of what all kept pictures share.
        uint64_t diskLook() const;

        /**
         * @brief Run @p make now as a piece of @p meter, if the frame has room for it.
         *
         * A meter refused once is not asked again in the frame.
         *
         * @param meter The kind of piece.
         * @param make  Returns whether it made anything.
         * @return Whether @p make ran.
         */
        bool spend(Meter meter, const std::function<bool()>& make);

        /// The piece that spend() offers: a thumbnail asked of the disk, uploaded, drawn or painted, or the picture that plays.
        std::optional<FrameJob::Piece> nextPiece();
        uint64_t runPiece(uint64_t most);

        /**
         * @brief Bring the thumbnail of @p key up to date: ask the disk for it, else draw it.
         *
         * @param key   The thumbnail's key.
         * @param stamp As for thumbnail().
         * @param meter What @p draw is counted as.
         * @param from  Says what the picture is made from.
         * @param draw  Makes the picture, or releases the old one when there is nothing to show. It returns false while it can do neither.
         * @return As for thumbnail().
         */
        GpuTextureId make(
            uint64_t key,
            uint64_t stamp,
            Meter meter,
            const std::function<PictureMaking()>& from,
            const std::function<bool(Drawn&)>& draw
        );

        /**
         * @brief KeptPictures::keyInMemory, worked out once for each version of the asset and revision of the library.
         *
         * @param type      The asset's kind.
         * @param asset     The asset.
         * @param resources Gives the names of a material's maps.
         * @return The key.
         */
        uint64_t inMemory(AssetType type, const Resource& asset, const ResourceManager& resources);

        /**
         * @brief What a picture is made from.
         *
         * @param pictured  The assets that the picture is of, at least one.
         * @param draws     What the picture draws.
         * @param resources Holds the draws' assets.
         * @return The list, without a source when the picture cannot be kept.
         */
        PictureMaking makingOf(
            std::initializer_list<Pictured> pictured,
            const std::vector<PreviewDraw>& draws,
            const ResourceManager& resources
        );

        /**
         * @brief Start to read the kept picture of @p key from the disk, unless that one was asked for before or is shown.
         *
         * @param key    The key.
         * @param making What the picture would be made from, empty when it is not kept.
         */
        void readFromDisk(uint64_t key, PictureMaking making);

        /**
         * @brief Record that the picture of @p key was drawn, and keep it on disk if it can be.
         *
         * One that comes while an older one is still being read back is read after it, if it still shows then.
         *
         * @param key    The key.
         * @param look   From looked().
         * @param making What it was made from, empty to not keep it.
         * @param pixels Its pixels, or empty to read them back from the GPU.
         */
        void noted(uint64_t key, uint64_t look, PictureMaking making, std::vector<uint8_t> pixels);

    private:
        EditorRenderHooks& m_hooks;
        KeptPictures       m_disk;

        std::unordered_map<uint64_t, Shown>    m_shown;
        std::unordered_map<uint64_t, Keeping>  m_keeping;
        std::unordered_map<uint64_t, InMemory> m_inMemory;  ///< By Resource::uid.

        MemberJob<PreviewCache> m_job{*this, &PreviewCache::nextPiece, &PreviewCache::runPiece};
        FrameLane               m_lane;
        FrameWork*              m_work = nullptr;

        Meter                        m_meter = ASKED;    ///< Of the piece in m_make.
        const std::function<bool()>* m_make  = nullptr;  ///< The piece that spend() offers the lane.
        std::bitset<METERS>          m_full;             ///< The meters refused in this frame.

        std::optional<KeptPictures::Answer> m_answer;  ///< Taken from the disk, until a frame has room to upload it.

        const CommandStack* m_history = nullptr;  ///< Null before the first frame.
        bool                m_playing = false;

        uint64_t m_graph = 0;  ///< The ResourceManager::epoch that the keys refer to.
};

} // namespace Vkm::Engine
