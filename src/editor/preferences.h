#pragma once

#include "base/reflect/reflect.h"
#include "core/player_settings.h"
#include "input/editor_keybinds.h"
#include "vkm_platform/window/window.h"
#include "view/camera_settings.h"

namespace Vkm::Engine {

/**
 * @brief The settings that belong to the person and not to a project.
 */
struct Preferences {
    // The bits of hiddenGrid.
    static constexpr int GRID_X = 1;
    static constexpr int GRID_Y = 2;
    static constexpr int GRID_Z = 4;

    EditorKeybinds keybinds;

    bool  snapEnabled   = false;
    float snapTranslate = 1.0f;
    float snapRotate    = 15.0f;
    float snapScale     = 0.1f;

    CameraSettings camera;

    float                uiScale    = 1.0f;
    bool                 vsync      = true;
    int                  fpsCap     = 0;
    Platform::WindowMode windowMode = Platform::WindowMode::Windowed;

    int hiddenGrid = 0;
};

} // namespace Vkm::Engine

VKM_REFLECT_BEGIN(::Vkm::Engine::Preferences)
    VKM_F(snapEnabled, "Snap every drag; Ctrl held snaps while it is off")
    VKM_F(snapTranslate, 0.01f, 100.0f, "The step a move snaps to, in meters")
    VKM_F(snapRotate, 1.0f, 180.0f, "The step a turn snaps to, in degrees")
    VKM_F(snapScale, 0.01f, 10.0f, "The step a scale snaps to")
    VKM_F(camera)
    VKM_F(uiScale, 0.5f, 4.0f, "How much bigger the editor is than the display asks for: a multiplier on the window's content scale")
    VKM_F(vsync, "Sync to the display's refresh")
    VKM_F(fpsCap, 0.0f, 1000.0f, "Frames a second the window is held to; 0 is unlimited")
    VKM_F(windowMode)
    VKM_F(hiddenGrid, 0.0f, 7.0f, "The grid's axes the grid key hid, to bring back, as GRID_X, GRID_Y and GRID_Z bits; 0 when it hid none")
VKM_REFLECT_END()
