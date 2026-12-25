#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <unordered_map>
#include <utility>
#include <vector>

#include <glm/glm.hpp>

#include "vkm_opengl/buffer/buffer.h"
#include "vkm_opengl/buffer/stream_ring.h"
#include "vkm_opengl/target/frame_buffer.h"

#include "storage/gl_held_objects.h"
#include "storage/light/gl_light_slots.h"

namespace Vkm::OpenGL {
    class Texture;
}

namespace Vkm::Engine {

class GLAssetMirror;
class GLSpentTextures;
struct LightData;
struct RenderObjects;

/**
 * @brief The lightmaps that fixed meshes read their fixed lights' shadows and their sky from: the pages, where each object lands in them, and each light's channel.
 *
 * A page is an RGBA8 layer with a baked light in each channel, and a layer of the sky array: the share of the sky each texel sees past the fixed meshes. An object with no page, or a light with no channel, is lit as without them (shaders/opengl/include/lightmap.glsl).
 */
class GLLightmaps {
    public:
        /// One object's place in the pages: std430, as shaders/opengl/include/lightmap.glsl reads it.
        struct ObjectLightmap {
            glm::vec4  scaleOffset{1.0f, 1.0f, 0.0f, 0.0f};  ///< Into the page: xy scale, zw offset (pageUV).
            glm::ivec4 page{-1, 0, 0, 0};                    ///< x: the page, -1 for none.
        };

        /// A receiver's place as baked, read only while the receiver is as it was baked.
        struct Place {
            ObjectLightmap lightmap;
            glm::mat4      model{1.0f};  ///< Its world matrix when baked.
        };

        /// Each placed object's place, by its key (RenderObjects::keys).
        using Places = std::unordered_map<uint64_t, Place>;

        /// A light baked into a channel: the entity slot it shone from, and its shape then (shapeOf).
        struct BakedLight {
            uint32_t slot    = 0;
            int      channel = -1;
            uint64_t shape   = 0;
        };

        static constexpr uint32_t PAGE_SIZE = 2048;  ///< A page's side, in texels.
        static constexpr int      LEVELS    = 2;     ///< A page's mip levels, for a far read. A texel of the last still lies in one receiver's square and its gutter.
        static constexpr int      CHANNELS  = 4;     ///< A page's channels: the most baked lights that reach one place.

        static constexpr auto ENTRY_BYTES = static_cast<uint32_t>(sizeof(ObjectLightmap));  ///< An object's entry on the GPU.

    public:
        GLLightmaps();
        ~GLLightmaps();

        GLLightmaps(const GLLightmaps& other) = delete;
        GLLightmaps& operator=(const GLLightmaps& other) = delete;

        GLLightmaps(GLLightmaps && other) = delete;
        GLLightmaps& operator=(GLLightmaps && other) = delete;

    public:
        /**
         * @brief Begins a frame: one of play lets go of the sets that clear() held.
         *
         * While a world's assets go up, freeing a large texture holds the driver for most of a frame, whether the GPU is done with it or not. In play it hardly does.
         *
         * @param covered Whether the loading screen covers the frame.
         * @param stream  The frame's streaming memory, which takes the sets' entries.
         * @param spent   Takes their pages and their skies.
         */
        void beginFrame(bool covered, Vkm::OpenGL::StreamRing& stream, GLSpentTextures& spent);

        /**
         * @brief Holds no object's entry, as for a world that replaces the last and keeps its lightmaps.
         *
         * The next prepare() begins a first fill.
         */
        void arrive();

        /**
         * @brief Holds an entry for every object of @p objects, at its index, and sends up what changed: the shown set's, and what a bake's set has placed so far.
         *
         * An entry is the place given to the object's key while the object is as it was baked: fixed, where it stood, drawing a mesh that reads its given mesh's charts (GLMesh::readsChartsOf). Else it has none.
         *
         * @param objects The frame's objects.
         * @param mirror  The meshes drawn and given, as uploaded.
         * @param stream  The frame's streaming memory, for the shown set's entries.
         * @param paced   Whether the shown set's missing entries are left to placeShown() during its first fill; false places every one now.
         */
        void prepare(
            const RenderObjects& objects,
            const GLAssetMirror& mirror,
            Vkm::OpenGL::StreamRing& stream,
            bool paced = false
        );

