// A world held at any stage of its arrival keeps its host and its game: a host's quit, as the window's close button makes, a quit from code, a scene asked for and a network session all work behind the screen.

#include <cstdint>
#include <string>

#include "core/frame/arrival_stages.h"
#include "core/frame/loading_frame.h"
#include "core/frame/scene_change.h"
#include "core/frame/terrain_frame.h"
#include "core/frame_context.h"
#include "core/system.h"
#include "ecs/component/physics/collider.h"
#include "ecs/component/scene/name.h"
#include "ecs/component/scene/transform.h"
#include "io/project/roots.h"
#include "io/scene/scene_serializer.h"
#include "net/net_session.h"
#include "net/wire/schema.h"
#include "resource/asset/mesh_asset.h"
#include "resource/asset/texture_asset.h"
#include "resource/resource_manager.h"

#include "harness/bodies.h"
#include "harness/check.h"
#include "harness/match.h"
#include "harness/world.h"
#include "loading/drawn_world.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

using Stage = ArrivalStages::Stage;

constexpr int MOST = 10000;  // Frames at most; it only stops a hang.

constexpr int STAGES = static_cast<int>(Stage::Over);

constexpr int   PLAYED = 4 * static_cast<int>(TICK_RATE);  // Frames of a match at the most, which the join comes in.
constexpr float LAID   = -4.0f;                            // Where Match lays its crates, in z.
constexpr float MOVED  = -8.0f;                            // Where the server moves one.

class Holder final : public System {
    public:
        explicit Holder(Stage stage) : m_stage(stage) {}

        void init(FrameContext& ctx) override { ctx.uploads = &m_renderer; }

        void update(FrameContext& ctx) override {
            ctx.loading            = &m_screen;
            ctx.readiness.programs = m_stage == Stage::Programs ? 1u : 0u;
            m_terrain.owed         = m_stage == Stage::Terrain ? 1u : 0u;
            ctx.terrain            = &m_terrain;
            ArrivalStages* stages = ctx.sceneChange.arriving();
            if (!stages || m_stage < Stage::Uploads || stages->stage() < Stage::Uploads) return;
            const auto open = [](Stage) { return uint64_t{0}; };
            const auto left = [&](Stage at, uint64_t) { return at == m_stage ? 1u : 0u; };
            stages->advance(Stage::Uploads, Stage::Over, open, left);
        }

    private:
        Stage                m_stage;
        DrawnWorld::Renderer m_renderer;
        LoadingFrame         m_screen;
        TerrainFrame         m_terrain;
};

void holdAt(Game& game, Stage stage) {
    ResourceManager& resources = game.resources();
    if (stage == Stage::Begun) {
        // A collider whose mesh never decodes, so no tick runs (ticksWait).
        MeshAsset mesh;
        mesh.loading = true;
        ColliderPart part;
        part.shape = ColliderShape::Mesh;
        part.mesh  = resources.add(std::move(mesh), "test:never");
        addBody(game.scene(), glm::vec3(0.0f), part, Vkm::Physics::Motion::Static);
    }
    if (stage == Stage::Loads) {
        TextureAsset texture;
        texture.loading = true;
        resources.add(std::move(texture), "test:never");
    }
    game.engine().sceneChange().coverUntilReady();
    game.engine().addSystem<Holder>(SystemStage::Editor, stage);
}

bool held(Game& game, Stage stage) {
    const ArrivalStages* stages = game.engine().sceneChange().arriving();
    return stages && stages->stage() == stage && stages->left() > 0;
}

bool hasNamed(const Scene& scene, const std::string& name) {
    bool found = false;
    scene.forEach<Name>([&](EntityId, const Name& each) { found = found || name == each.value; });
    return found;
}

} // namespace

TEST("a world held at any stage of its arrival ends with its session as its host quits, as the window's close button makes it") {
    for (int s = 0; s < STAGES; ++s) {
        const auto stage = static_cast<Stage>(s);
        Game game;
        holdAt(game, stage);
        int quitIn = 0;
        int last   = 0;
        game.runUntil(MOST, [&](int frame) {
            last = frame;
            if (quitIn == 0 && held(game, stage)) {
                quitIn = frame;
                game.engine().quit();
            }
            return false;
        });
        CHECK(quitIn > 0);
        CHECK(last == quitIn);
    }
}

TEST("a world held at any stage of its arrival ends with its session as its game quits") {
    for (int s = 0; s < STAGES; ++s) {
        const auto stage = static_cast<Stage>(s);
        Game game;
        holdAt(game, stage);
        int quitIn = 0;
        int last   = 0;
        game.runUntil(MOST, [&](int frame) {
            last = frame;
            if (quitIn == 0 && held(game, stage)) {
                quitIn = frame;
                game.engine().sceneChange().quit();
            }
            return false;
        });
        CHECK(quitIn > 0);
        CHECK(last == quitIn);
    }
}

TEST("a world held at any stage of its arrival is replaced by a scene asked for") {
    openProject();
    {
        World author;
        const EntityId id = author.scene.createEntity();
        author.scene.add(id, makeName("Next"));
        REQUIRE(SceneSerializer::save(author.scene, author.resources, (Roots::scenes() / "next.json").string()));
    }
    for (int s = 0; s < STAGES; ++s) {
        const auto stage = static_cast<Stage>(s);
        Game game;
        holdAt(game, stage);
        bool asked = false;
        const int came = game.runUntil(MOST, [&](int) {
            if (!asked && held(game, stage)) {
                asked = true;
                game.engine().sceneChange().load("scenes/next.json", game.scene().epoch());
            }
            return hasNamed(game.scene(), "Next");
        });
        CHECK(asked);
        CHECK(came > 0);
    }
}

TEST("a client held at any stage of its arrival joins its server and gets the world as the server has it") {
    for (int s = 0; s < STAGES; ++s) {
        const auto stage = static_cast<Stage>(s);
        // Each match registers the engine's types, which go on an empty schema (registerEngineNetTypes).
        NetSchema::clear();
        Match match;
        holdAt(match.client, stage);
        bool joined = false;
        // Read in its frame: the sessions close when the match ends.
        const int came = match.playUntil(PLAYED, [&](int frame) {
            if (frame == 1) match.server.scene().get<Transform>(match.crates[0]).position.z = MOVED;
            if (!joined && held(match.client, stage)) {
                joined = true;
                REQUIRE(match.client.join(loopback(match.port), TICK_RATE));
            }
            if (!joined || !match.clientNet().isPlaying()) return false;
            const Scene& client  = match.client.scene();
            const EntityId crate = client.liveAt(match.crates[0].slot());
            // Nearer where the server put it than where it was laid.
            return crate && client.get<Transform>(crate).position.z < (LAID + MOVED) / 2.0f;
        }, nullptr, false);
        CHECK(joined);
        CHECK(came > 0);
    }
}
