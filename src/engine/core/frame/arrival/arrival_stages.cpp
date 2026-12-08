#define VKM_LOG_CATEGORY "IO"

#include "core/frame/arrival/arrival_stages.h"

#include "vkm_log/logger.h"

namespace Vkm::Engine {

bool ArrivalStages::miscounted(bool rests, uint64_t tick, bool stands) {
    const uint64_t owing = static_cast<uint64_t>(m_stage) << 32 | m_left;
    if (!rests || isOver() || m_left == 0) {
        m_rested = false;
        return false;
    }
    if (!m_rested || m_restedOwing != owing) {
        m_rested      = true;
        m_restedOwing = owing;
        m_restedTick  = tick;
        return false;
    }
    return stands || tick != m_restedTick;
}

const char* ArrivalStages::nameOf(Stage stage) {
    switch (stage) {
        case Stage::Programs: return "Programs";
        case Stage::Begun:    return "Begun";
        case Stage::Loads:    return "Loads";
        case Stage::Terrain:  return "Terrain";
        case Stage::Uploads:  return "Uploads";
        case Stage::Sky:      return "Sky";
        case Stage::StandIns: return "StandIns";
        case Stage::Gathered: return "Gathered";
        case Stage::Objects:  return "Objects";
        case Stage::Warming:  return "Warming";
        case Stage::Captures: return "Captures";
        case Stage::Over:     return "Over";
    }
    return "";
}

void ArrivalStages::sayOpened() {
    m_opened = std::chrono::steady_clock::now();
    LOG_INFO("Stage '%s' of the world's arrival opens, owing %u", nameOf(m_stage), m_left);
}

void ArrivalStages::sayClosed() {
    const std::chrono::duration<double> open = std::chrono::steady_clock::now() - m_opened;
    LOG_INFO("Stage '%s' of the world's arrival closes after %.3f seconds", nameOf(m_stage), open.count());
}

} // namespace Vkm::Engine