        /**
         * @brief Places the next piece of the objects the shown set lacks and sends their entries up (the backend's Places job).
         *
         * @param objects The objects prepare() took this frame.
         * @param mirror  As prepare() read it.
         * @param stream  The frame's streaming memory.
         * @return The objects placed; 0 once every one is.
         */
        uint32_t placeShown(
            const RenderObjects& objects,
            const GLAssetMirror& mirror,
            Vkm::OpenGL::StreamRing& stream
        );

        /**
         * @brief How many objects the shown set has placed and sent up.
         *
         * A set of no page holds every object from prepare() on.
         */
        const GLHeldObjects& written() const { return m_shown->held; }

        /// Binds the per-object places at SSBO_INSTANCE_LIGHTMAP.
        void bindObjects() const;

        /**
         * @brief Binds the pages at LIGHTMAP_SLOT_MASK and the sky at LIGHTMAP_SLOT_SKY.
         *
         * Other passes share those units, so the reader binds them.
         */
        void bindPages() const;

        /// Whether any object reads a page.
        bool any() const { return m_shown->pageCount > 0; }

        /**
         * @brief What a light's baked mask depends on: its kind, place, direction, reach and source width; not its color or brightness.
         *
         * @param light One of the frame's lights.
         * @return A hash of those.
         */
        static uint64_t shapeOf(const LightData& light);

        /**
         * @brief The lights whose shadows are baked (LightShadows::Baked), by entity slot.
         *
         * @param lights The frame's lights.
         * @param baked  Filled with their indices in @p lights.
         */
        static void bakedLights(const std::vector<LightData>& lights, std::vector<uint32_t>& baked);

        /**
         * @brief Each of @p lights' mask channels, in order: a baked light's, -1 for the rest.
         *
         * A light whose shape changed since its bake shines live until a new bake lands.
         *
         * @param lights The frame's lights.
         * @return A view of them, valid until the next call.
         */
        LightSlots channels(const std::vector<LightData>& lights);

        /**
         * @brief Starts a bake's set beside the shown one: @p pageCount pages, lit until written, each object's place and each baked light's channel.
         *
         * Frames read the shown set until finishBake().
         *
         * @param objects       The frame's objects, whose entries the places fill.
         * @param mirror        As prepare() reads it.
         * @param places        By object key; an object with none is on no page.
         * @param pageCount     Pages the places name.
         * @param lightChannels The baked lights, by slot.
         */
        void beginBake(
            const RenderObjects& objects,
            const GLAssetMirror& mirror,
            Places places,
            uint32_t pageCount,
            std::vector<BakedLight> lightChannels
        );

        /**
         * @brief Starts a bake's set over the shown set's pages, for some lights' channels alone; GLLightmapBaker copies the rest in.
         *
         * It takes the shown set's entries at finishBake().
         *
         * @param lightChannels The baked lights, by slot: the shown set's, with those baked again where they stand now.
         */
        void beginPartialBake(std::vector<BakedLight> lightChannels);

        /**
         * @brief Places up to @p most more of the entries a bake's set lacks and sends them up.
         *
         * @param objects The objects prepare() took this frame.
         * @param mirror  As prepare() reads it.
         * @param most    The most objects placed.
         * @return The objects placed; 0 once the set has every object's entry (placing()).
         */
        uint32_t placeBaking(const RenderObjects& objects, const GLAssetMirror& mirror, uint32_t most);

        /// Whether a bake's set is open.
        bool baking() const { return m_baking != nullptr; }

        /// Whether a bake's set still lacks objects' entries (placeBaking()).
        bool placing() const { return m_baking && m_baking->entries && !m_baking->held.isComplete(); }

