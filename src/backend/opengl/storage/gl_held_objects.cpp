#include "storage/gl_held_objects.h"

#include <algorithm>

#include "vkm_log/assert.h"

#include "core/frame/render_objects.h"

namespace Vkm::Engine {

GLHeldObjects::Follow GLHeldObjects::follow(const RenderObjects& objects, uint64_t source) {
    const bool sameSource = m_taken && source == m_source;
    if (sameSource && objects.serial == m_serial) return Follow::Still;
    const bool follows   = sameSource && objects.followsOn(m_serial);
    const auto total     = static_cast<uint32_t>(objects.draws.size());
    const bool recounted = total != m_total;
    if (!follows) {
        m_firstFill = !m_taken;
        m_done      = 0;
    }
    m_total  = total;
    m_done   = std::min(m_done, total);
    m_serial = objects.serial;
    m_source = source;
    m_taken  = true;
    if (!follows) return Follow::Again;
    // An object gone from the end is in no list: the count alone tells.
    return recounted || !objects.changed.empty() ? Follow::Changed : Follow::Still;
}

void GLHeldObjects::markWritten(const RenderObjects& objects, uint32_t end) {
    VKM_ASSERT(m_taken && objects.serial == m_serial, "A piece is written from the objects taken this frame");
    VKM_ASSERT(end >= m_done && end <= m_total, "A copy holds its frame's objects, from the first");
    m_done = end;
}

uint32_t GLHeldObjects::piece() const {
    return std::min(PIECE, m_total - m_done);
}

bool GLHeldObjects::isCompleteFor(const RenderObjects& objects) const {
    return isComplete() && objects.serial == m_serial;
}

void GLObjectRuns::add(uint32_t object) {
    if (!m_runs.empty() && object - m_runs.back().second < GAP) {
        m_runs.back().second = object + 1;
        return;
    }
    if (m_runs.size() == MOST) {
        const Run all{m_runs.front().first, object + 1};
        m_runs.assign(1, all);
        return;
    }
    m_runs.emplace_back(object, object + 1);
}

} // namespace Vkm::Engine
