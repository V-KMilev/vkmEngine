// What the backend keeps of a world's objects from frame to frame: lightmap places, GPU copies (GLHeldObjects), the shadow plan and the fixed world's digest. In every frame of a world edited at random, each is what one made from nothing is.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include "vkm_opengl/buffer/stream_ring.h"
#include "vkm_opengl/core/gl.h"

#include "asset/gl_asset_mirror.h"
#include "asset/gl_asset_programs.h"
#include "asset/gl_material.h"
#include "asset/gl_mesh.h"
#include "asset/gl_spent_textures.h"
#include "base/math/aabb.h"
#include "base/math/random.h"
#include "convention/gl_bindings.h"
#include "core/frame/host_view.h"
#include "core/frame/pose_buffer.h"
#include "core/frame/render_objects.h"
#include "core/frame_work.h"
#include "core/host_chrome.h"
#include "ecs/component/landscape/water.h"
#include "ecs/component/render/camera.h"
#include "ecs/component/render/lod.h"
#include "ecs/component/render/mesh.h"
#include "ecs/component/scene/hidden.h"
#include "ecs/component/scene/transform.h"
#include "ecs/scene.h"
#include "frame/gl_object_buffer.h"
#include "frame/light/gl_shadow_plan.h"
#include "io/asset/engine_assets.h"
#include "offline/gl_fixed_world.h"
#include "resource/asset/mesh_asset.h"
#include "resource/resource_manager.h"
#include "storage/gl_held_objects.h"
#include "storage/light/gl_lightmaps.h"
#include "system/hierarchy/hierarchy_system.h"
#include "system/render/render_limits.h"
#include "system/visibility/visibility_system.h"

#include "harness/check.h"
#include "harness/projects.h"
#include "harness/world.h"
#include "render/opengl/listed_world.h"
#include "render/opengl/scenery.h"
#include "render/opengl/shadow_plans.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

struct Followers {
    GLShadowPlan            plan;
    GLLightmaps             maps;
    GLObjectBuffer          buffer;
    GLFixedWorld            fixed;
    Vkm::OpenGL::StreamRing ring;

    void arrive() {
        plan.invalidate();
        maps.arrive();
        buffer.arrive();
    }

    bool isUp(const RenderObjects& objects) const {
        return maps.written().isCompleteFor(objects) && buffer.written().isCompleteFor(objects);
    }
};

std::vector<char> bound(GLuint point, size_t bytes) {
    GLint buffer = 0;
    glGetIntegeri_v(GL_SHADER_STORAGE_BUFFER_BINDING, point, &buffer);
    std::vector<char> read(bytes);
    if (bytes > 0) glGetNamedBufferSubData(static_cast<GLuint>(buffer), 0, static_cast<GLsizeiptr>(bytes), read.data());
    return read;
}

std::vector<std::vector<char>> onGpu(const Followers& followers, size_t count) {
    namespace SSBO = GLBindings::SSBOBindingPoints;
    followers.buffer.bind();
    std::vector<std::vector<char>> held = {
        bound(SSBO::INSTANCE_MODELS, count * sizeof(glm::mat4)),
        bound(SSBO::INSTANCE_FLAGS, count * sizeof(uint32_t)),
        bound(SSBO::INSTANCE_SKIN_BASE, count * sizeof(uint32_t)),
        bound(SSBO::INSTANCE_BOXES, count * sizeof(Math::AABB)),
    };
    if (!followers.maps.any()) return held;
    followers.maps.bindObjects();
    held.push_back(bound(SSBO::INSTANCE_LIGHTMAP, count * GLLightmaps::ENTRY_BYTES));
    return held;
}

