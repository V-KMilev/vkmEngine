#define VKM_LOG_CATEGORY "RENDER"

#include "core/graphics.h"

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <utility>

#include "vkm_log/assert.h"
#include "vkm_log/logger.h"

namespace Vkm::Engine {

namespace {

// Each option's name, and the setting it changes.
template <typename Fn>
void visitOptions(Fn&& f) {
    f("msaaSamples",       &GraphicsChoices::msaaSamples,       &RenderSettings::msaaSamples);
    f("shadowResolution",  &GraphicsChoices::shadowResolution,  &RenderSettings::shadowResolution);
    f("probeResolution",   &GraphicsChoices::probeResolution,   &RenderSettings::probeResolution);
    f("textureAnisotropy", &GraphicsChoices::textureAnisotropy, &RenderSettings::textureAnisotropy);
    f("renderScale",       &GraphicsChoices::renderScale,       &RenderSettings::renderScale);
    f("ssrHalfResolution", &GraphicsChoices::ssrHalfResolution, &RenderSettings::ssrHalfResolution);
    f("gtao",              &GraphicsChoices::gtao,              &RenderSettings::gtao);
    f("ssr",               &GraphicsChoices::ssr,               &RenderSettings::ssr);
    f("bloom",             &GraphicsChoices::bloom,             &RenderSettings::bloom);
    f("softShadows",       &GraphicsChoices::softShadows,       &RenderSettings::softShadows);
    f("occlusionCulling",  &GraphicsChoices::occlusionCulling,  &RenderSettings::occlusionCulling);
}

// Performance to Max, each what it sets: the MSAA samples, the edges of a shadow layer and a probe's face, the anisotropy, the render scale and half-size reflections; then GTAO, SSR, bloom and soft shadows.
constexpr GraphicsChoices TIERS[] = {
    {{}, 1, 1024, 128, 4,  0.67f, true,  false, false, false, false, {}},
    {{}, 1, 2048, 128, 8,  1.0f,  true,  false, false, true,  false, {}},
    {{}, 2, 2048, 256, 8,  1.0f,  true,  true,  false, true,  false, {}},
    {{}, 2, 4096, 256, 16, 1.0f,  true,  true,  true,  true,  true,  {}},
    {{}, 4, 4096, 256, 16, 1.0f,  false, true,  true,  true,  true,  {}},
};
static_assert(std::size(TIERS) == static_cast<size_t>(GraphicsPreset::Count));

} // namespace

void GraphicsChoices::setQuality(GraphicsPreset tier) {
    const std::optional<bool> culls = occlusionCulling;
    *this            = {};
    quality          = tier;
    occlusionCulling = culls;
}

RenderSettings GraphicsChoices::over(RenderSettings settings) const {
    if (quality) {
        VKM_ASSERT(*quality < GraphicsPreset::Count, "a player chooses a tier, not the Count sentinel");
        settings = TIERS[std::min(static_cast<size_t>(*quality), std::size(TIERS) - 1)].over(std::move(settings));
    }
    visitOptions([&](const char*, auto option, auto setting) {
        if (this->*option) settings.*setting = *(this->*option);
    });
    return settings;
}

std::vector<const char*> GraphicsChoices::dropUnrenderable() {
    const RenderSettings engines;
    RenderSettings taken = over(engines);
    RenderSettings::revertUnrenderable(taken, engines);
    std::vector<const char*> dropped;
    visitOptions([&](const char* name, auto option, auto setting) {
        if (!(this->*option) || *(this->*option) == taken.*setting) return;
        (this->*option).reset();
        dropped.push_back(name);
    });
    return dropped;
}

void Graphics::set(const RenderSettings& settings) {
    RenderSettings next = settings;
    for (const char* key : RenderSettings::revertUnrenderable(next, m_settings)) {
        VKM_ASSERT(false, "Graphics::set: the renderer does not take this %s", key);
        LOG_WARNING("A game set %s to a value the renderer does not take; it keeps what it was", key);
    }
    m_settings = std::move(next);
}

RenderSettings Graphics::drawnWith(const GraphicsChoices& chosen) const {
    RenderSettings drawn = chosen.over(m_settings);
    drawn.gtao        = m_project.gtao && drawn.gtao;
    drawn.ssr         = m_project.ssr && drawn.ssr;
    drawn.bloom       = m_project.bloom && drawn.bloom;
    drawn.softShadows = m_project.softShadows && drawn.softShadows;
    return drawn;
}

std::optional<GraphicsPreset> Graphics::quality(const GraphicsChoices& chosen) const {
    const RenderSettings drawn = drawnWith(chosen);
    std::optional<GraphicsPreset> highest;
    for (size_t i = 0; i < std::size(TIERS); ++i) {
        GraphicsChoices other = chosen;
        other.setQuality(static_cast<GraphicsPreset>(i));
        if (drawnWith(other) == drawn) highest = other.quality;
    }
    return highest;
}

void Graphics::setProject(const RenderSettings& project) {
    m_project = project;
    for (const char* key : RenderSettings::revertUnrenderable(m_project, RenderSettings{})) {
        LOG_WARNING("project.json's render.%s is not a value the renderer takes; using the engine's", key);
    }
    m_settings = m_project;
}

} // namespace Vkm::Engine
