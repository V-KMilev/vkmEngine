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

/// What a host shows of its world.
enum class Shows : uint8_t {
    Nothing,    ///< No picture and no sound, as a server. It has none of the systems whose work only a picture shows, makes no particle, and keeps no texture's texels and no sound's samples.
    Offscreen,  ///< Its frames are made and stay off the screen, as in the tests. It has no window, splash, loading screen or audio device.
    Frames,     ///< It opens a window before its first frame (openWindow() in host_window.h).
};

/**
 * @brief Add the engine's standard systems to @p engine.
 *
 * The host adds its own after them.
 *
 * @param engine The engine that gets the systems.
 * @param shows  What the host shows, by which it gets its systems.
 * @return The systems that a host may still set up.
 */
AppSystems setupEngineApp(Engine::Engine& engine, Shows shows);

} // namespace Vkm::App
