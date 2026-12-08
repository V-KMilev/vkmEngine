#pragma once

#include <cstddef>
#include <cstdint>

namespace Vkm::Engine {

/**
 * @brief Where a world asked of SceneChange is on its way in, as a person is told it: ArrivalStages in fewer steps.
 *
 * Data, so every host says it in its own way.
 */
struct Arrival {
    enum class Stage : uint8_t {
        Expected,  ///< Asked for: its file is read, then its world built over frames.
        Programs,  ///< In place: the renderer's startup programs compile.
        Assets,    ///< In place: its assets decode, are made or go up to the GPU.
        Lighting,  ///< In place: the renderer draws it whole behind the cover and bakes its first light.
        Ready,     ///< Waits on nothing: no world is on its way in.
    };

    Stage    stage    = Stage::Ready;
    float    progress = 1.0f;  ///< 0..1, never back while one world arrives.
    uint32_t done     = 0;     ///< Done of this stage.
    uint32_t total    = 0;     ///< Seen of this stage so far; 0 where it counts nothing. Neither goes back within the stage.

    /// Whether a world is on its way in: asked for, or in place and not ready.
    bool waiting() const { return stage != Stage::Ready; }
};

/**
 * @brief What the loading screen shows this frame, or nothing: the arrival, faded in and out by LoadingSystem.
 */
struct LoadingFrame : Arrival {
    float opacity = 0.0f;  ///< 0..1; 0 shows nothing.
    float content = 1.0f;  ///< 0..1: how far the screen's content has come in after a splash.

    bool isShowing() const { return opacity > 0.0f; }

    /// Whether it hides the whole frame (SceneChange::covered).
    bool covers() const { return opacity >= 1.0f; }
};

/// The words @p stage is said in, as "Compiling shaders".
const char* stageWords(Arrival::Stage stage);

/**
 * @brief The screen's one line: the words of the stage the world is at, and its count, as "Compiling shaders 34 / 80".
 *
 * @param arrival What it says.
 * @param line  Written, cut short at @p size.
 * @param size  The bytes @p line holds.
 */
void statusLine(const Arrival& arrival, char* line, size_t size);

} // namespace Vkm::Engine
