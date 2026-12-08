// What a frame the loading cover hides builds of the world: nothing but the pages its columns grow into, while its backend draws the cover alone; the view a capture or a warming draws from, while it reads the world.

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

#include <glm/glm.hpp>

#include "base/container/paged_array.h"
#include "core/frame/arrival_stages.h"
#include "core/frame/render_readiness.h"
#include "core/frame/scene_change.h"
#include "core/frame/visibility.h"
#include "core/frame_work.h"
#include "ecs/component/render/camera.h"
#include "ecs/component/render/mesh.h"
#include "ecs/component/scene/transform.h"
#include "ecs/scene.h"
#include "engine_defaults.h"
#include "resource/resource_manager.h"
#include "system/hierarchy/hierarchy_system.h"
#include "system/loading/loading_system.h"
#include "system/render/render_backend.h"
#include "system/render/render_system.h"
#include "system/render/render_view.h"
#include "system/visibility/visibility_system.h"

#include "harness/backend.h"
#include "harness/check.h"
#include "harness/world.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

constexpr uint32_t MESHES = 6;     // The world's, each in the scene's list.
constexpr int      OWED   = 4;     // Frames the backend owes the world's arrival for.
constexpr int      MOST   = 1000;  // Frames a run takes at the most; it only stops a hang.
constexpr uint32_t PAGED  = PagedArray<glm::mat4>::PAGE + 1;  // Meshes past a page of the columns.

void build(Scene& scene, ResourceManager& resources, uint32_t meshes) {
    const MeshHandle     cube  = resources.add(engineShape(EngineDefaults::Shapes::CUBE), "test:cube");
    const MaterialHandle stone = resources.add(MaterialAsset{}, "test:stone");
    const EntityId eye = scene.createEntity();
    scene.add(eye, Transform{});
    scene.add(eye, Camera{});
    for (uint32_t i = 0; i < meshes; ++i) {
        const EntityId id = scene.createEntity();
        Transform pose;
        pose.position = {static_cast<float>(i), 0.0f, -5.0f};
        scene.add(id, pose);
        Mesh drawn;
        drawn.mesh     = cube;
        drawn.material = stone;
        scene.add(id, drawn);
    }
}

class Reader : public BlankBackend {
    public:
        struct Word {
            bool     readsWorld = true;
            uint32_t owed       = 0;  ///< Uploads it owes the world's arrival.
        };

        struct Seen {
            bool     covered    = false;
            bool     hasCamera  = false;
            size_t   drawn      = 0;  ///< RenderObjects::scene's size.
            uint64_t serial     = 0;
            bool     readsWorld = false;
        };

    public:
        Reader(std::vector<Seen>& frames, Word owing, Word owed) : m_frames(frames), m_owing(owing), m_owed(owed) {}
        ~Reader() override = default;

        Reader(const Reader& other) = delete;
        Reader& operator=(const Reader& other) = delete;

        Reader(Reader && other) = delete;
        Reader& operator=(Reader && other) = delete;

    public:
        void render(const RenderView& view, const ResourceManager&) override {
            ++m_drawn;
            m_frames.push_back({
                view.loadingCovers() || view.splashShows(),
                view.hasCamera,
                view.objects->scene.size(),
                view.objects->serial,
                said().readsWorld
            });
            if (m_drawn > OWED && view.arrival) view.arrival->finish();
        }
        RenderReadiness readiness() const override {
            const Word word = said();
            RenderReadiness owing;
            owing.readsWorld = word.readsWorld;
            owing.uploads    = word.owed;
            return owing;
        }

    private:
        Word said() const { return m_drawn <= OWED ? m_owing : m_owed; }

    private:
        std::vector<Seen>& m_frames;
        Word               m_owing;
        Word               m_owed;
        int                m_drawn = 0;
};

const Reader::Seen* liftOf(const std::vector<Reader::Seen>& frames) {
    for (size_t i = 1; i < frames.size(); ++i) {
        if (frames[i - 1].covered && !frames[i].covered) return &frames[i];
    }
    return nullptr;
}

std::vector<Reader::Seen> arrive(Reader::Word owing, Reader::Word owed) {
    std::vector<Reader::Seen> frames;
    Game game;
    build(game.scene(), game.resources(), MESHES);
    game.systems().render.setBackend(std::make_unique<Reader>(frames, owing, owed), game.engine().window());
    game.engine().addSystem<LoadingSystem>(SystemStage::Simulation);
    game.engine().sceneChange().coverUntilReady();
    game.runUntil(MOST, [&](int) { return liftOf(frames) != nullptr; });
    return frames;
}