class Followed : Gpu {
    public:
        explicit Followed(uint64_t seed = 1) : m_random(seed) {
            m_frame.chrome.viewport = {0, 0, 320, 180};
            ResourceManager& resources = m_frame.resources;
            const MeshAsset sphere = engineShape(EngineShapes::SPHERE);
            MeshAsset alone   = sphere;
            MeshAsset skinned = engineShape(EngineShapes::CUBE);
            alone.chartsOf = "test:alone";
            skinned.skin.assign(skinned.vertices.size(), SkinVertex{{0, 0, 0, 0}, {255, 0, 0, 0}});
            cube     = resources.add(engineShape(EngineShapes::CUBE), "test:cube");
            ball     = resources.add(MeshAsset(sphere), "test:ball");
            level    = resources.add(MeshAsset(sphere), "test:ball:lod1");
            walker   = resources.add(std::move(skinned), "test:walker");
            m_meshes = {cube, ball, level, resources.add(std::move(alone), "test:alone"), walker};
            holes = texture(resources, "test:holes", 4, TextureUsage::Color, [](uint32_t x, uint32_t) {
                return glm::vec4(x % 2 == 0 ? 1.0f : 0.0f);
            });
            MaterialAsset glass;
            glass.type     = MaterialType::Transparent;
            glass.albedo.w = 0.5f;
            m_materials = {
                material(resources, "test:solid", glm::vec3(0.5f)),
                cut("test:leaf"),
                cut("test:frond", holes),
                resources.add(std::move(glass), "test:glass")
            };
            begin();
        }

    public:
        Scene& scene() { return m_frame.scene; }

        EntityId place(const MeshHandle& drawn, const glm::vec3& at, bool fixed) {
            const EntityId id = scene().createEntity();
            Transform pose;
            pose.position = at;
            scene().add(id, pose);
            Mesh mesh;
            mesh.mesh     = drawn;
            mesh.material = m_materials[0];
            mesh.movable  = !fixed;
            scene().add(id, mesh);
            m_live.push_back(id);
            return id;
        }

        void remove(EntityId id) {
            scene().destroyEntity(id);
            m_live.erase(std::find(m_live.begin(), m_live.end(), id));
        }

        void replace() {
            scene().clear();
            begin();
            m_kept.arrive();
        }

        void edit() {
            if (m_live.size() < 8) {
                spawn();
                return;
            }
            const EntityId id = m_live[pick(m_live.size())];
            Mesh& mesh = scene().get<Mesh>(id);
            switch (pick(20)) {
                case 0:
                    spawn();
                    break;
                case 1:
                    remove(id);
                    break;
                case 2:
                    remove(m_live.back());
                    break;
                case 3:
                    remove(id);
                    spawn();
                    break;
                case 4:
                    for (uint32_t count = pick(m_live.size()); count > 0; --count) remove(m_live.back());
                    break;
                case 5:
                    for (uint32_t count = pick(30); count > 0; --count) spawn();
                    break;
                case 6:
                    scene().get<Transform>(id).position = somewhere();
                    break;
                case 7:
                    for (const EntityId each : m_live) {
                        if (scene().get<Mesh>(each).movable) scene().get<Transform>(each).position.y += 0.25f;
                    }
                    break;
                case 8:
                    mesh.mesh = m_meshes[pick(m_meshes.size())];
                    break;
                case 9:
                    mesh.material = m_materials[pick(m_materials.size())];
                    break;
                case 10:
                    mesh.castShadows = !mesh.castShadows;
                    break;
                case 11:
                    mesh.movable = !mesh.movable;
                    break;
                case 12:
                    if (scene().has<Hidden>(id)) scene().remove<Hidden>(id);
                    else scene().add(id, Hidden{});
                    break;
                case 13: {
                    // Its Mesh taken away and given again: the same entity, at another index.
                    const Mesh given = mesh;
                    scene().remove<Mesh>(id);
                    scene().add(id, given);
                    break;
                }
                case 14:
                    // The eye nearer or further: other levels of detail.
                    scene().get<Transform>(m_eye).position.z = 4.0f + static_cast<float>(pick(40));
                    break;
                case 15:
                    m_posed = !m_posed;
                    break;
                case 16:
                    // An editing host, whose cull keeps no mesh fixed, or a game's.
                    m_frame.chrome.authoring = !m_frame.chrome.authoring;
                    break;
                case 17:
                    mesh.seenBy = static_cast<SeenBy>(pick(static_cast<uint32_t>(SeenBy::Count)));
                    break;
                case 18:
                    if (scene().has<Water>(id)) {
                        scene().remove<Water>(id);
                    } else {
                        Water water;
                        water.waves = pick(2) == 0 ? 0.0f : 0.5f;
                        scene().add(id, water);
                    }
                    break;
                case 19:
                    if (scene().has<LOD>(id)) scene().remove<LOD>(id);
                    else addLevel(id);
                    break;
            }
        }

