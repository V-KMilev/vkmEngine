#pragma once

#include <cstdint>

#include "core/frame/arrival/arrival_stages.h"
#include "core/frame/arrival/loading_frame.h"
#include "core/frame/arrival/scene_change.h"
#include "core/frame/asset_uploads.h"
#include "core/host_chrome.h"
#include "resource/asset/mesh_asset.h"

#include "harness/world.h"

namespace Vkm::Test {

/// A world behind a loading screen, with a renderer there to bring it up: its arrival then waits for the renderer's stages, which a test closes by hand.
struct DrawnWorld : World {
    /**
     * @brief Holds nothing.
     *
     * The session asks only that a renderer is there (FrameContext::uploads).
     */
    class Renderer : public Engine::AssetUploads {
        public:
            bool isUploaded(const Engine::Handle<Engine::TextureAsset>&, uint64_t) const override { return false; }
            bool isUploaded(const Engine::Handle<Engine::MeshAsset>&, uint64_t) const override { return false; }
    };

    Engine::LoadingFrame screen;
    Renderer             renderer;

    DrawnWorld() {
        loading         = &screen;
        uploads         = &renderer;
        chrome.viewport = {0, 0, 1920, 1080};
    }

    /// Close the renderer's stages before @p stage, as a renderer that did what they took and has @p left of that one to do.
    void bringTo(Engine::ArrivalStages::Stage stage, uint32_t left = 0) {
        using Stage = Engine::ArrivalStages::Stage;
        const auto open = [](Stage) { return uint64_t{0}; };
        const auto owed = [&](Stage at, uint64_t) { return at == stage ? left : 0u; };
        sceneChange.arriving()->advance(Stage::Uploads, left > 0 ? Stage::Over : stage, open, owed);
    }
};

} // namespace Vkm::Test
