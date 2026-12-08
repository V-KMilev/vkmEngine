#pragma once

#include "ecs/entity.h"

namespace Vkm::Engine {

struct FrameContext;
class StatsWindow;

/**
 * @brief Show on @p entity what its UISetting, UIKeyBinding and UIStats stand for: the player's choice in its control, the action's key in its text, and how the game runs in its text.
 *
 * @param ctx    Gives the scene, the player's settings, the input and the active camera.
 * @param entity One with none of them changes nothing.
 * @param stats  The reads as the last whole second closed them, for a UIStats.
 */
void showSettings(FrameContext& ctx, EntityId entity, const StatsWindow& stats);

/// Whether the player's choices hide @p entity and all below it: one with a UIStats while the player hides stats.
bool hiddenByChoice(const FrameContext& ctx, EntityId entity);

/**
 * @brief Set the player's choice that @p control's UISetting names to the value the player gave the control.
 *
 * @param ctx     Gives the scene and takes the choice (FrameContext::player).
 * @param control One without a UISetting, with a name that the project does not list, or with a UIChoice option that reads as no number for a quantity, changes nothing.
 */
void chooseFrom(FrameContext& ctx, EntityId control);

} // namespace Vkm::Engine
