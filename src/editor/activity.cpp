#include "activity.h"

#include <algorithm>
#include <iterator>

#include "core/clock.h"
#include "core/frame/arrival/asset_loads.h"
#include "core/frame/arrival/loading_frame.h"
#include "core/frame/arrival/render_readiness.h"
#include "core/frame/arrival/scene_change.h"
#include "core/frame_context.h"
#include "resource/resource_manager.h"

namespace Vkm::Engine {

namespace {

constexpr Activity::Job ORDER[] = {Activity::Job::Assets, Activity::Job::Lighting};
static_assert(std::size(ORDER) == Activity::JOBS, "one entry per job");

} // namespace

void Activity::follow(const FrameContext& ctx, uint32_t unwraps) {
    const float seconds = ctx.clock.deltaTime();
    // The loading screen shows the arrival's own progress.
    if (ctx.sceneChange.arrival().waiting()) {
        update(0, 0, seconds);
        return;
    }
    // A load that ends moves the revision, whether it succeeded or failed.
    const uint64_t now = ctx.resources.revision<MeshAsset, TextureAsset>();
    if (now != m_countedAt) {
        m_loading   = static_cast<uint32_t>(assetsLoading(ctx.resources));
        m_countedAt = now;
    }
    const RenderReadiness& render = ctx.readiness;
    const uint32_t steps = render.total - std::min(render.done, render.total);
    update(m_loading + render.making + render.uploads, steps + unwraps, seconds);
}

void Activity::update(uint32_t assets, uint32_t lighting, float seconds) {
    const uint32_t owed[] = {assets, lighting};
    m_count = 0;
    for (size_t i = 0; i < JOBS; ++i) {
        Running& job = m_jobs[i];
        if (owed[i] == 0) {
            job = {};
            continue;
        }
        job.tally.setLeft(owed[i]);
        job.seconds += seconds;
        if (job.seconds < SHOWN_AFTER) continue;
        m_said[m_count++] = {ORDER[i], job.tally.done(), job.tally.seen};
    }
}

const char* jobWords(Activity::Job job) {
    switch (job) {
        case Activity::Job::Assets:   return stageWords(LoadingFrame::Stage::Assets);
        case Activity::Job::Lighting: return stageWords(LoadingFrame::Stage::Lighting);
    }
    return "";
}

} // namespace Vkm::Engine
