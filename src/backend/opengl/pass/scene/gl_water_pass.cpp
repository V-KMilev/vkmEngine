#include "pass/scene/gl_water_pass.h"

#include "pass/gl_frame_context.h"
#include "frame/water/gl_water.h"

namespace Vkm::Engine {

void GLWaterPass::execute(GLFrameContext& ctx) {
    ctx.water.prepare(ctx.view, *ctx.listed, {ctx.mirror, ctx.stream, ctx.spent, ctx.objects, ctx.skinPalette});
}

} // namespace Vkm::Engine
