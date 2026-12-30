// The sounds of the weather: the rain and the wind in the open and indoors, and the thunder after its flash.

#include <chrono>
#include <cmath>
#include <functional>
#include <thread>
#include <vector>

#include <glm/glm.hpp>

#include "base/math/random.h"
#include "core/clock.h"
#include "core/frame/weather/weather_data.h"
#include "ecs/scene.h"
#include "ecs/settings/environment.h"
#include "io/asset/engine_assets.h"
#include "system/audio/audio_system.h"
#include "system/weather/weather_system.h"

#include "audio/ear.h"
#include "harness/bodies.h"
#include "harness/check.h"
#include "harness/game.h"
#include "harness/world.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;
namespace Physics = Vkm::Physics;

namespace {

constexpr int A_SECOND = 60;
constexpr int PATIENCE = 20 * A_SECOND;  ///< Frames of a millisecond at least in which the recordings are read.

struct Heard {
    float start = 0.0f;  ///< The level of the first tenth of a second.
    float level = 0.0f;  ///< That of a second later on.
    float edge  = 0.0f;  ///< The level of the steps from sample to sample, as a share of the level: less for a duller sound.
    float alike = 0.0f;  ///< How alike the two ears are: 1 for the same sound in both, 0 for two that have nothing in common.
};

float edgeOf(const std::vector<float>& samples) {
    std::vector<float> steps;
    for (size_t i = 1; i < samples.size(); ++i) steps.push_back(samples[i] - samples[i - 1]);
    return Ear::level(steps) / Ear::level(samples);
}

float alikeOf(const std::vector<float>& left, const std::vector<float>& right) {
    double both = 0.0;
    for (size_t i = 0; i < left.size(); ++i) both += double(left[i]) * right[i];
    return static_cast<float>(both / left.size()) / (Ear::level(left) * Ear::level(right));
}

// What is heard of the weather @p asked, once its recordings are there.
Heard hear(const WeatherSettings& asked, const std::function<void(Scene&)>& build = {}) {
    Game game;
    Scene& scene = game.scene();
    addEye(scene, {0.0f, 1.7f, 0.0f});
    if (build) build(scene);
    scene.environment().weather = asked;
    Ear ear(game);
    int heard = 0;  // In frames, from the first sound on.
    std::vector<float> start, left, right;
    const auto add = [](std::vector<float>& all, const std::vector<float>& frame) { all.insert(all.end(), frame.begin(), frame.end()); };
    game.runUntil(PATIENCE, [&](int) {
        ear.hear();
        if (heard == 0 && ear.leftLevel() == 0.0f) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
            return false;
        }
        ++heard;
        if (heard <= A_SECOND / 10) add(start, ear.left);
        if (heard > A_SECOND) {
            add(left, ear.left);
            add(right, ear.right);
        }
        return heard == 2 * A_SECOND;
    });
    return {Ear::level(start), Ear::level(left), edgeOf(left), alikeOf(left, right)};
}

// A closed room round the eye, six meters wide.
void addRoom(Scene& scene, float high) {
    const auto wall = [&](const glm::vec3& at, const glm::vec3& half) { addBody(scene, at, box(half), Physics::Motion::Static); };
    const float half = 0.5f * high;
    for (const float side : {-1.0f, 1.0f}) {
        wall({3.0f * side, half, 0.0f}, {0.1f, half + 0.1f, 3.1f});
        wall({0.0f, half, 3.0f * side}, {3.1f, half + 0.1f, 0.1f});
        wall({0.0f, half + (half + 0.1f) * side, 0.0f}, {3.1f, 0.1f, 3.1f});
    }
}

void addLowRoom(Scene& scene) { addRoom(scene, 3.0f); }
void addHighRoom(Scene& scene) { addRoom(scene, 30.0f); }

} // namespace

TEST("a downpour is louder than a drizzle and comes from all around, and indoors it is duller and drums on the roof, less on a high one") {
    WeatherSettings drizzle;
    drizzle.rain = 0.2f;
    WeatherSettings downpour;
    downpour.rain = 1.0f;
    const Heard weak   = hear(drizzle);
    const Heard strong = hear(downpour);
    const Heard room   = hear(downpour, addLowRoom);
    const Heard hall   = hear(downpour, addHighRoom);
    CHECK(weak.level > 1e-4f);
    CHECK(strong.level > 1.5f * weak.level);
    CHECK(strong.alike < 0.15f);
    CHECK(room.edge < 0.6f * strong.edge);
    CHECK(room.level > 0.5f * strong.level);
    CHECK(hall.level < 0.5f * room.level);
}

TEST("a hurricane is louder than a gale, and the wind swells before it is whole, and is duller and quieter indoors") {
    WeatherSettings gale;
    gale.windSpeed = 20.0f;
    gale.gusts     = 0.0f;

    WeatherSettings hurricane = gale;
    hurricane.windSpeed = 45.0f;
    const Heard weak   = hear(gale);
    const Heard strong = hear(hurricane);
    const Heard room   = hear(hurricane, addLowRoom);
    CHECK(weak.level > 1e-4f);
    CHECK(strong.level > 1.5f * weak.level);
    CHECK(strong.start < 0.5f * strong.level);
    CHECK(room.level < 0.6f * strong.level);
    CHECK(room.edge < 0.6f * strong.edge);
}

