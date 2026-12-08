#pragma once

#include <cstdint>

namespace Vkm::Engine {
class AudioSystem;
class BehaviorSystem;
class Engine;
class RenderSystem;
}

namespace Vkm::App {

/**
 * @brief The systems that a host may still set up after setupEngineApp().
 */
struct AppSystems {
    Engine::AudioSystem&    audio;
    Engine::BehaviorSystem& behaviors;
    Engine::RenderSystem&   render;
};

/// Whether a host shows frames.
enum class Shows : uint8_t {
    Nothing,  ///< It has no window, splash, loading screen or audio device.
    Frames,   ///< It opens a window before its first frame (openWindow() in host_window.h).
};

/**
 * @brief Add the engine's standard systems to @p engine.
 *
 * The host adds its own after them.
 *
 * @param engine The engine that gets the systems.
 * @param shows  Whether the host shows frames.
 * @return The systems that a host may still set up.
 */
AppSystems setupEngineApp(Engine::Engine& engine, Shows shows);

} // namespace Vkm::App