        /**
         * @brief The objects of the bake's set placed so far; 0 with no bake, or with one that places none of its own.
         *
         * For tests.
         */
        uint32_t bakePlacedCount() const { return m_baking && m_baking->entries ? m_baking->held.done() : 0; }

        /// The shown set's channel for the light of entity slot @p slot baked with @p shape (shapeOf); -1 for none.
        int channelOf(uint32_t slot, uint64_t shape) const;

        /// The lights the shown set holds, by slot.
        const std::vector<BakedLight>& shownChannels() const { return m_shown->lightChannels; }

        /// The pages of the bake's set, or of the shown one with no bake under way.
        uint32_t pageCount() const { return (m_baking ? *m_baking : *m_shown).pageCount; }

        /// The GPU bytes of a page, with its sky and levels.
        static constexpr uint64_t pageBytes() {
            uint64_t texels = 0;
            for (int level = 0; level < LEVELS; ++level) texels += uint64_t(PAGE_SIZE >> level) * (PAGE_SIZE >> level);
            return texels * 5;  // RGBA8 and R8
        }

        /// The shown set's page array, which a partial bake copies from.
        const Vkm::OpenGL::Texture& shownPages() const { return *m_shown->pages; }

        /// The shown set's sky array, which a partial bake copies from.
        const Vkm::OpenGL::Texture& shownSky() const { return *m_shown->sky; }

        /**
         * @brief Binds at SSBO_INSTANCE_LIGHTMAP, for one of the bake's draws, the place of each receiver by its key alone, whatever it draws now.
         *
         * Only the receivers' entries are written.
         *
         * @param objects   The frame's objects, whose indices the draws name.
         * @param receivers The draw's receivers, as indices in @p objects.
         */
        void bindBakingObjects(const RenderObjects& objects, const std::vector<uint32_t>& receivers);

        /// Lets go of what the bake's draws read, as no bake is under way.
        void releaseBaking() { m_drawn = Vkm::OpenGL::Buffer(); }

        /// The bake's page array, which it writes into.
        Vkm::OpenGL::Texture& bakingPages() { return *m_baking->pages; }

        /// The bake's sky array, which it writes into.
        Vkm::OpenGL::Texture& bakingSky() { return *m_baking->sky; }

        /// Makes the further levels of the bake's page @p page and of its sky, each texel the mean of the four under it.
        void makeLevels(uint32_t page);

        /**
         * @brief Shows the bake's set, its levels made (makeLevels()), and lets go of the one shown before it.
         *
         * The next prepare() places the entries placeBaking() left.
         *
         * @param stream The frame's streaming memory, which takes that set's entries.
         * @param spent  Takes its pages and its sky.
         */
        void finishBake(Vkm::OpenGL::StreamRing& stream, GLSpentTextures& spent);

        /// Closes the bake's set unshown and lets go of it, as finishBake() does of the one before.
        void dropBake(Vkm::OpenGL::StreamRing& stream, GLSpentTextures& spent);

        /**
         * @brief Shows no lightmaps and drops any bake, as for a replaced world.
         *
         * Both sets are held till play (beginFrame()).
         */
        void clear();

    private:
        /// Where each of the frame's objects lies in a set's pages, as its draws read it.
        struct Entries {
            Places                      places;   ///< By object key.
            std::vector<ObjectLightmap> objects;  ///< By object index, from places, each sent up into buffer.
            Vkm::OpenGL::Buffer         buffer;
        };

        /// One set of lightmaps: its pages, the lights' channels in them and where each object lies.
        struct Set {
            std::vector<BakedLight>               lightChannels;    ///< The lights baked, by slot.
            std::unique_ptr<Vkm::OpenGL::Texture> pages;            ///< A 1x1 layer, lit, for none.
            std::unique_ptr<Vkm::OpenGL::Texture> sky;              ///< R8, a layer a page; 1 all sky.
            uint32_t                              pageCount   = 0;  ///< Pages an object reads.
            std::optional<Entries>                entries;          ///< None for a set of no page, and for a partial bake's, which takes the shown set's.
            GLHeldObjects                         held;             ///< The objects whose entries it has.
            uint64_t                              meshesSeen  = 0;  ///< GLAssetMirror::meshesRevision() as listUploaded() last looked.
            uint64_t                              uploadsSeen = 0;  ///< newUploadId() at that look: a mesh that went up since has a greater one.
        };

