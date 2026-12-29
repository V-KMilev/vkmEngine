#pragma once

// The ear of a test: the mix, pulled frame by frame without an audio device.

#include <cmath>
#include <cstdint>
#include <vector>

#include <glm/glm.hpp>

#include "ecs/component/render/camera.h"
#include "ecs/component/scene/transform.h"
#include "ecs/scene.h"
#include "system/audio/audio_system.h"

#include "harness/check.h"
#include "harness/game.h"

namespace Vkm::Test {

inline constexpr uint32_t RATE      = 48000;
inline constexpr uint32_t PER_FRAME = RATE / 60;

struct Ear {
    std::vector<float> left, right;  // The last frame's.

    explicit Ear(Audio::Device& device) : m_device(device) {
        REQUIRE(device.openOffline(RATE, 2));
    }
    explicit Ear(Game& game) : Ear(game.systems().audio.device()) {}

    void hear() {
        std::vector<float> both(PER_FRAME * 2);
        m_device.render(both.data(), PER_FRAME);
        left.resize(PER_FRAME);
        right.resize(PER_FRAME);
        for (uint32_t i = 0; i < PER_FRAME; ++i) {
            left[i]  = both[2 * i];
            right[i] = both[2 * i + 1];
        }
    }

    static float level(const std::vector<float>& channel) {
        double sum = 0.0;
        for (const float s : channel) sum += double(s) * s;
        return channel.empty() ? 0.0f : static_cast<float>(std::sqrt(sum / channel.size()));
    }
    float leftLevel() const  { return level(left); }
    float rightLevel() const { return level(right); }

    private:
        Audio::Device& m_device;
};

/// An eye, which hears where no listener does.
inline Engine::EntityId addEye(Engine::Scene& scene, const glm::vec3& at = glm::vec3(0.0f)) {
    const Engine::EntityId eye = scene.createEntity();
    Engine::Transform pose;
    pose.position = at;
    scene.add(eye, pose);
    scene.add(eye, Engine::Camera{});
    return eye;
}

} // namespace Vkm::Test