        void editAsset() {
            ResourceManager& resources = m_frame.resources;
            const size_t cutting = 1 + pick(2);
            const MaterialHandle leaf = m_materials[cutting];
            switch (pick(6)) {
                case 0: {
                    // The level takes another mesh's charts, or the ball's again.
                    MeshAsset& mesh = resources.edit(level);
                    mesh.chartsOf = mesh.chartsOf == "test:other" ? resources.get(ball).chartsOf : "test:other";
                    resources.commit(level);
                    break;
                }
                case 1: {
                    MaterialAsset& look = resources.edit(leaf);
                    const bool cuts     = look.type == MaterialType::AlphaMask;
                    look.type = cuts ? MaterialType::Opaque : MaterialType::AlphaMask;
                    resources.commit(leaf);
                    break;
                }
                case 2: {
                    TextureAsset& map = resources.edit(holes);
                    for (size_t alpha = 3; alpha < map.pixelData.size(); alpha += 4) map.pixelData[alpha] = static_cast<uint8_t>(pick(256));
                    resources.commit(holes);
                    break;
                }
                case 3: {
                    const float taller = pick(2) == 0 ? 0.8f : 1.25f;
                    MeshAsset& mesh    = resources.edit(cube);
                    for (auto& vertex : mesh.vertices) vertex.position.y *= taller;
                    mesh.computeAndSetBounds();
                    resources.commit(cube);
                    break;
                }
                case 4: {
                    // A material gone and another in its slot, worn by whoever wore it. A fixed mesh promises to keep its own, so each is given again.
                    const MaterialHandle come = cut("test:again" + std::to_string(++m_names));
                    for (const EntityId each : m_live) {
                        Mesh worn = scene().get<Mesh>(each);
                        if (worn.material != leaf && worn.movable) continue;
                        if (worn.material == leaf) worn.material = come;
                        scene().remove<Mesh>(each);
                        scene().add(each, worn);
                    }
                    m_materials[cutting] = come;
                    resources.remove(leaf);
                    break;
                }
                case 5: {
                    // A mesh gone and another in its slot, drawn by whoever drew it.
                    MeshHandle& alone     = m_meshes[ALONE];
                    const MeshHandle gone = alone;
                    resources.remove(gone);
                    alone = resources.add(
                        engineShape(EngineShapes::SPHERE),
                        "test:alone" + std::to_string(++m_names)
                    );
                    for (const EntityId each : m_live) {
                        Mesh& worn = scene().get<Mesh>(each);
                        if (worn.mesh == gone) worn.mesh = alone;
                    }
                    break;
                }
            }
        }

