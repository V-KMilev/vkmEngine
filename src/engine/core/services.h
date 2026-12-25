#pragma once

#include <memory>

#include "base/container/type_values.h"
#include "base/event/event_bus.h"
#include "core/clock.h"
#include "core/cursor_asks.h"
#include "core/frame/arrival/render_readiness.h"
#include "core/frame/arrival/scene_change.h"
#include "core/frame/frame_times.h"
#include "core/frame_work.h"
#include "core/graphics.h"
#include "core/host_chrome.h"
#include "core/input_map.h"
#include "core/player_settings.h"
#include "debug/error/engine_error_log.h"
#include "ecs/component/render/camera.h"
#include "ecs/scene.h"
#include "io/project/project.h"
#include "net/net_session.h"
#include "resource/resource_manager.h"
#include "vkm_platform/input/input_state.h"
#include "vkm_platform/time/frame_pacer.h"
#include "vkm_platform/window/window.h"

namespace Vkm::Engine {

/**
 * @brief The session's services, each once: what a FrameContext refers to.
 *
 * The Engine holds them, and so does a test that runs a system alone.
 */
struct Services {
    EventBus                          events;          ///< First, so it outlives the scene: a behavior the scene destroys unsubscribes from it, even on a throw.
    Scene                             scene;
    ResourceManager                   resources;
    Clock                             clock;
    FrameWork                         work;            ///< Work ahead of need, under one budget a frame.
    std::unique_ptr<Platform::Window> window;          ///< Null for a host that shows nothing.
    Platform::InputState              device;          ///< The devices' state this frame: the window's poll, or a test's feed.
    float                             refresh = 0.0f;  ///< The display's refresh interval, in seconds; 0 with no window, or a display that names none.
    Platform::FramePacer              pacer;           ///< Holds the frames to a rate: the window's cap, or the pace that a host without a window sets.
    CursorAsks                        cursor;
    bool                              ending = false;  ///< The session ends after this frame.
    InputMap                          input;
    NetSession                        net;
    HostChrome                        chrome;
    Graphics                          graphics;
    PlayerStore                       player;
    ActiveCamera                      camera;          ///< The camera the frame looks through, and the eye the commands steer by.
    RenderReadiness                   readiness;       ///< Written by one frame, read by the next.
    FrameTimes                        times;           ///< Written by one frame, read by the next.
    SceneChange                       sceneChange;
    TypeValues                        carried;         ///< What the game carries from world to world (BehaviorBase::carried). Emptied when the session ends.
    Project                           project;         ///< The game the session plays, as its host opened it.
    EngineErrorLog                    errors;          ///< The recoverable errors the session shows, collected once a frame.
};

} // namespace Vkm::Engine
