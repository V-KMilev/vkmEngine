#include "engine_app.h"

#include "engine.h"
#include "resource/async_load_queue.h"
#include "system/async_loader/async_loader_system.h"
#include "system/water/water_system.h"
#include "system/weather/weather_system.h"
#include "system/script/behavior_system.h"
#include "system/sky/sky_system.h"
#include "system/animation/animation_system.h"
#include "system/animation/skeletal_animation_system.h"
#include "system/animation/bone_socket_system.h"
#include "system/audio/audio_system.h"
#include "system/audio/footstep_system.h"
#include "system/camera/follow_camera_system.h"
#include "system/particle/particle_system.h"
#include "system/physics/physics_system.h"
#include "system/physics/ragdoll_system.h"
#include "system/physics/character_controller_system.h"
#include "system/hierarchy/hierarchy_system.h"
#include "system/terrain/terrain_system.h"
#include "system/loading/loading_system.h"
#include "system/splash/splash_system.h"
#include "system/ui/canvas_toggle_system.h"
#include "system/ui/ui_system.h"
#include "system/visibility/visibility_system.h"
#include "system/debug_view/debug_view_system.h"
#include "system/render/render_system.h"

namespace Vkm::App {

AppSystems setupEngineApp(Engine::Engine& engine, Shows shows) {
    engine.addSystem<Engine::CanvasToggleSystem>(Engine::SystemStage::Input);
    if (shows == Shows::Frames) {
        engine.addSystem<Engine::SplashSystem>(Engine::SystemStage::Simulation);
        // Before the behaviors, because it hides the loads that they start.
        engine.addSystem<Engine::LoadingSystem>(Engine::SystemStage::Simulation);
    }
    engine.addSystem<Engine::AsyncLoaderSystem>(Engine::SystemStage::Simulation);
    // Before the behaviors, which may ask for the wind.
    engine.addSystem<Engine::WeatherSystem>(Engine::SystemStage::Simulation);
    // Before everything that asks for the water's height: the behaviors, the bodies that float, the cull and the renderer.
    engine.addSystem<Engine::WaterSystem>(Engine::SystemStage::Simulation);
    auto& behaviorSystem = engine.addSystem<Engine::BehaviorSystem>(Engine::SystemStage::Simulation);
    engine.addSystem<Engine::AnimationSystem>(Engine::SystemStage::Simulation);
    engine.addSystem<Engine::SkeletalAnimationSystem>(Engine::SystemStage::Simulation);
    // After the pose that it reads, and before the bodies that it writes.
    engine.addSystem<Engine::RagdollSystem>(Engine::SystemStage::Simulation);
    engine.addSystem<Engine::PhysicsSystem>(Engine::SystemStage::Simulation);
    engine.addSystem<Engine::CharacterControllerSystem>(Engine::SystemStage::Simulation);
    engine.addSystem<Engine::FootstepSystem>(Engine::SystemStage::Simulation);
    engine.addSystem<Engine::SkySystem>(Engine::SystemStage::Simulation);
    // After everything that moves its target.
    engine.addSystem<Engine::FollowCameraSystem>(Engine::SystemStage::Simulation);
    // Before HierarchySystem, or an attachment would be one frame behind its bone.
    engine.addSystem<Engine::BoneSocketSystem>(Engine::SystemStage::Transform);
    engine.addSystem<Engine::HierarchySystem>(Engine::SystemStage::Transform);
    if (shows != Shows::Nothing) {
        engine.addSystem<Engine::TerrainSystem>(Engine::SystemStage::Transform);
    }
    engine.addSystem<Engine::UISystem>(Engine::SystemStage::Transform);
    // This and the particles come after the world transforms are made.
    auto& audioSystem    = engine.addSystem<Engine::AudioSystem>(Engine::SystemStage::Transform);
    auto& particleSystem = engine.addSystem<Engine::ParticleSystem>(Engine::SystemStage::Transform);
    if (shows != Shows::Nothing) {
        engine.addSystem<Engine::VisibilitySystem>(Engine::SystemStage::Visibility);
        // Before RenderSystem, which hands its lines to the backend.
        engine.addSystem<Engine::DebugViewSystem>(Engine::SystemStage::Render);
    }
    auto& renderSystem = engine.addSystem<Engine::RenderSystem>(Engine::SystemStage::Render);

    if (shows != Shows::Frames) audioSystem.setSilent();
    if (shows == Shows::Nothing) {
        particleSystem.setUnseen();
        engine.resources().loads()->setUnseen();
    }

    return AppSystems{audioSystem, behaviorSystem, renderSystem};
}

} // namespace Vkm::App
