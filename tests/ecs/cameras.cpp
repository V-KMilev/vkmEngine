// Which camera a game is seen through.

#include <cmath>
#include <vector>

#include <glm/gtc/constants.hpp>

#include "vkm_platform/input/input_state.h"

#include "core/frame/visibility.h"
#include "core/input_map.h"
#include "core/player_settings.h"
#include "ecs/component/audio/audio_source.h"
#include "ecs/component/render/camera.h"
#include "ecs/component/scene/transform.h"
#include "ecs/scene.h"
#include "ecs/settings/environment.h"
#include "resource/asset/audio_clip_asset.h"
#include "resource/resource_manager.h"
#include "system/audio/audio_system.h"
#include "system/script/behavior.h"
#include "system/script/behaviors.h"

#include "harness/check.h"
#include "harness/game.h"
#include "harness/player.h"

using namespace Vkm::Audio;
using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace CameraTests {

class CameraAsker : public Behavior<CameraAsker> {
    public:
        void onRealtimeUpdate(float) override { asked = camera(); }

        static inline EntityId asked;
};

} // namespace CameraTests

VKM_BEHAVIOR(::CameraTests::CameraAsker)
VKM_REFLECT_END()

namespace {

EntityId addCamera(Scene& scene, bool active, const glm::quat& facing = glm::quat(1, 0, 0, 0)) {
    const EntityId id = scene.createEntity();
    Transform pose;
    pose.rotation = facing;
    scene.add(id, pose);
    Camera lens;
    lens.active = active;
    scene.add(id, lens);
    return id;
}

class Witness : public System {
    public:
        Witness()  = default;
        ~Witness() override = default;

        Witness(const Witness& other) = delete;
        Witness& operator=(const Witness& other) = delete;

        Witness(Witness && other) = delete;
        Witness& operator=(Witness && other) = delete;

    public:
        void fixedUpdate(FrameContext& ctx) override { m_aim = ctx.input.command().view; }
        void update(FrameContext& ctx) override {
            m_seen       = ctx.visibility ? ctx.visibility->cameraEntity : EntityId{};
            m_projection = ctx.visibility ? ctx.visibility->camera.projection : glm::mat4(1.0f);
        }

        EntityId  seen() const { return m_seen; }
        glm::quat aim() const { return m_aim; }
        glm::mat4 projection() const { return m_projection; }

    private:
        EntityId  m_seen;
        glm::quat m_aim{1, 0, 0, 0};
        glm::mat4 m_projection{1.0f};
};

class Ear {
    public:
        static constexpr uint32_t RATE = 48000;

    public:
        explicit Ear(Game& game)
            : m_game(game)
        {
            REQUIRE(game.systems().audio.device().openOffline(RATE, 2));
        }
        ~Ear() = default;

        Ear(const Ear& other) = delete;
        Ear& operator=(const Ear& other) = delete;

        Ear(Ear && other) = delete;
        Ear& operator=(Ear && other) = delete;

    public:
        void hear() {
            std::vector<float> both(RATE / 60 * 2);
            m_game.systems().audio.device().render(both.data(), RATE / 60);
            double l = 0.0, r = 0.0;
            for (size_t i = 0; i < both.size(); i += 2) {
                l += double(both[i]) * both[i];
                r += double(both[i + 1]) * both[i + 1];
            }
            m_left  = static_cast<float>(std::sqrt(l));
            m_right = static_cast<float>(std::sqrt(r));
        }

        float left() const { return m_left; }
        float right() const { return m_right; }

    private:
        Game& m_game;
        float m_left  = 0.0f;
        float m_right = 0.0f;
};

void addTone(Game& game, const glm::vec3& at) {
    std::vector<int16_t> samples(Ear::RATE);
    for (size_t i = 0; i < samples.size(); ++i) {
        samples[i] = static_cast<int16_t>(12000.0f * std::sin(i * 0.03f));
    }
    AudioClipAsset clip;
    REQUIRE(Clip::make(Ear::RATE, 1, std::move(samples), clip) == "");
    const EntityId id = game.scene().createEntity();
    Transform pose;
    pose.position = at;
    game.scene().add(id, pose);
    AudioSource source;
    source.clip = game.resources().add(std::move(clip), "test:tone");
    source.loop = true;
    game.scene().add(id, source);
}

} // namespace

