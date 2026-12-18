#pragma once

#include <memory>

namespace Vkm::Platform {
class Window;
class InputState;
class FramePacer;
} // namespace Vkm::Platform

namespace Vkm::Engine {

class Clock;
struct CursorAsks;
struct HostChrome;

class Scene;
class ResourceManager;
class EventBus;
class InputMap;
class NetSession;
class PoseBuffer;
class Graphics;
class Sound;
class ActiveCamera;
struct HostView;
struct Visibility;
struct UIDrawData;
struct SplashFrame;
struct LoadingFrame;
struct LiveParticles;
struct TerrainFrame;
class HiddenSet;
struct RenderReadiness;
class SceneChange;
class DebugDraw;
class AssetUploads;
class EngineErrorLog;
struct Project;
struct Services;
class FrameWork;

/**
 * @brief What the frame's stages publish for the stages after them, each null until its producer has run this frame.
 *
 * A null `hostView` means render through the scene's active camera.
 */
struct FrameProducts {
    const HostView*      hostView   = nullptr;  ///< From CameraControllerSystem.
    const Visibility*    visibility = nullptr;  ///< From VisibilitySystem.
    const PoseBuffer*    poses      = nullptr;  ///< From SkeletalAnimationSystem.
    const UIDrawData*    ui         = nullptr;  ///< From UISystem.
    const SplashFrame*   splash     = nullptr;  ///< From SplashSystem.
    const LoadingFrame*  loading    = nullptr;  ///< From LoadingSystem.
    const UIDrawData*    cover      = nullptr;  ///< From LoadingSystem: the line under the loading bar.
    const LiveParticles* particles  = nullptr;  ///< From ParticleSystem.
    const TerrainFrame*  terrain    = nullptr;  ///< From TerrainSystem.
    const HiddenSet*     hidden     = nullptr;  ///< From HierarchySystem: what is kept out of sight and hearing.
};

/**
 * @brief The state every system is passed for the session: the Engine's services and this frame's products.
 *
 * The products are cleared as every frame begins, so one not published this frame reads null. `debug` and `uploads` are services a host may lack, not products.
 */
struct FrameContext : FrameProducts {
    /// Binds the session's @p services; the products start null.
    explicit FrameContext(Services& services);

    Scene&           scene;
    ResourceManager& resources;

    Clock&                             clock;
    FrameWork&                         work;         ///< Work done ahead of need, in lanes.
    EventBus&                          events;
    std::unique_ptr<Platform::Window>& window;       ///< Null with no window.
    Platform::InputState&              device;       ///< The devices' state this frame.
    float&                             refresh;      ///< The display's refresh interval, in seconds; 0 with no window, or a display that names none.
    Platform::FramePacer&              pacer;
    CursorAsks&                        cursor;
    bool&                              ending;       ///< Set to end the session after this frame.
    InputMap&                          input;
    NetSession&                        net;
    HostChrome&                        chrome;
    Graphics&                          graphics;     ///< Render settings: the project's, as the game changed them.
    Sound&                             sound;        ///< The player's volumes.
    ActiveCamera&                      camera;       ///< The camera the frame looks through.
    RenderReadiness&                   readiness;    ///< How far the backend's bakes are. RenderSystem writes it after drawing, so an earlier stage reads the last frame's.
    SceneChange&                       sceneChange;  ///< The world asked for next, moved to at the frame's end.
    Project&                           project;      ///< The game's project.json as read when the session opened; in the editor, as edited.
    EngineErrorLog&                    errors;       ///< The recoverable errors the session shows.

    DebugDraw*          debug   = nullptr;  ///< The host's world drawing, which outlives the frame; a system and the threads its parallelFor forks may draw into it. Null when the host shows no frames, and with VKM_SHIPPING.
    const AssetUploads* uploads = nullptr;  ///< Which assets the backend has uploaded, as the last frame left it. Null where nothing draws, so nothing waits.

    /// Framebuffer pixels per window coordinate, the pointer's unit (Platform::Window::framebufferScale); 1 with no window.
    float framebufferScale() const;

    /// Sets every product to null, as the frame begins.
    void clearProducts() { static_cast<FrameProducts&>(*this) = FrameProducts{}; }
};

} // namespace Vkm::Engine
