#define VKM_LOG_CATEGORY "RENDER"

#include "core/graphics.h"

#include <algorithm>
#include <iterator>
#include <string>
#include <type_traits>
#include <utility>

#include <nlohmann/json.hpp>

#include "vkm_log/assert.h"
#include "vkm_log/logger.h"
#include "vkm_platform/time/frame_pacer.h"

#include "io/json/own_file.h"
#include "io/json/reflect_json.h"

namespace Vkm::Engine {

namespace {

struct Tier {
    uint32_t msaa;
    uint32_t shadows;
    uint32_t probes;
    bool     gtao;
    bool     ssr;
    bool     bloom;
    uint32_t anisotropy;
    bool     softShadows;
    float    renderScale;
    bool     ssrHalf;
};

constexpr Tier TIERS[] = {
    {1, 1024, 128, false, false, false, 4,  false, 0.67f, true},   // Performance
    {1, 2048, 128, false, false, true,  8,  false, 1.0f,  true},   // Low
    {2, 2048, 256, true,  false, true,  8,  false, 1.0f,  true},   // Medium
    {2, 4096, 256, true,  true,  true,  16, true,  1.0f,  true},   // High
    {4, 4096, 256, true,  true,  true,  16, true,  1.0f,  false},  // Max
};  ///< Performance to Max, in GraphicsPreset order.
static_assert(std::size(TIERS) == static_cast<size_t>(GraphicsPreset::Count));

template <typename Fn>
void visitTierFields(Fn&& f) {
    f("msaaSamples",       &Tier::msaa,        &RenderSettings::msaaSamples);
    f("shadowResolution",  &Tier::shadows,     &RenderSettings::shadowResolution);
    f("probeResolution",   &Tier::probes,      &RenderSettings::probeResolution);
    f("textureAnisotropy", &Tier::anisotropy,  &RenderSettings::textureAnisotropy);
    f("renderScale",       &Tier::renderScale, &RenderSettings::renderScale);
    f("ssrHalfResolution", &Tier::ssrHalf,     &RenderSettings::ssrHalfResolution);
    f("gtao",              &Tier::gtao,        &RenderSettings::gtao);
    f("ssr",               &Tier::ssr,         &RenderSettings::ssr);
    f("bloom",             &Tier::bloom,       &RenderSettings::bloom);
    f("softShadows",       &Tier::softShadows, &RenderSettings::softShadows);
}

RenderSettings withTier(RenderSettings settings, GraphicsPreset preset) {
    VKM_ASSERT(preset < GraphicsPreset::Count, "Graphics takes a tier, not the Count sentinel");
    const Tier& tier = TIERS[std::min(static_cast<size_t>(preset), std::size(TIERS) - 1)];
    visitTierFields([&](const char*, auto from, auto to) { settings.*to = tier.*from; });
    return settings;
}

RenderSettings limitEffectsTo(const RenderSettings& project, RenderSettings settings) {
    settings.gtao        = project.gtao && settings.gtao;
    settings.ssr         = project.ssr && settings.ssr;
    settings.bloom       = project.bloom && settings.bloom;
    settings.softShadows = project.softShadows && settings.softShadows;
    return settings;
}

template <typename Fn>
void visitChoices(Fn&& f) {
    visitTierFields([&](const char* key, auto, auto field) { f(key, field); });
    f("occlusionCulling", &RenderSettings::occlusionCulling);
}

template <typename Fn>
void visitWindowChoices(Fn&& f) {
    f("window",   &WindowChoices::mode);
    f("vsync",    &WindowChoices::vsync);
    f("frameCap", &WindowChoices::frameCap);
}

template <typename T>
bool readChoice(const nlohmann::json& held, T& chosen) {
    if constexpr (std::is_enum_v<T>) {
        return held.is_string() && Reflect::enumFromNameChecked(held.get<std::string>(), chosen);
    } else {
        try {
            ReflectJson::leafFromJson(held, chosen);
            return true;
        } catch (const nlohmann::json::exception&) {
            return false;
        }
    }
}

bool sameChoices(const RenderSettings& a, const RenderSettings& b) {
    bool same = true;
    visitChoices([&](const char*, auto field) { same = same && a.*field == b.*field; });
    return same;
}

} // namespace

void Graphics::set(const RenderSettings& settings) {
    RenderSettings next = limitEffectsTo(m_project, settings);
    for (const char* key : RenderSettings::revertUnrenderable(next, m_settings)) {
        VKM_ASSERT(false, "Graphics::set: the renderer does not take this %s", key);
        LOG_WARNING("A game set %s to a value the renderer does not take; it keeps what it was", key);
    }
    const bool chose = !m_choicesFile.empty() && !sameChoices(next, m_settings);
    m_settings = std::move(next);
    if (chose) writeChoices();
}

void Graphics::setQuality(GraphicsPreset tier) {
    set(withTier(m_settings, tier));
}

std::optional<GraphicsPreset> Graphics::quality() const {
    std::optional<GraphicsPreset> highest;
    for (size_t i = 0; i < std::size(TIERS); ++i) {
        const auto tier = static_cast<GraphicsPreset>(i);
        if (sameChoices(limitEffectsTo(m_project, withTier(m_settings, tier)), m_settings)) highest = tier;
    }
    return highest;
}

void showWindow(Platform::Window* window, Platform::FramePacer& pacer, const WindowChoices& shown) {
    if (window && shown.mode) window->setMode(*shown.mode);
    if (window && shown.vsync) window->setVSync(*shown.vsync);
    if (shown.frameCap) pacer.setRate(*shown.frameCap);
}

void Graphics::reset() {
    m_settings      = m_project;
    m_window        = {};
    m_windowRequest = {};
}

void Graphics::setProject(const RenderSettings& project) {
    m_project = project;
    for (const char* key : RenderSettings::revertUnrenderable(m_project, RenderSettings{})) {
        LOG_WARNING("project.json's render.%s is not a value the renderer takes; using the engine's", key);
    }
    m_settings = m_project;
}

void Graphics::persistChoicesIn(std::filesystem::path file) {
    m_choicesFile = std::move(file);
    const nlohmann::json doc = readOwnFile(m_choicesFile);
    RenderSettings chosen    = m_settings;
    const auto unread = [&](const char* key, const nlohmann::json& held, const char* kept) {
        LOG_WARNING(
            "'%s' holds %s as '%s'; keeping the %s",
            m_choicesFile.string().c_str(),
            key,
            held.dump().c_str(),
            kept
        );
    };
    visitChoices([&](const char* key, auto field) {
        const auto held = doc.find(key);
        if (held != doc.end() && !readChoice(*held, chosen.*field)) unread(key, *held, "project's");
    });
    // A window choice not made, or one this build cannot read, leaves the host's.
    visitWindowChoices([&](const char* key, auto choice) {
        const auto held = doc.find(key);
        if (held == doc.end()) return;
        typename std::decay_t<decltype(m_window.*choice)>::value_type value{};
        if (readChoice(*held, value)) m_window.*choice = value;
        else                          unread(key, *held, "host's");
    });
    for (const char* key : RenderSettings::revertUnrenderable(chosen, m_settings)) {
        LOG_WARNING(
            "'%s' holds %s the renderer does not take; keeping the project's",
            m_choicesFile.string().c_str(),
            key
        );
    }
    m_settings = limitEffectsTo(m_project, chosen);
}

void Graphics::writeChoices() const {
    nlohmann::json doc = nlohmann::json::object();
    visitChoices([&](const char* key, auto field) { doc[key] = m_settings.*field; });
    visitWindowChoices([&](const char* key, auto choice) {
        if (m_window.*choice) doc[key] = ReflectJson::leafToJson(*(m_window.*choice));
    });
    writeOwnFile(m_choicesFile, std::move(doc));
}

} // namespace Vkm::Engine