        void bake(const RenderObjects& objects) {
            GLLightmaps& maps = m_kept.maps;
            if (!maps.baking()) {
                m_partial = maps.any() && pick(3) == 0;
                if (m_partial) {
                    maps.beginPartialBake({});
                    return;
                }
                m_places.clear();
                for (const uint32_t o : objects.scene) {
                    if (!objects.draws[o].fixed || pick(6) == 0) continue;
                    GLLightmaps::Place& place = m_places[objects.keys[o]];
                    place.lightmap.page.x        = 0;
                    place.lightmap.scaleOffset.z = static_cast<float>(1 + pick(100000));
                    place.model                  = objects.models[o];
                }
                maps.beginBake(objects, m_mirror, m_places, 1, {});
                return;
            }
            if (pick(6) == 0) {
                maps.dropBake(m_kept.ring, m_spent);
                return;
            }
            // A frame whose bakes wait places none.
            if (pick(2) == 0) maps.placeBaking(objects, m_mirror, GLHeldObjects::PIECE);
            if (maps.placing()) return;
            maps.finishBake(m_kept.ring, m_spent);
            if (m_partial) return;
            // The lightmaps made from nothing show the same pages.
            m_whole.maps.beginBake(objects, m_mirror, m_places, 1, {});
            m_whole.maps.finishBake(m_whole.ring, m_spent);
        }

        const RenderObjects& cull() {
            pose();
            beginWork(m_frame);
            m_hierarchy.update(m_frame);
            m_cull.update(m_frame);
            return m_frame.visibility->objects;
        }

        bool follow(const RenderObjects& objects, bool covered = false, uint32_t uploads = UINT32_MAX) {
            m_lit.show(objects);
            m_mirror.sync(m_lit.view(), m_frame.resources);
            FrameJob& uploading = m_mirror.uploadsJob();
            for (uint32_t piece = 0; piece < uploads && uploading.next(); ++piece) uploading.run(UINT64_MAX);
            m_kept.buffer.upload(objects, true, true, m_kept.ring, covered);
            m_kept.maps.prepare(objects, m_mirror, m_kept.ring, covered);
            m_kept.fixed.follow(objects, m_mirror);
            if (covered) {
                if (pick(2) == 0) m_kept.buffer.fill(objects, m_kept.ring);
                if (pick(2) == 0) m_kept.maps.placeShown(objects, m_mirror, m_kept.ring);
            }
            const bool up    = m_kept.isUp(objects);
            const bool right = up ? isRight(objects) : covered;
            if (right && up && pick(3) == 0) bake(objects);
            for (Followers* each : {&m_kept, &m_whole}) each->ring.endFrame();
            m_mirror.endFrame();
            m_spent.endFrame();
            if (m_spent.next()) m_spent.run(UINT64_MAX);
            return right;
        }

        uint32_t pick(size_t count) {
            return static_cast<uint32_t>(m_random.nextInt(0, static_cast<int>(count) - 1));
        }

        // The frames compared, those among them with lightmaps shown, and those whose copies were all up, so the sun's layers were compared.
        uint32_t compared() const { return m_compared; }
        uint32_t lit() const { return m_litFrames; }
        uint32_t up() const { return m_upFrames; }

    public:
        MeshHandle cube;
        MeshHandle ball;
        MeshHandle level;   // A level of detail of the ball, with charts of its own or the ball's.
        MeshHandle walker;  // Skinned.

        TextureHandle holes;  // What one of the materials is cut by.

    private:
        static constexpr size_t ALONE = 3;  // Which of m_meshes has charts of its own.

        MaterialHandle cut(const std::string& name, const TextureHandle& map = {}) {
            MaterialAsset made;
            made.type          = MaterialType::AlphaMask;
            made.albedoTexture = map;
            return m_frame.resources.add(std::move(made), name);
        }

        void begin() {
            m_live.clear();
            m_eye = scene().createEntity();
            Transform pose;
            pose.position = {0.0f, 4.0f, 14.0f};
            scene().add(m_eye, pose);
            scene().add(m_eye, Camera{});
        }

        glm::vec3 somewhere() {
            const auto x = static_cast<float>(pick(32));
            const auto y = static_cast<float>(pick(6));
            const auto z = static_cast<float>(pick(32));
            return {x - 16.0f, y, z - 16.0f};
        }

