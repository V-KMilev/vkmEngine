#include "core/project_boot.h"

#include "core/clock.h"
#include "core/frame_context.h"
#include "core/graphics.h"
#include "core/input_map.h"
#include "io/project/project.h"
#include "net/net_session.h"

namespace Vkm::Engine {

void openProject(FrameContext& session, const Project& project) {
    // The editor may pass the session's own project.
    if (&session.project != &project) session.project = project;
    const Project& opened = session.project;
    session.clock.setTickRate(opened.tickRate);
    session.input.setActions(opened.actions);
    const InputMap& input = session.input;
    session.net.setGame(opened.tickRate, opened.maxLag, input.actionCount(), input.actionFingerprint());
    if (opened.render != session.graphics.project()) session.graphics.setProject(opened.render);
}

} // namespace Vkm::Engine