TEST("the lowest-slot active camera is the eye, and stays the eye until it goes") {
    Scene scene;
    ActiveCamera eye;
    CHECK(!eye.of(scene));
    const EntityId first  = addCamera(scene, false);
    const EntityId second = addCamera(scene, true);
    const EntityId third  = addCamera(scene, true);
    CHECK(eye.of(scene) == second);

    // The view does not jump to a camera in a lower slot. A new holder takes the lowest one.
    scene.get<Camera>(first).active = true;
    CHECK(eye.of(scene) == second);
    CHECK(ActiveCamera{}.of(scene) == first);

    scene.get<Camera>(second).active = false;
    CHECK(eye.of(scene) == first);
    scene.destroyEntity(first);
    CHECK(eye.of(scene) == third);
    scene.remove<Transform>(third);
    CHECK(!eye.of(scene));
}

TEST("with two cameras active, the frame, the ticks' aim, the ear and a behavior all go by the same one") {
    Game game;
    Scene& scene = game.scene();
    scene.environment().acoustics.enabled = false;
    // It faces the other way, so its right is the other camera's left.
    const EntityId behind = addCamera(scene, false, glm::angleAxis(glm::pi<float>(), glm::vec3(0, 1, 0)));
    const EntityId ahead  = addCamera(scene, true);
    addTone(game, {6.0f, 0.0f, 0.0f});
    addBehavior<CameraTests::CameraAsker>(scene, scene.createEntity());
    Witness& witness = game.engine().addSystem<Witness>(SystemStage::Editor);
    Ear ear(game);

    int lookedElsewhere = 0, aimedElsewhere = 0, heardElsewhere = 0, askedElsewhere = 0;
    game.run(30, [&](int frame) {
        ear.hear();
        // From here on both are active.
        if (frame == 5) scene.get<Camera>(behind).active = true;
        if (frame < 8) return;
        lookedElsewhere += witness.seen() != ahead;
        aimedElsewhere  += std::fabs(glm::dot(witness.aim(), glm::quat(1, 0, 0, 0))) < 0.999f;
        heardElsewhere  += !(ear.right() > 2.0f * ear.left());
        askedElsewhere  += CameraTests::CameraAsker::asked != ahead;
    });
    CHECK(lookedElsewhere == 0);
    CHECK(aimedElsewhere == 0);
    CHECK(heardElsewhere == 0);
    CHECK(askedElsewhere == 0);
}

TEST("a replaced world is seen through its own lowest-slot camera, not the slot the last one held") {
    Game game;
    Scene& scene = game.scene();
    addCamera(scene, false);
    const EntityId held = addCamera(scene, true);
    Witness& witness    = game.engine().addSystem<Witness>(SystemStage::Editor);

    EntityId afterSwap;
    game.run(6, [&](int frame) {
        if (frame == 1) CHECK(witness.seen() == held);
        if (frame != 3) return;
        // Built like the first world, so its second camera has the id of the last eye.
        Scene next;
        const EntityId lowest = addCamera(next, true, glm::angleAxis(1.0f, glm::vec3(0, 1, 0)));
        const EntityId again  = addCamera(next, true);
        CHECK(again == held);
        scene.swap(next);
        afterSwap = lowest;
    });
    CHECK(witness.seen() == afterSwap);
    CHECK(std::fabs(glm::dot(witness.aim(), glm::angleAxis(1.0f, glm::vec3(0, 1, 0)))) > 0.999f);
}

TEST("the frame is drawn at the player's field of view, from the frame they choose it, through a camera that takes it, and at its own through one that does not") {
    Game game;
    Scene& scene = game.scene();
    const EntityId eye = addCamera(scene, true);
    scene.get<Camera>(eye).takesPlayerFov = true;
    Witness& witness = game.engine().addSystem<Witness>(SystemStage::Editor);

    // The angle the frame is drawn at, from its projection.
    std::vector<float> drawn;
    game.run(3, [&](int frame) {
        drawn.push_back(2.0f * std::atan(1.0f / witness.projection()[1][1]));
        if (frame == 1) choose(game.engine().player(), [](PlayerSettings& chosen) { chosen.fieldOfView = glm::radians(90.0f); });
        if (frame == 2) scene.get<Camera>(eye).takesPlayerFov = false;
    });

    CHECK_NEAR(drawn[0], Camera{}.fovY, 1e-5f);
    CHECK_NEAR(drawn[1], glm::radians(90.0f), 1e-5f);
    CHECK_NEAR(drawn[2], Camera{}.fovY, 1e-5f);
}