        void spawn() {
            const MeshHandle& drawn = m_meshes[pick(m_meshes.size())];
            const glm::vec3 at = somewhere();
            const EntityId id = place(drawn, at, pick(2) == 0);
            scene().get<Transform>(id).scale = glm::vec3(static_cast<float>(1 + pick(3)));
            Mesh& mesh = scene().get<Mesh>(id);
            mesh.material    = m_materials[pick(m_materials.size())];
            mesh.castShadows = pick(5) > 0;
            if (pick(3) == 0) addLevel(id);
        }

        void addLevel(EntityId id) {
            LOD lod;
            lod.levels.push_back({AssetRef<MeshAsset>(level), 15.0f});
            scene().add(id, lod);
        }

        void pose() {
            m_poses.clear();
            m_frame.poses = &m_poses;
            if (!m_posed) return;
            for (const EntityId id : m_live) {
                if (scene().get<Mesh>(id).mesh == walker) m_poses.mapEntity(id, m_poses.addSlice(1));
            }
            for (uint32_t slice = 0; slice < m_poses.slices().size(); ++slice) {
                const PoseWrite write = m_poses.writeTo(slice);
                *write.global  = glm::mat4(1.0f);
                *write.palette = glm::mat4(1.0f);
                finishSlice(write);
            }
        }

        bool isRight(const RenderObjects& objects) {
            ++m_compared;
            m_litFrames += m_kept.maps.any() ? 1 : 0;
            m_whole.arrive();
            m_whole.buffer.upload(objects, true, true, m_whole.ring);
            m_whole.maps.prepare(objects, m_mirror, m_whole.ring);
            const bool held = onGpu(m_kept, objects.draws.size()) == onGpu(m_whole, objects.draws.size());
            if (!held) std::printf("  what the GPU holds is not as made from nothing\n");
            GLFixedWorld fixed;
            fixed.follow(objects, m_mirror);
            const bool digested = digestsOf(m_kept.fixed) == digestsOf(fixed);
            if (!digested) std::printf("  the fixed world's digest is not as made from nothing\n");
            return castsRight(objects) && held && digested;
        }

        bool castsRight(const RenderObjects& objects) {
            m_lit.build(m_kept.plan, objects, m_mirror);
            m_lit.build(m_whole.plan, objects, m_mirror);
            const bool planned = same(m_kept.plan, m_whole.plan);
            if (!planned) std::printf("  the shadow plan is not as made from nothing\n");
            const bool tiles = m_tiles.draw(m_kept.plan, objects, m_mirror);
            if (!tiles) std::printf("  a tile left as it was shows other shadows\n");

            m_layers.draw(m_kept.plan, objects, m_mirror);
            // While a replaced mesh waits to go up, a caster reaches past the box it is culled by, so a rectangle may miss it.
            const bool up     = m_mirror.deferred() == 0;
            const bool layers = !up || m_layers.showsAsDrawnNow(m_whole.plan, objects, m_mirror);
            m_upFrames += up ? 1 : 0;
            if (!layers) std::printf("  a layer of the sun shows other casters\n");
            return planned && tiles && layers;
        }

        static std::vector<uint64_t> digestsOf(const GLFixedWorld& fixed) {
            using Reads = GLFixedWorld::Reads;
            std::vector<uint64_t> answers{
                fixed.digest(Reads::Looks),
                fixed.digest(Reads::Cuts),
                fixed.isUp() ? 1u : 0u
            };
            for (const float east : {-4.0f, 5.0f}) {
                const Math::AABB region{{east - 4.0f, 0.0f, -6.0f}, {east + 4.0f, 4.0f, 6.0f}};
                answers.push_back(fixed.digest(region, Reads::Looks));
                answers.push_back(fixed.digest(region, Reads::Cuts));
                answers.push_back(fixed.isUp(region) ? 1u : 0u);
                for (const glm::vec3& sun : {glm::vec3(0.3f, -1.0f, 0.2f), glm::vec3(-1.0f, -0.4f, 0.0f)}) {
                    answers.push_back(fixed.shadeDigest(region, sun));
                    answers.push_back(fixed.isShadeUp(region, sun) ? 1u : 0u);
                }
            }
            return answers;
        }

