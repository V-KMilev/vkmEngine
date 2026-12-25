#pragma once

#include <cstdint>
#include <optional>
#include <vector>

#include <glm/glm.hpp>

#include "base/container/paged_array.h"
#include "core/frame_job.h"
#include "core/member_job.h"
#include "core/system.h"
#include "core/frame/visibility.h"

namespace Vkm::Engine {

struct Camera;
struct CameraView;
struct TerrainPlantDraw;

/**
 * @brief Lists every drawable object of the frame and which of them the camera sees, on FrameProducts::visibility.
 *
 * Runs after the Transform stage. Views through FrameProducts::hostView when offered, else the active camera. Objects the camera does not see are listed too, for shadows and offline captures.
 */
class VisibilitySystem : public System {
    public:
        static constexpr uint32_t FIXED_CHECK_STRIDE = 64;  ///< Each frame, one in this many fixed meshes (Mesh::movable off) is worked out again and compared with its cache.

    public:
        VisibilitySystem();
        ~VisibilitySystem() override = default;

        VisibilitySystem(const VisibilitySystem& other) = delete;
        VisibilitySystem& operator=(const VisibilitySystem& other) = delete;

        VisibilitySystem(VisibilitySystem && other) = delete;
        VisibilitySystem& operator=(VisibilitySystem && other) = delete;

    public:
        void update(FrameContext& ctx) override;

    private:
        /// Where RenderObjects lists an object, beside what the camera sees.
        enum class Listing : uint8_t {
            None,             ///< Not listed: it draws nothing, or only the eye draws it.
            Drawn,            ///< Casts no shadow: the last run of `scene`.
            Caster,           ///< A shadow caster that is not fixed: the second run, and `viewmodelCasters`.
            EyeBody,          ///< The same, but unseen by the eye: the second run alone.
            FixedCaster,      ///< A fixed shadow caster: the first run.
            Viewmodel,        ///< Part of a viewmodel, casting no shadow: `viewmodels` once the camera sees it.
            ViewmodelCaster,  ///< The same, but casting one: `viewmodelCasters` as well.
        };

        /**
         * @brief How an object differs from last frame's, each value more than the one before.
         *
         * RenderObjects::changed lists all but None.
         */
        enum class Change : uint8_t {
            None,
            Moved,   ///< Only its matrix, its box or its bones.
            Remade,  ///< What it draws, its key or its listing, or a fixed one's level of detail alone. RenderObjects::remade lists it.
            Fixed,   ///< A fixed object, in anything else. RenderObjects::remade lists it, and RenderObjects::fixedSerial moves on.
        };

        /// A warning an object calls for, logged once.
        enum class Warning : uint8_t {
            None,
            MovedFixed,       ///< A cached fixed mesh was found to have moved or changed while the world ran. The next frame works every object out again.
            ShownFixed,       ///< A fixed mesh was hidden, shown or given another mesh while the world ran, which its own columns tell at once.
            WaterAsMaterial,  ///< Water drawn as its material: on a skinned mesh, or past the ObjectDraw::MAX_WATERS-th.
            Uncharted,        ///< A fixed opaque mesh without lightmap charts, where no cook makes them. It is lit live.
        };

        /**
         * @brief What the cull found of one object this frame.
         *
         * The lists are gathered from it.
         */
        struct ObjectState {
            Listing listing = Listing::None;
            Change  change  = Change::None;
            bool    visible = false;
            Warning warning = Warning::None;
        };

        /// What a fixed mesh's cached columns were worked out from, beyond the columns.
        struct MeshFacts {
            bool notTheEye  = false;  ///< Seen by all but the eye, in a frame seen through the eye: never visible.
            bool picksLevel = false;  ///< Its LOD picks its mesh each frame.
            bool hasWorld   = false;  ///< Its matrix comes from its WorldTransform.
            bool water      = false;  ///< Drawn as water. Its draw names the Water by its index.

