#include "core/services.h"

#include "core/frame_context.h"

#include "vkm_platform/window/window.h"

namespace Vkm::Engine {

FrameContext::FrameContext(Services& services)
    : scene(services.scene)
    , resources(services.resources)
    , clock(services.clock)
    , work(services.work)
    , events(services.events)
    , window(services.window)
    , device(services.device)
    , refresh(services.refresh)
    , pacer(services.pacer)
    , cursor(services.cursor)
    , ending(services.ending)
    , input(services.input)
    , net(services.net)
    , chrome(services.chrome)
    , graphics(services.graphics)
    , player(services.player)
    , camera(services.camera)
    , readiness(services.readiness)
    , times(services.times)
    , sceneChange(services.sceneChange)
    , carried(services.carried)
    , project(services.project)
    , errors(services.errors)
{}

float FrameContext::framebufferScale() const {
    return window ? window->framebufferScale() : 1.0f;
}

} // namespace Vkm::Engine