    private:
        World            m_frame;
        HierarchySystem  m_hierarchy;
        VisibilitySystem m_cull;
        PoseBuffer       m_poses;
        GLAssetPrograms  m_uploads;
        GLSpentTextures  m_spent;
        GLAssetMirror    m_mirror{m_uploads, m_spent};

        std::vector<MeshHandle>     m_meshes;
        std::vector<MaterialHandle> m_materials;
        std::vector<EntityId>       m_live;
        EntityId                    m_eye;
        bool                        m_posed = false;

        Lit       m_lit;
        Followers m_kept;
        Followers m_whole;

        TilesShown  m_tiles;
        LayersShown m_layers;

        GLLightmaps::Places m_places;           // Of the bake under way.
        bool                m_partial = false;  // Whether that one is of some lights alone, which places nothing.
        Math::Rng           m_random;
        uint32_t            m_names     = 0;  // The assets made in another's slot.
        uint32_t            m_compared  = 0;
        uint32_t            m_litFrames = 0;
        uint32_t            m_upFrames  = 0;
};

} // namespace

TEST("a hidden mesh that took the index of a shadow caster gone from the end casts from the frame it is shown in, though another caster goes in that frame") {
    Followed world;
    world.place(world.cube, {0.0f, 0.0f, 0.0f}, false);
    const EntityId second = world.place(world.cube, {2.0f, 0.0f, 0.0f}, false);
    const EntityId last   = world.place(world.cube, {4.0f, 0.0f, 0.0f}, false);
    CHECK(world.follow(world.cull()));

    world.remove(last);
    CHECK(world.follow(world.cull()));
    const EntityId hidden = world.place(world.ball, {4.0f, 0.0f, 2.0f}, false);
    world.scene().add(hidden, Hidden{});
    CHECK(world.follow(world.cull()));

    // As many casters as the frame before.
    world.remove(second);
    world.scene().remove<Hidden>(hidden);
    const RenderObjects& shown = world.cull();
    REQUIRE(shown.casterCount == 2u);
    CHECK(world.follow(shown));
}

TEST("what is kept of a world's objects through worlds edited at random, rendered, covered or missed by the renderer, is in each frame what one made from nothing is: their copies and lightmap places, the shadows cast, the tiles and the sun's layers shown, and the fixed world's digest") {
    constexpr uint32_t WORLDS = 3;
    constexpr uint32_t FRAMES = 400;
    uint32_t compared = 0;
    uint32_t lit      = 0;
    uint32_t up       = 0;
    for (uint64_t seed = 1; seed <= WORLDS; ++seed) {
        Followed world(seed);
        uint32_t covered = 0;  // the frames the loading screen covers yet
        for (uint32_t frame = 0; frame < FRAMES; ++frame) {
            if (world.pick(60) == 0) {
                world.replace();
                covered = world.pick(8);
            }
            for (uint32_t edits = world.pick(4); edits > 0; --edits) world.edit();
            if (world.pick(15) == 0) world.editAsset();
            const RenderObjects& objects = world.cull();
            // A frame the cull wrote and the renderer never saw, as a window of no pixels has.
            if (world.pick(40) == 0) continue;
            const uint32_t uploads = world.pick(3) == 0 ? world.pick(3) : UINT32_MAX;
            const bool right = world.follow(objects, covered > 0, uploads);
            if (!right) std::printf("  world %u, frame %u\n", static_cast<uint32_t>(seed), frame);
            REQUIRE(right);
            covered -= covered > 0 ? 1 : 0;
        }
        compared += world.compared();
        lit      += world.lit();
        up       += world.up();
    }
    std::printf("  %u frames compared, %u with lightmaps shown, %u with every copy up\n", compared, lit, up);
    CHECK(compared > WORLDS * FRAMES / 2);
    CHECK(lit > compared / 4);
    CHECK(up > compared / 4);
}