            bool operator==(const MeshFacts& other) const {
                return notTheEye == other.notTheEye && picksLevel == other.picksLevel
                    && hasWorld == other.hasWorld && water == other.water;
            }

        };

        /**
         * @brief What every object's columns depend on beyond its own components.
         *
         * While both epochs hold, last frame's columns compare index by index. While all of it holds, fixed meshes keep their cached columns.
         */
        struct ObjectSources {
            uint64_t sceneEpoch   = 0;
            uint64_t assetEpoch   = 0;      ///< ResourceManager::epoch().
            uint64_t meshAssets   = 0;      ///< ResourceManager::revisionWithoutAdds<MeshAsset>(), so a mesh asset added keeps the others' columns.
            bool     throughAnEye = false;  ///< Seen through a scene camera, whose view Mesh::seenBy names. A host's free view sees everything.

            bool operator==(const ObjectSources& other) const {
                return sceneEpoch == other.sceneEpoch && assetEpoch == other.assetEpoch
                    && meshAssets == other.meshAssets && throughAnEye == other.throughAnEye;
            }

        };

        /**
         * @brief SparseSet::structure() of the storages a fixed mesh reads beyond its Mesh.
         *
         * When one changes, each cached mesh checks that its entity still has what it was worked out from.
         */
        struct ObjectMemberships {
            uint64_t transforms      = 0;
            uint64_t worldTransforms = 0;
            uint64_t lods            = 0;
            uint64_t waters          = 0;

            bool operator==(const ObjectMemberships& other) const {
                return transforms == other.transforms && worldTransforms == other.worldTransforms
                    && lods == other.lods && waters == other.waters;
            }

            bool operator!=(const ObjectMemberships& other) const { return !(*this == other); }
        };

        /// A plant group's levels of detail: the distance they are picked at, and the hand-over from the last.
        struct PlantLevels {
            float distance     = 0.0f;  ///< The distance that picks the levels drawn.
            float fromDistance = 0.0f;  ///< The distance that picked the levels handed over from.
            float shown        = 1.0f;  ///< How far the new levels have faded in, 0..1. 1 when no hand-over runs.
        };

        /// What the cull last wrote of one plant group.
        struct PlantRecord {
            uint64_t    listed = 0;      ///< The group's revision when its objects were written.
            uint64_t    placed = 0;      ///< Its placement's revision when they were placed.
            uint32_t    first  = 0;      ///< Where its run of objects begins.
            uint32_t    count  = 0;      ///< Objects listed from first. 0 while its terrain is hidden, or once they are taken out.
            Math::AABB  bounds;          ///< Every plant in it, in world space.
            PlantLevels levels;
            bool        quiet  = false;  ///< Out of view and unchanged last frame: nothing to do while that holds.
        };

        struct Cull;           ///< What one frame's cull reads.
        struct ObjectColumns;  ///< One object's columns of RenderObjects, worked out this frame.

    private:
        /**
         * @brief Resolves the view this frame renders through into m_result: a host's free view, else the scene camera it names, else the active camera.
         *
         * @param ctx            Supplies the scene, the host view and the active camera.
         * @param viewportAspect Used by a camera in auto-aspect mode.
         * @return False, with m_result.hasCamera false, when there is nothing to render through.
         */
        bool resolveCamera(const FrameContext& ctx, float viewportAspect);

        /**
         * @brief Writes one camera's matrices and position into m_result.
         *
         * @param camera         Supplies the viewmodel projection.
         * @param seen           What it sees (viewThrough).
         * @param viewportAspect Used while camera.aspect <= 0.
         * @param playerFov      As for Camera::fieldOfView().
         * @param entity         The scene camera, or null for a free view.
         */
        void publishCamera(
            const Camera& camera,
            const CameraView& seen,
            float viewportAspect,
            std::optional<float> playerFov,
            EntityId entity
        );

