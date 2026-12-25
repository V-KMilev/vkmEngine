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
class PlayerStore;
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
struct FrameTimes;
class SceneChange;
class TypeValues;
class DebugDraw;
class AssetUploads;
class PresentTimer;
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
    const UIDrawData*    cover      = nullptr;  ///< From LoadingSystem: the loading screen's steps and words.
    const LiveParticles* particles  = nullptr;  ///< From ParticleSystem.
    const TerrainFrame*  terrain    = nullptr;  ///< From TerrainSystem.
    const HiddenSet*     hidden     = nullptr;  ///< From HierarchySystem: what is kept out of sight and hearing.
};

/**
 * @brief The state every system is passed for the session: the Engine's services and this frame's products.
 *
 * The products are cleared as every frame begins, so one not published this frame reads null. `debug`, `uploads` and `presents` are services a host may lack, not products.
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
    Graphics&                          graphics;     ///< The render settings: the project's, as the game changed them. The player's go over them (Graphics::drawnWith).
    PlayerStore&                       player;       ///< What the player chose on a settings screen, and the file it is kept in.
    ActiveCamera&                      camera;       ///< The camera the frame looks through.
    RenderReadiness&                   readiness;    ///< How far the backend's bakes are. RenderSystem writes it after drawing, so an earlier stage reads the last frame's.
    FrameTimes&                        times;        ///< What the last frame spent before present and waited in it, the GPU's time for an earlier frame, and the latency of the newest one shown. Engine::present and RenderSystem write it.
    SceneChange&                       sceneChange;  ///< The world asked for next, moved to at the frame's end.
    TypeValues&                        carried;      ///< What the game carries from world to world, until the session ends (BehaviorBase::carried).
    Project&                           project;      ///< The game's project.json as read when the session opened; in the editor, as edited.
    EngineErrorLog&                    errors;       ///< The recoverable errors the session shows.

    DebugDraw*          debug    = nullptr;  ///< The host's world drawing, which outlives the frame; a system and the threads its parallelFor forks may draw into it. Null when the host shows no frames, and with VKM_SHIPPING.
    const AssetUploads* uploads  = nullptr;  ///< Which assets the backend has uploaded, as the last frame left it. Null where nothing draws, so nothing waits.
    PresentTimer*       presents = nullptr;  ///< Times each frame as Engine::present tells it. Null where nothing draws.

    /// Framebuffer pixels per window coordinate, the pointer's unit (Platform::Window::framebufferScale); 1 with no window.
    float framebufferScale() const;

    /// Sets every product to null, as the frame begins.
    void clearProducts() { static_cast<FrameProducts&>(*this) = FrameProducts{}; }
};

} // namespace Vkm::Engine
