#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "core/frame/arrival/render_readiness.h"
#include "core/frame/asset_uploads.h"
#include "core/frame/present_timer.h"

namespace Vkm::Platform {
class Window;
} // namespace Vkm::Platform

namespace Vkm::Engine {

struct RenderView;
class ResourceManager;
class EditorRenderHooks;

/**
 * @brief Human-readable backend identity, for a status display.
 */
struct BackendInfo {
    std::string api;     ///< The graphics API and its version.
    std::string device;  ///< The GPU, as its driver names it.
};

/// A frame read back from the GPU: 8-bit RGB, top row first, rows packed tight.
struct FramePixels {
    uint32_t             width  = 0;
    uint32_t             height = 0;
    std::vector<uint8_t> rgb;         ///< width * height * 3 bytes.
};

/**
 * @brief The frame's seam between the engine and the graphics API.
 *
 * The backend gets one RenderView a frame and owns all GPU state; the window owns the API context and Engine::run presents. It also answers which assets it holds (AssetUploads), and times the frames as they are drawn and presented (PresentTimer).
 */
class RenderBackend : public AssetUploads, public PresentTimer {
    public:
        RenderBackend() = default;
        ~RenderBackend() override = default;

        RenderBackend(const RenderBackend& other) = delete;
        RenderBackend& operator=(const RenderBackend& other) = delete;

        RenderBackend(RenderBackend && other) = delete;
        RenderBackend& operator=(RenderBackend && other) = delete;

    public:
        /**
         * @brief Brings the backend up against the window, whose API context is current.
         *
         * @param window The window whose context the backend draws into; null where the host shows nothing.
         * @return True when the backend can draw.
         */
        virtual bool init(Platform::Window* window) = 0;

        /**
         * @brief Draws one frame into the window's back buffer, for the engine loop to present.
         *
         * A backend sees a resize by comparing the view's viewport and surface size with its own.
         *
         * @param view      What to draw. Not read after this returns, as it is rewritten for the next frame.
         * @param resources Resolves the view's handles; only changed data is uploaded.
         */
        virtual void render(const RenderView& view, const ResourceManager& resources) = 0;

        /**
         * @brief Starts reading back the frame render() last drew, UI included, without waiting for the GPU; collectFrame hands it over.
         *
         * Called right after render() in the same frame, so a backend that presents in render() reads first. Leaves no API state behind.
         *
         * @param view The view render() was handed; its viewport is the rect read.
         * @return False, reading nothing, when the viewport is empty.
         */
        virtual bool readFrame(const RenderView& view) = 0;

        /**
         * @brief Hands over the oldest frame readFrame started, once the GPU has written it.
         *
         * @param frame Replaced with it.
         * @param wait  Waits for it instead of returning false, as a closing host does.
         * @return False when no read is waiting, or, without @p wait, the oldest has not landed.
         */
        virtual bool collectFrame(FramePixels& frame, bool wait) = 0;

        /**
         * @brief The highest anisotropic filtering degree the driver reports.
         *
         * A setting offers nothing above it.
         *
         * @return Maximum degree; 1 means none.
         */
        virtual uint32_t maxAnisotropy() const = 0;

        /**
         * @brief The backend's authoring-only hooks, or null when it offers none.
         *
         * @return Hooks the editor may use, or null.
         */
        virtual EditorRenderHooks* editorHooks() = 0;

        /**
         * @brief How far the startup programs, the world drawn behind the loading screen, and the bakes under way have come.
         *
         * @return After the last render(); ready when nothing is owed.
         */
        virtual RenderReadiness readiness() const = 0;

        /**
         * @brief How long the GPU took for the newest frame it has answered, from its first command to its last before the present.
         *
         * @return Seconds, of a frame some renders old, as the GPU answers without a wait. None until one is answered, and where the backend times nothing.
         */
        virtual std::optional<double> gpuSeconds() const = 0;

        /**
         * @brief How long the newest frame that is known to be shown took, from when it began, as its input was read, to when its present took effect.
         *
         * Every wait is in it: for the GPU, for the frames before it and, with vsync, for the display's refresh. The desktop's own work on a window's picture, the display's scan and its response come after it.
         *
         * @return Seconds. None until a frame is shown, and where the backend cannot tell when.
         */
        virtual std::optional<double> latency() const = 0;

    public:
        BackendInfo info() const { return m_info; }

    protected:
        /// Sets what info() reports, once init() knows the API and the device.
        void setInfo(BackendInfo info) { m_info = std::move(info); }

    private:
        BackendInfo m_info;
};

} // namespace Vkm::Engine