std::vector<size_t> capacities(const Visibility& seen) {
    const RenderObjects& objects = seen.objects;
    return {
        objects.models.capacity(), objects.bounds.capacity(), objects.draws.capacity(),
        objects.skinFirst.capacity(), objects.keys.capacity(),
        objects.bases.capacity(), objects.fades.capacity(), seen.entities.capacity()
    };
}

struct Culled {
    World            frame;
    HierarchySystem  hierarchy;
    VisibilitySystem cull;

    Culled() { frame.chrome.viewport = {0, 0, 320, 180}; }

    const Visibility& look() {
        frame.work.beginFrame(std::chrono::steady_clock::now(), 0.0f, frame.sceneChange.covered());
        hierarchy.update(frame.ctx);
        cull.update(frame.ctx);
        return *frame.ctx.visibility;
    }
};

} // namespace

TEST("a frame the loading cover hides culls nothing of a world its backend draws nothing of, and the frame the cover lifts on holds the whole world") {
    const std::vector<Reader::Seen> frames = arrive({false, 1}, {true, 0});

    // The cull reads the word the backend said after the frame before.
    int skipped = 0;
    for (size_t i = 1; i < frames.size(); ++i) {
        if (!frames[i].covered || frames[i - 1].readsWorld) continue;
        CHECK(!frames[i].hasCamera);
        CHECK(frames[i].drawn == 0u);
        CHECK(frames[i].serial == frames[i - 1].serial);
        ++skipped;
    }
    CHECK(skipped == OWED);

    const Reader::Seen* lift = liftOf(frames);
    REQUIRE(lift);
    CHECK(lift->hasCamera);
    CHECK(lift->drawn == MESHES);
}

TEST("a frame the loading cover hides holds the whole world where its backend reads it, as a capture or a world's first draws do") {
    const std::vector<Reader::Seen> frames = arrive({true, 1}, {true, 0});

    int read = 0;
    for (size_t i = 1; i < frames.size(); ++i) {
        if (!frames[i].covered) continue;
        REQUIRE(frames[i - 1].readsWorld);
        CHECK(frames[i].hasCamera);
        CHECK(frames[i].drawn == MESHES);
        CHECK(frames[i].serial > frames[i - 1].serial);
        ++read;
    }
    CHECK(read >= OWED);
}

TEST("under the cover a world come since the backend's word is not culled until the backend has had a frame of it, nor one a load will replace") {
    Culled at;
    build(at.frame.scene, at.frame.resources, MESHES);
    REQUIRE(at.look().hasCamera);
    // A host with no loading screen is covered from the ask.
    at.frame.sceneChange.coverUntilReady();
    at.frame.readiness.readsWorld = true;
    REQUIRE(at.frame.sceneChange.covered());
    REQUIRE(at.look().hasCamera);

    // Another world in its place: the word is of the one before.
    at.frame.scene.clear();
    build(at.frame.scene, at.frame.resources, MESHES + 1);
    CHECK(!at.look().hasCamera);
    const Visibility& next = at.look();
    CHECK(next.hasCamera);
    CHECK(next.objects.scene.size() == MESHES + 1);

    // A world asked for: the one standing is covered until it goes.
    at.frame.sceneChange.load("scenes/next.json", at.frame.scene.epoch());
    REQUIRE(at.frame.sceneChange.covered());
    CHECK(!at.look().hasCamera);
}

TEST("under the cover the columns of a world its backend reads nothing of yet are made ahead as the frame's work allows, so the frame that first reads it makes none") {
    Culled at;
    at.frame.sceneChange.coverUntilReady();
    at.frame.readiness.readsWorld = false;
    build(at.frame.scene, at.frame.resources, PAGED);

    std::vector<size_t> held = capacities(at.look());
    for (int frame = 0; frame < MOST && *std::min_element(held.begin(), held.end()) < PAGED; ++frame) {
        const Visibility& seen = at.look();
        REQUIRE(!seen.hasCamera);
        held = capacities(seen);
    }
    CHECK(*std::min_element(held.begin(), held.end()) >= PAGED);

    at.frame.readiness.readsWorld = true;
    const Visibility& read = at.look();
    REQUIRE(read.hasCamera);
    CHECK(read.objects.scene.size() == PAGED);
    CHECK(capacities(read) == held);
}
