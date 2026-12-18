#define VKM_LOG_CATEGORY "AUDIO"

#include "core/sound.h"

#include <algorithm>
#include <cmath>
#include <utility>

#include <nlohmann/json.hpp>

#include "vkm_log/logger.h"

#include "io/json/own_file.h"

namespace Vkm::Engine {

namespace {

constexpr const char* VOLUME_KEY = "volume";

} // namespace

void Sound::setVolume(float volume) {
    if (!std::isfinite(volume)) return;
    const float held = std::clamp(volume, 0.0f, 1.0f);
    if (held == m_volume) return;
    m_volume = held;
    if (m_choicesFile.empty()) return;
    nlohmann::json doc = nlohmann::json::object();
    doc[VOLUME_KEY] = m_volume;
    writeOwnFile(m_choicesFile, std::move(doc));
}

void Sound::persistChoicesIn(std::filesystem::path file) {
    m_choicesFile = std::move(file);
    const nlohmann::json doc = readOwnFile(m_choicesFile);
    const auto held = doc.find(VOLUME_KEY);
    if (held == doc.end()) return;
    const bool read = held->is_number() && std::isfinite(held->get<float>());
    if (!read) {
        LOG_WARNING(
            "'%s' holds volume as '%s'; playing at full",
            m_choicesFile.string().c_str(),
            held->dump().c_str()
        );
        return;
    }
    m_volume = std::clamp(held->get<float>(), 0.0f, 1.0f);
}

} // namespace Vkm::Engine