TEST("the thunder of a strike is heard once its sound has come, and not before") {
    Game game;
    Scene& scene = game.scene();
    addEye(scene);
    WeatherSettings& weather = scene.environment().weather;
    weather.rain          = 1.0f;
    weather.changeSeconds = 0.0f;
    Ear ear(game);

    bool read = false;  // The recordings.
    double arrives = 0.0;    // As the strike's place says; 0 before one.
    double heard   = 0.0;
    float before = 0.0f;  // The loudest frame while it was on its way.
    game.runUntil(PATIENCE + 120 * A_SECOND, [&](int) {
        ear.hear();
        const float level = std::max(ear.leftLevel(), ear.rightLevel());
        if (!read) {
            read = level > 0.0f;
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
            if (!read) return false;
            weather.rain      = 0.0f;
            weather.lightning = 1.0f;
            return false;
        }
        const double now = game.clock().simTime();
        const Lightning& lightning = scene.state<WeatherData>().lightning;
        if (arrives == 0.0 && lightning.glow > 0.0f && level == 0.0f) {
            const float height = lightning.strike.falls ? 0.1f * Clouds::FOOT : Clouds::FOOT;
            const float away   = glm::length(glm::vec3(lightning.strike.from({0.0, 0.0}), height));
            arrives           = lightning.strike.start + static_cast<double>(away / Lightning::SOUND);
            weather.lightning = 0.0f;  // No other after it.
        } else if (arrives > 0.0 && now < arrives) {
            before = std::max(before, level);
        } else if (arrives > 0.0 && level > 1e-4f) {
            heard = now;
        }
        return heard > 0.0;
    });
    REQUIRE(arrives > 0.0);
    CHECK(before == 0.0f);
    // It swells from the first sample of its recording.
    CHECK(heard >= arrives);
    CHECK(heard < arrives + 0.3);
}

TEST("a thunder is the quieter the farther off its bolt is, and two after each other are not the same") {
    World world;
    addEye(world.scene);
    AudioSystem audio;
    audio.setSilent();
    Ear ear(audio.device());
    audio.init(world);
    WeatherData& weather = world.scene.state<WeatherData>();
    weather.lightning.often = 1.0f;

    const auto levelNow = [&] {
        audio.update(world);
        ear.hear();
        return ear.rightLevel();
    };
    // The first second of the thunder of a bolt on the right, whose sound has just come.
    const auto hearBolt = [&](double away) {
        Math::Random::rng().seed(1);  // Each at the same pitch.
        Lightning::Strike& bolt = weather.lightning.strike;
        bolt = {bolt.stretch + 1, weather.seconds, {away, 0.0}, true};
        weather.seconds += 10.0;
        WAIT_FOR(levelNow() > 0.0f);
        std::vector<float> samples = ear.right;
        while (samples.size() < RATE) {
            levelNow();
            samples.insert(samples.end(), ear.right.begin(), ear.right.end());
        }
        audio.stopEverything();
        WAIT_FOR(levelNow() == 0.0f);
        return samples;
    };
    // One of each recording.
    const auto hearAll = [&](double away) {
        std::vector<std::vector<float>> claps;
        for (size_t i = 0; i < EngineSounds::THUNDER_NEAR.size(); ++i) claps.push_back(hearBolt(away));
        return claps;
    };

    const std::vector<std::vector<float>> close   = hearAll(700.0);
    const std::vector<std::vector<float>> distant = hearAll(1600.0);
    CHECK(close[0] != close[1]);
    for (size_t i = 0; i < close.size(); ++i) CHECK(Ear::level(distant[i]) < 0.8f * Ear::level(close[i]));
    audio.shutdown(world);
}

TEST("the weather is heard on while the world waits for a mesh, and falls silent as the scene turns it down and as the host stops the world") {
    World world;
    addEye(world.scene);
    world.scene.environment().weather.rain = 1.0f;
    WeatherSystem weather;
    AudioSystem audio;
    audio.setSilent();
    Ear ear(audio.device());
    audio.init(world);
    const auto hearFrame = [&] {
        world.clock.beginFrame();
        weather.update(world);
        audio.update(world);
        ear.hear();
        return ear.leftLevel();
    };
    // Past the fades of what changed.
    const auto heardNow = [&] {
        float level = 0.0f;
        for (int frame = 0; frame < A_SECOND; ++frame) level = hearFrame();
        return level;
    };

    for (int frame = 0; frame < PATIENCE && hearFrame() == 0.0f; ++frame) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    CHECK(heardNow() > 1e-3f);
    world.clock.setWorldWaiting(true);
    CHECK(heardNow() > 1e-3f);
    world.clock.setWorldWaiting(false);

    float& loudness = world.scene.environment().acoustics.weather;
    loudness = 0.0f;
    CHECK(heardNow() == 0.0f);
    loudness = 1.0f;
    CHECK(heardNow() > 1e-3f);
    world.clock.setPaused(true);
    CHECK(heardNow() == 0.0f);
    audio.shutdown(world);
}