    private:
        /// A set of @p pageCount pages of PAGE_SIZE with no object placed; for none, one texel, lit and open to the sky.
        static std::unique_ptr<Set> makeSet(uint32_t pageCount, std::vector<BakedLight> lightChannels);

        /// Lets go of @p set, which frames in flight may still draw with.
        static void letGo(std::unique_ptr<Set> set, Vkm::OpenGL::StreamRing& stream, GLSpentTextures& spent);

        /**
         * @brief Takes the frame's objects into @p set: places again what changed, makes room for every entry, and places the rest unless @p paced in the set's first fill.
         *
         * @param stream What its entries go up through; null for a bake's set, written in place.
         */
        void follow(
            Set& set,
            const RenderObjects& objects,
            const GLAssetMirror& mirror,
            Vkm::OpenGL::StreamRing* stream,
            bool paced
        );

        /// Adds to m_again the fixed objects of @p set whose drawn or given mesh went up since it last looked, or is not up.
        void listUploaded(Set& set, const RenderObjects& objects, const GLAssetMirror& mirror);

        /**
         * @brief Grows @p set's buffer to an entry for every object, keeping what it held.
         *
         * @p stream retires the old buffer; with none it goes at once.
         */
        static void makeRoom(Set& set, Vkm::OpenGL::StreamRing* stream);

        /**
         * @brief Places up to @p most more of the objects @p set lacks and sends their entries up.
         *
         * @return The objects placed.
         */
        static uint32_t placeMore(
            Set& set,
            const RenderObjects& objects,
            const GLAssetMirror& mirror,
            uint32_t most,
            Vkm::OpenGL::StreamRing* stream
        );

        /// Sends up @p entries [@p first, @p end) through @p stream and a GPU copy, or with none writes them in place.
        static void send(Entries& entries, uint32_t first, uint32_t end, Vkm::OpenGL::StreamRing* stream);

        /**
         * @brief Sets object @p o's entry from its key's place, as prepare() says.
         *
         * @return Whether it changed.
         */
        static bool place(
            Entries& entries,
            const RenderObjects& objects,
            const GLAssetMirror& mirror,
            uint32_t o
        );

    private:
        std::unique_ptr<Set>              m_shown;     ///< Never null: a set of no page for no lightmaps.
        std::unique_ptr<Set>              m_baking;    ///< The bake under way's; null for none.
        std::vector<std::unique_ptr<Set>> m_left;      ///< The replaced worlds', held till play (beginFrame()).
        std::vector<uint32_t>             m_again;     ///< The held objects a frame places again, in ascending order.
        GLObjectRuns                      m_runs;      ///< The held objects a frame placed elsewhere.
        std::vector<int>                  m_channels;  ///< The last channels() answer.
        std::vector<uint32_t>             m_baked;     ///< channels()'s bakedLights.

        Vkm::OpenGL::Buffer m_none;   ///< The one empty entry a set of no page binds: an SSBO cannot be empty, and a draw reads it by index.
        Vkm::OpenGL::Buffer m_drawn;  ///< What the bake's draws read, at their receivers' indices alone (bindBakingObjects()), until releaseBaking().

        Vkm::OpenGL::FrameBuffer m_levelFrom{"lightmaps.levelFrom"};  ///< Reads the level of a page, or of its sky, that makeLevels() makes the next from.
        Vkm::OpenGL::FrameBuffer m_levelTo{"lightmaps.levelTo"};      ///< Draws into that next.
};

} // namespace Vkm::Engine
