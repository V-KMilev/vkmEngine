#pragma once

#include "core/frame/scene_change.h"
#include "core/frame_context.h"
#include "input/input_ownership.h"

namespace Vkm::Engine {

struct EditorState;
class AudioSystem;
class CameraControllerSystem;
class EditorRenderHooks;
class PlaySession;
class SceneSession;

/**
 * @brief Whether a world is opening: it was asked for and is not in place yet, or it is in place behind a loading screen that the view shows.
 *
 * @param frame          The frame, after its world changes are made.
 * @param viewShowsCover Whether the loading screen shows in the view, with the panels around it.
 */
inline bool worldOpens(const FrameContext& frame, bool viewShowsCover) {
    return frame.sceneChange.replacing() || (viewShowsCover && frame.sceneChange.covered());
}

/**
 * @brief What the editor's core needs for one frame, as non-owning references.
 */
struct EditorCoreContext {
    FrameContext& frame;
    EditorState&  state;

    CameraControllerSystem& cameraController;
    EditorRenderHooks&      hooks;        ///< The backend's editor half.
    AudioSystem&            audioSystem;  ///< The mixer, for auditions.

    SceneSession& session;  ///< The world on screen and its file.
    PlaySession&  play;

    InputOwnership input{};  ///< Who has the pointer and the keyboard this frame.

    bool opening = false;  ///< Whether a world is opening (worldOpens). Nothing may act on the world meanwhile.

    /// The world on screen. The UI changes it only through the undo history (EditScope, EditorActions).
    const Scene& world() const { return frame.scene; }
};

} // namespace Vkm::Engine
