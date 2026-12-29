#define VKM_LOG_CATEGORY "CORE"

#include "core/player_settings.h"

#include <algorithm>
#include <cmath>
#include <utility>

#include "vkm_log/logger.h"
#include "vkm_platform/time/frame_pacer.h"

#include "ecs/component/render/camera.h"
#include "io/json/own_file.h"
#include "io/project/project.h"

namespace Vkm::Engine {

namespace {

// Clamps each number to its range. One the engine cannot take at all reads as not chosen, and the log says that @p source gave it.
void clampToRange(PlayerSettings& chosen, const std::string& source) {
    const auto drop = [&](const char* what) {
        LOG_WARNING("%s gives %s a value the engine does not take; it counts as not chosen", source.c_str(), what);
    };
    const auto dropWrong = [&](std::vector<NamedValue>& values) {
        const auto wrong = [&](const NamedValue& each) {
            if (std::isfinite(each.value)) return false;
            drop(each.name.c_str());
            return true;
        };
        values.erase(std::remove_if(values.begin(), values.end(), wrong), values.end());
    };

    const PlayerSettings none;
    if (!std::isfinite(chosen.volume)) {
        drop("volume");
        chosen.volume = none.volume;
    }
    if (!std::isfinite(chosen.mouseSensitivity) || chosen.mouseSensitivity <= 0.0f) {
        drop("mouseSensitivity");
        chosen.mouseSensitivity = none.mouseSensitivity;
    }
    std::optional<float>& wide = chosen.fieldOfView;
    if (wide && !std::isfinite(*wide)) {
        drop("fieldOfView");
        wide.reset();
    }
    dropWrong(chosen.buses);
    dropWrong(chosen.choices);
    for (const char* option : chosen.graphics.dropUnrenderable()) drop(option);

    chosen.volume = std::clamp(chosen.volume, 0.0f, 1.0f);
    for (NamedValue& bus : chosen.buses) bus.value = std::clamp(bus.value, 0.0f, 1.0f);
    if (wide) wide = std::clamp(*wide, Camera::MIN_FOV_Y, Camera::MAX_FOV_Y);
    if (std::optional<int>& cap = chosen.window.frameCap) cap = std::max(*cap, 0);
}

} // namespace

void PlayerStore::set(PlayerSettings chosen) {
    clampToRange(chosen, "The game");
    if (Reflect::same(chosen, m_settings)) return;
    const WindowChoices before = m_settings.window;
    m_settings = std::move(chosen);
    m_changed  = true;
    m_unsaved  = true;

    const WindowChoices shown = window();
    const auto ask = [&](auto choice) {
        if (m_settings.window.*choice != before.*choice) m_windowRequest.*choice = shown.*choice;
    };
    ask(&WindowChoices::mode);
    ask(&WindowChoices::vsync);
    ask(&WindowChoices::frameCap);
}

void PlayerStore::setQuality(GraphicsPreset tier) {
    PlayerSettings chosen = m_settings;
    chosen.graphics.setQuality(tier);
    set(std::move(chosen));
}

float PlayerStore::busVolume(const Project& project, std::string_view bus) {
    const std::vector<std::string>& listed = project.soundBuses;
    if (std::find(listed.begin(), listed.end(), bus) == listed.end()) {
        warnUnlisted("sound bus", bus);
        return 1.0f;
    }
    const NamedValue* chosen = findNamed(m_settings.buses, bus);
    return chosen ? chosen->value : 1.0f;
}

float PlayerStore::choice(const Project& project, std::string_view name) {
    const NamedValue* listed = findNamed(project.choices, name);
    if (!listed) {
        warnUnlisted("choice", name);
        return 0.0f;
    }
    const NamedValue* picked = findNamed(m_settings.choices, name);
    return picked ? picked->value : listed->value;
}

WindowChoices PlayerStore::window() const {
    const WindowChoices& chosen = m_settings.window;
    return {
        chosen.mode ? chosen.mode : m_hostWindow.mode,
        chosen.vsync ? chosen.vsync : m_hostWindow.vsync,
        chosen.frameCap ? chosen.frameCap : m_hostWindow.frameCap
    };
}

void PlayerStore::warnUnlisted(const char* kind, std::string_view name) {
    if (!m_unlisted.emplace(name).second) return;
    LOG_WARNING("The project lists no %s '%.*s', so nothing follows it", kind, static_cast<int>(name.size()), name.data());
}

void PlayerStore::persistIn(std::filesystem::path file) {
    m_file     = std::move(file);
    m_settings = readOwnFile<PlayerSettings>(m_file);
    clampToRange(m_settings, "'" + m_file.string() + "'");
}

void PlayerStore::saveChanges() {
    if (std::exchange(m_changed, false)) save();
}

void PlayerStore::save() {
    if (!m_unsaved || m_file.empty()) return;
    m_unsaved = !writeOwnFile(m_file, m_settings);
}

void PlayerStore::reset() {
    m_settings      = {};
    m_windowRequest = {};
    m_changed       = false;
    m_unsaved       = false;
}

void showWindow(Platform::Window& window, Platform::FramePacer& pacer, const WindowChoices& shown) {
    if (shown.mode) window.setMode(*shown.mode);
    if (shown.vsync) window.setVSync(*shown.vsync);
    if (shown.frameCap) pacer.setRate(*shown.frameCap);
}

} // namespace Vkm::Engine
