#include "editor_core_context.h"

#include "core/frame/arrival/scene_change.h"

namespace Vkm::Engine {

bool worldOpens(const FrameContext& frame, bool viewShowsCover) {
    return frame.sceneChange.replacing() || (viewShowsCover && frame.sceneChange.covered());
}

} // namespace Vkm::Engine