        /**
         * @brief Publishes a frame that lists nothing.
         *
         * The next frame that lists works every object out again.
         */
        void publishNone(FrameContext& ctx);

        /**
         * @brief Whether this frame reads the world.
         *
         * A frame the loading cover hides reads it only when its backend reads the world it last drew (RenderReadiness::readsWorld) and none is replacing it.
         *
         * @param ctx  The frame.
         * @param last Scene::epoch() of the last frame: the world that RenderReadiness speaks of.
         */
        static bool isRead(const FrameContext& ctx, uint64_t last);

        /**
         * @brief What this frame's cull reads, through the resolved camera and against what the last frame left.
         *
         * @param ctx            The frame. Its scene has a Transform storage.
         * @param viewportHeight In pixels, which the screen-size cull is measured in.
         * @return The cull's inputs.
         */
        Cull readFrame(FrameContext& ctx, float viewportHeight);

        /// Calls @p fn with each per-object column: the object states, RenderObjects' columns and the entities.
        template <typename Fn>
        void forEachColumn(Fn&& fn);

        /// On a frame isRead skips, makes the column pages that the next read frame grows into, as the frame's work allows (FrameWork).
        void reserveColumns(FrameContext& ctx);

        /// The columns job's next piece: a page of a column with room for fewer than m_ahead objects.
        std::optional<FrameJob::Piece> nextColumnPage();

        /// Makes at most @p most such pages and returns how many it made.
        uint64_t makeColumnPages(uint64_t most);

        /// Sizes the columns, object states and mesh records to this frame's objects, keeping what they held.
        void sizeRecords(const Cull& cull);

        /// Culls mesh @p i by its cached columns while they hold, else by working it out.
        void cullMesh(const Cull& cull, uint32_t i);

        /// Whether cached fixed mesh @p i, worked out again, matches its cache.
        bool cacheIsCurrent(const Cull& cull, uint32_t i) const;

        /// Culls mesh @p i by working it out, and writes its columns and what differs from last frame.
        void cullWorkedOut(const Cull& cull, uint32_t i);

        /**
         * @brief Mesh @p i's columns, from its components and assets.
         *
         * None when it draws nothing.
         */
        static std::optional<ObjectColumns> workOut(const Cull& cull, uint32_t i);

        /// Whether cached fixed mesh @p i's entity still has the components that @p cached was worked out from.
        static bool stillHasComponents(const Cull& cull, uint32_t i, const MeshFacts& cached);

        /**
         * @brief How @p now differs from what index @p i held last frame, which may have been another object.
         *
         * @p otherLevels says its levels changed. None when last frame's columns do not compare.
         */
        Change changeOf(const Cull& cull, const ObjectColumns& now, uint32_t i, bool otherLevels) const;

        /// Writes object @p i's columns and entity, all but its fade, which each kind of object works out itself.
        void writeColumns(uint32_t i, const ObjectColumns& now);

        /// Lists each terrain chunk at the level its distance from the eye picks, and clears the indices the terrains took before, up to the meshes.
        void listChunks(const Cull& cull);

        /**
         * @brief Lists the terrains' plants, a group at a time in parallel.
         *
         * A group listed anew, or with none of its plants listed, is written whole; the others are seen again.
         */
        void listPlants(const Cull& cull);

        /**
         * @brief Clears the objects plant group @p g listed that its run no longer holds.
         *
         * Runs for every group before any group writes, so none clears what another wrote.
         */
        void unlistMoved(const Cull& cull, size_t g);

        /**
         * @brief Writes plant group @p g's columns at its placement, at the levels its distance picks.
         *
         * None while its terrain is hidden.
         */
        void writePlants(const Cull& cull, size_t g);

        /// Updates plant group @p g's plants as their terrain and the eye move: their placement, their levels, one hand-over at a time, which are seen, and how far each has faded out.
        void seePlants(const Cull& cull, size_t g);

