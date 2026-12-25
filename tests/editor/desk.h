#pragma once

// The editor without a window: what EditorSystem holds and gives its panels (EditorContext).

#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <glm/glm.hpp>

#include "ecs/scene.h"
#include "resource/resource_manager.h"
#include "system/render/editor_render_hooks.h"
#include "system/script/module/script_module.h"

#include "actions/asset_users.h"
#include "chrome/dialog/unsaved_changes_dialog.h"
#include "editor_state.h"
#include "preview/preview_cache.h"
#include "session/play_session.h"
#include "session/scene_session.h"
#include "ui/editor_context.h"
#include "view/camera_controller_system.h"

#include "harness/game.h"
#include "harness/world.h"

namespace Vkm::Engine {
class AudioSystem;
class BehaviorSystem;
class RenderSystem;
}

namespace Vkm::Test {

/**
 * @brief The editor's half of a render backend, which draws nothing.
 */
class NoPreviews : public Engine::EditorRenderHooks {
    public:
        NoPreviews() = default;
        ~NoPreviews() override = default;

        NoPreviews(const NoPreviews& other) = delete;
        NoPreviews& operator=(const NoPreviews& other) = delete;

        NoPreviews(NoPreviews && other) = delete;
        NoPreviews& operator=(NoPreviews && other) = delete;

    public:
        Engine::GpuTextureId renderPreview(
            const Engine::PreviewRequest&,
            const Engine::ResourceManager&
        ) override { return 0; }
        Engine::GpuTextureId uploadPicture(
            uint64_t,
            uint32_t,
            const std::vector<uint8_t>&
        ) override { return 0; }
        Engine::GpuTextureId renderTexturePicture(
            const Engine::TexturePictureRequest&,
            const Engine::ResourceManager&
        ) override { return 0; }
        bool readPicture(uint64_t) override { return false; }
        bool collectPicture(Engine::PictureRead&) override { return false; }
        uint64_t previewLook(bool) const override { return 0; }
        Engine::GpuTextureId previewTexture(uint64_t) const override { return 0; }
        void releasePreview(uint64_t) override {}
        void releaseAllPreviews() override {}
        Engine::GpuTimer* pictureTimer() override { return nullptr; }
        Engine::BakedLightSize bakedLight() const override { return {}; }
        Engine::GpuTextureId chromeImage(const std::string&) override { return 0; }
        Engine::UploadedImage engineImage(const Engine::EngineImage&) override { return {}; }
        std::function<uint32_t()> lookAtShaders() override { return [] { return 0u; }; }
        void initImGui(Platform::Window&) override {}
        void beginImGuiFrame() override {}
        void renderImGui(ImDrawData*) override {}
        void shutdownImGui() override {}
};

/**
 * @brief The editor's state and services over a frame, as EditorSystem builds them, with the cook installed and the session kept offline, as the editor's host does.
 */
struct Desk {
    Desk(
        Engine::FrameContext& frame,
        Engine::CameraControllerSystem& view,
        Engine::RenderSystem& render,
        Engine::AudioSystem& audio,
        Engine::BehaviorSystem& behaviors
    );

    Engine::EditorState   state;
    NoPreviews            hooks;
    Engine::PreviewCache  previews{hooks};
    Engine::AssetUsers    assetUsers;
    Engine::PlaySession   play;
    Engine::SceneSession  session;
    Engine::EditorContext ec;

    Engine::UnsavedChangesDialog unsaved;

    Engine::Scene&           scene()     { return ec.frame.scene; }
    Engine::ResourceManager& resources() { return ec.frame.resources; }

    /// Press Play, then Pause, so the session ticks only when the test steps it.
    void startPlay();

    /// Press Stop, as the playbar does.
    void stop() { play.stop(ec.frame, state); }

    /// Open @p path as File > Open does, and run the end of the frame, where the world is built and swapped in.
    void open(const std::string& path);

    /// Run every job of the project's cook, and each one that a job queues as it lands, and take their results as a frame does.
    void runCook();

    /// Whether a toast that still shows says @p words.
    bool said(const std::string& words) const;

    /// What the toasts that still show say, oldest first.
    std::vector<std::string> sayings() const;

