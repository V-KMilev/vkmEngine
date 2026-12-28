#pragma once

#include <cstdint>
#include <string>

#include "base/reflect/reflect.h"
#include "base/reflect/enum_names.h"
#include "ecs/entity.h"

namespace Vkm::Engine {

/**
 * @brief Ties the UISlider, UIToggle or UIChoice on its entity to one of the player's choices, which the engine keeps.
 *
 * The control shows the choice, and the player's change sets it, so a settings screen needs no code.
 *
 * A slider's value is the choice's value, a toggle is on at 1 and off at 0, and a choice's index is the value; a quantity's UIChoice reads its options as numbers (docs/ui/using.md, "Settings").
 */
struct UISetting {
    /// One of the choices the engine keeps for the player.
    enum class Choice : uint8_t {
        Volume,            ///< PlayerSettings::volume, or the volume of the bus that the setting names, 0 silent to 1 full. A quantity.
        MouseSensitivity,  ///< PlayerSettings::mouseSensitivity, a multiplier on the game's own. A quantity.
        InvertY,           ///< PlayerSettings::invertY: 1 turns the view down as the mouse moves up.
        FieldOfView,       ///< PlayerSettings::fieldOfView in degrees, the active camera's own until chosen. A quantity.
        Quality,           ///< Graphics::quality, by GraphicsPreset's order from 0; none while no tier matches.
        Shadows,           ///< RenderSettings::shadowResolution, by its place in SHADOW_RESOLUTIONS from 0.
        SoftShadows,       ///< RenderSettings::softShadows.
        AntiAliasing,      ///< RenderSettings::msaaSamples, by its place in MSAA_SAMPLE_COUNTS from 0.
        TextureFiltering,  ///< RenderSettings::textureAnisotropy, in samples. A quantity.
        AmbientOcclusion,  ///< RenderSettings::gtao.
        Reflections,       ///< RenderSettings::ssr.
        Bloom,             ///< RenderSettings::bloom.
        RenderScale,       ///< RenderSettings::renderScale in percent. A quantity.
        Fullscreen,        ///< 0 in a window, 1 fullscreen, 2 borderless.
        VSync,             ///< 1 on, 0 off.
        FrameCap,          ///< WindowChoices::frameCap, frames a second at most, 0 for none. A quantity.
        ShowStats,         ///< PlayerSettings::showStats: 1 shows each UIStats, 0 hides them.
        Game,              ///< The project's choice that the setting names: the game's own, such as its crosshair.
        Count
    };

    Choice      choice = Choice::Volume;
    EntityId    readout{};
    std::string name{};
};

} // namespace Vkm::Engine

VKM_ENUM_NAMES(
    ::Vkm::Engine::UISetting::Choice,
    "Volume",
    "MouseSensitivity",
    "InvertY",
    "FieldOfView",
    "Quality",
    "Shadows",
    "SoftShadows",
    "AntiAliasing",
    "TextureFiltering",
    "AmbientOcclusion",
    "Reflections",
    "Bloom",
    "RenderScale",
    "Fullscreen",
    "VSync",
    "FrameCap",
    "ShowStats",
    "Game"
)

VKM_REFLECT_BEGIN(::Vkm::Engine::UISetting)
    VKM_F(choice, "The player's choice its control shows and sets")
    VKM_F(readout, "Its UI Text shows the quantity in its unit, such as 65%: best the control's child; none for no number. The other choices show themselves")
    VKM_F(name, "For Volume: one of the project's soundBuses, or empty for the master volume. For Game: one of the project's choices. The others have no name")
VKM_REFLECT_END()
