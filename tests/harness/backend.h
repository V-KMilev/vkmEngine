#pragma once

// A backend that draws nothing, for a test that watches what the engine hands one.

#include <chrono>
#include <cstdint>
#include <optional>

#include "system/render/render_backend.h"

namespace Vkm::Test {

/**
 * @brief Draws nothing, reads no frame and has every asset up.
 *
 * A test overrides only what it watches.
 */
class BlankBackend : public Engine::RenderBackend {
    public:
        BlankBackend() = default;
        ~BlankBackend() override = default;

        BlankBackend(const BlankBackend& other) = delete;
        BlankBackend& operator=(const BlankBackend& other) = delete;

        BlankBackend(BlankBackend && other) = delete;
        BlankBackend& operator=(BlankBackend && other) = delete;

    public:
        bool init(Platform::Window*) override { return true; }
        void render(const Engine::RenderView&, const Engine::ResourceManager&) override {}
        bool readFrame(const Engine::RenderView&) override { return false; }
        bool collectFrame(Engine::FramePixels&, bool) override { return false; }
        uint32_t maxAnisotropy() const override { return 1; }
        bool isUploaded(const Engine::Handle<Engine::TextureAsset>&, uint64_t) const override { return true; }
        bool isUploaded(const Engine::Handle<Engine::MeshAsset>&, uint64_t) const override { return true; }
        Engine::EditorRenderHooks* editorHooks() override { return nullptr; }
        Engine::RenderReadiness readiness() const override { return {}; }
        std::optional<double> gpuSeconds() const override { return std::nullopt; }
        std::optional<double> latency() const override { return std::nullopt; }
        void drawn() override {}
        void presented(std::chrono::steady_clock::time_point, bool, double) override {}
};

} // namespace Vkm::Test