        /**
         * @brief Fades a plant group's new levels in by @p seconds more, or, with none fading in, picks them again once @p distance is far enough from the one that picked them.
         *
         * @return Whether the levels are drawn otherwise than last frame.
         */
        static bool advancePlantLevels(PlantLevels& levels, float distance, float seconds);

        /**
         * @brief Draws plant object @p i at @p levels: the old level, with the new one fading in until whole, and both fading out at the plant's reach.
         *
         * @p seen is its reach over its distance (Culling::WHOLE), 0 out of view.
         *
         * @return Remade when the mesh drawn changed.
         */
        Change drawPlantLevel(
            uint32_t i,
            const TerrainPlantDraw& plant,
            const PlantLevels& levels,
            float seen
        );

        /**
         * @brief Writes terrain object @p i, a chunk or a plant, as fixed.
         *
         * @p seen is how many times over its limit it is (Culling::WHOLE), 0 out of view. @p otherLevels says its levels changed.
         */
        void writeTerrainObject(
            const Cull& cull,
            uint32_t i,
            const ObjectColumns& now,
            float seen,
            bool otherLevels
        );

        /// Writes object @p i as one that draws nothing: a mesh hidden or unable to draw, or a slot a plant group's run left.
        void clearObject(const Cull& cull, uint32_t i);

        /**
         * @brief Gathers the lists of RenderObjects from the first @p total objects.
         *
         * @return Whether any object asks for a warning.
         */
        bool gatherLists(uint32_t total);

        /// Moves the serials on, logs the warnings when @p warned, and keeps what the next frame compares with.
        void closeFrame(const Cull& cull, bool warned);

    private:
        Visibility m_result;
        bool       m_noCameraLogged = false;  ///< The no-camera warning fires once per gap.

        PagedArray<ObjectState>               m_objects;     ///< Per object: what the cull found this frame.
        std::vector<uint64_t>                 m_stamps;      ///< Per Mesh index: SparseSet::stampAt() of the Mesh its columns are of.
        std::vector<std::optional<MeshFacts>> m_cached;      ///< Per Mesh index: for a fixed mesh with cached columns, what they were worked out from.
        std::vector<uint32_t>                 m_movers;      ///< Casters that are not fixed, which follow the fixed ones in RenderObjects::scene. A member to keep its capacity.
        std::vector<uint32_t>                 m_shadowless;  ///< Objects that cast no shadow, which end RenderObjects::scene. A member to keep its capacity.

        std::optional<ObjectSources> m_sources;         ///< Last frame's. None when this frame must not compare with it.
        ObjectMemberships            m_memberships;     ///< Last frame's.
        uint32_t                     m_checkPhase = 0;  ///< Which residue mod FIXED_CHECK_STRIDE is checked.
        uint32_t                     m_lastTotal  = 0;  ///< Objects last frame, terrain chunks and plants included.
        uint32_t                     m_meshFirst  = 0;  ///< Last frame's Cull::meshFirst.
        uint32_t                     m_terrainEnd = 0;  ///< Where the plants' slots and the chunks ended last frame.
        uint32_t                     m_plantCount = 0;  ///< TerrainFrame::plants' length last frame.
        std::vector<PlantRecord>     m_plantRecords;    ///< Per plant group.

        uint64_t m_fixedMovedEpoch  = UINT64_MAX;  ///< Scene::epoch() in which a fixed mesh that broke its promise was last logged.
        bool     m_posedWaterLogged = false;
        std::vector<MeshHandle> m_uncharted;       ///< Meshes logged as lit live for want of charts, once a run.
        uint64_t m_world            = 0;           ///< Scene::epoch() of the last frame, read or not.

        size_t                      m_ahead = 0;  ///< While reserveColumns runs the lane, how many objects the columns make room for.
        MemberJob<VisibilitySystem> m_columns;    ///< Makes the columns' pages ahead.
        FrameLane                   m_lane;       ///< Runs m_columns.
};

} // namespace Vkm::Engine