    /**
     * @brief Draw the scene's dialogs.
     *
     * Call it inside an ImGui frame (Pointer::frame).
     */
    void drawDialogs();

    /// The scene's text, as its file would hold it.
    std::string sceneText();
};

/**
 * @brief Find the difference between two scene documents, as a JSON patch from @p from to @p to.
 *
 * A root entity with a Hierarchy equals one without, because an undone reparent leaves the old parent with one.
 *
 * @return Empty when they hold the same scene.
 */
std::string changes(const std::string& from, const std::string& to);

/**
 * @brief Whether @p file holds exactly @p bytes.
 *
 * A failed check does not print the whole file.
 */
bool holds(const std::filesystem::path& file, const std::string& bytes);

/// The id of every live entity in @p scene, in slot order.
std::vector<Engine::EntityId> entityIds(const Engine::Scene& scene);

/**
 * @brief The editor over a World of its own, where nothing runs except what the test calls.
 *
 * It holds the systems that the desk only refers to through pointers, so a test that includes this header does not compile their headers.
 */
struct Bench {
    Bench();
    ~Bench();

    World                                   frame;
    Engine::CameraControllerSystem          view;
    std::unique_ptr<Engine::RenderSystem>   render;     ///< Never null.
    std::unique_ptr<Engine::AudioSystem>    audio;      ///< Never null.
    std::unique_ptr<Engine::BehaviorSystem> behaviors;  ///< Never null.
    Desk                                    desk;
};

/**
 * @brief The editor over a Game that runs: the view in the Input stage, and the rest in the Editor stage.
 *
 * The desk is built as the engine starts, so use it from Game::run's callback.
 */
class EditorHost : public Engine::System {
    public:
        EditorHost(Game& game, Engine::CameraControllerSystem& view)
            : m_game(game)
            , m_view(view)
        {}
        ~EditorHost() override = default;

        EditorHost(const EditorHost& other) = delete;
        EditorHost& operator=(const EditorHost& other) = delete;

        EditorHost(EditorHost && other) = delete;
        EditorHost& operator=(EditorHost && other) = delete;

    public:
        /// Register the editor with @p game, before the game runs.
        static EditorHost& on(Game& game);

        void init(Engine::FrameContext& ctx) override;

        /// Keep the crash copy, and carry out a world change or a Stop that was asked for.
        void update(Engine::FrameContext& ctx) override;

        Desk& desk() { return *m_desk; }

    private:
        Game&                           m_game;
        Engine::CameraControllerSystem& m_view;
        Engine::ScriptModule            m_module;  ///< Never loads a module, so a world change that would reload code finds none.
        std::optional<Desk>             m_desk;
};

/**
 * @brief ImGui without a window or a renderer, whose viewport is the whole 1280 by 720 display.
 *
 * Set EditorContext::viewportPos and viewportSize to it. A picker or a dialog gives its first field the keyboard in the frame after it appears, so draw two frames before activating an item in one (ImGui::ActivateItemByID).
 */
class Pointer {
    public:
        Pointer();
        ~Pointer();

        Pointer(const Pointer& other) = delete;
        Pointer& operator=(const Pointer& other) = delete;

        Pointer(Pointer && other) = delete;
        Pointer& operator=(Pointer && other) = delete;

    public:
        static constexpr float WIDTH  = 1280.0f;
        static constexpr float HEIGHT = 720.0f;

        /// Move the pointer to @p at for the next frame, in pixels from the display's top left.
        void moveTo(const glm::vec2& at) { ImGui::GetIO().AddMousePosEvent(at.x, at.y); }

        /// Press or release the left button for the next frame.
        void button(bool down) { ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, down); }

        /// Press or release @p key for the next frame.
        void key(ImGuiKey key, bool down) { ImGui::GetIO().AddKeyEvent(key, down); }

        /**
         * @brief Run one ImGui frame, with @p draw inside a window that covers the whole display.
         *
         * @param draw What the editor draws and reads this frame.
         */
        void frame(const std::function<void()>& draw);

        /// Put @p ec's viewport over the whole display, and give the pointer to the scene.
        static void aimAt(Engine::EditorContext& ec);
};

} // namespace Vkm::Test
