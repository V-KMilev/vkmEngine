#define VKM_LOG_CATEGORY "SPLASH"

#include "system/splash/splash_system.h"

#include <algorithm>
#include <string>
#include <utility>

#include <glm/common.hpp>

#include "vkm_log/logger.h"

#include "core/clock.h"
#include "core/frame/arrival/render_readiness.h"
#include "core/frame/arrival/scene_change.h"
#include "base/profiler.h"
#include "io/asset/asset_folder.h"
#include "io/asset/asset_loader.h"
#include "io/asset/engine_assets.h"
#include "io/asset/texture_uses.h"
#include "io/project/project.h"

namespace Vkm::Engine {

namespace {

bool served(const NamedImage& image) {
    return image.folder && canRead(*image.folder, image.name);
}

constexpr float MAX_STEP_SECONDS = 0.25f;  ///< The most that one frame moves the sequence on. Steps that a host asks for while the world is held add up, and the next frame would spend them all on the splash.

} // namespace

// The backend times the ident's effect by IDENT_SECONDS.
static_assert(SplashSystem::FADE_SECONDS <= 0.5f * IDENT_SECONDS, "an ident's fades fit inside it");

void SplashSystem::init(FrameContext& ctx) {
    const auto engines = [](const EngineImage& image) {
        return NamedImage{&AssetFolder::engine(), std::string(image.name), image.use()};
    };
    Entry ident;
    ident.logo    = engines(EngineImages::LOGO);
    ident.shape   = engines(EngineImages::IDENT_SHAPE);
    ident.glow    = engines(EngineImages::IDENT_GLOW);
    ident.caption = engines(EngineImages::IDENT_CAPTION);
    ident.reveal  = true;
    addEntry(std::move(ident));
    for (const SplashEntry& entry : ctx.project.splash) {
        Entry logo;
        logo.logo = {&AssetFolder::project(), entry.image, textureUseOf(entry, "image")};
        logo.hold = entry.seconds;
        addEntry(std::move(logo));
    }
}

void SplashSystem::addEntry(Entry entry) {
    if (!served(entry.logo)) {
        LOG_WARNING("Splash image '%s' is not in its asset table; skipping it", entry.logo.name.c_str());
        return;
    }
    if (!entry.caption.name.empty() && !served(entry.caption)) {
        LOG_WARNING("Splash caption '%s' is not in its asset table", entry.caption.name.c_str());
        entry.caption = {};
    }
    m_entries.push_back(std::move(entry));
}

float SplashSystem::spanOf(const Entry& entry) {
    return entry.reveal ? IDENT_SECONDS : FADE_SECONDS + entry.hold + FADE_SECONDS;
}

void SplashSystem::update(FrameContext& ctx) {
    PROFILE_SCOPE("SplashSystem");

    // Cleared first, so that a frame after the end of the sequence shows no splash.
    ctx.splash = &m_frame;
    m_frame.logo.name.clear();   // The string keeps its memory.
    m_frame.caption.name.clear();
    m_frame.reveal  = false;
    m_frame.opacity = 0.0f;
    ctx.sceneChange.setSplashShows(false);

    if (m_current >= m_entries.size()) return;

    // The sequence waits while the backend makes the entry's images. An entry starts black, so the wait does not show.
    if (!ctx.readiness.splashPending) m_elapsed += std::min(ctx.clock.deltaTime(), MAX_STEP_SECONDS);

    // A loop, so that the frame in which an entry ends already shows the next one, and the world does not flash up.
    while (m_current < m_entries.size()) {
        const float span = spanOf(m_entries[m_current]);
        if (m_elapsed < span) break;
        // What is left over goes to the next entry.
        m_elapsed -= span;
        ++m_current;
    }
    if (m_current >= m_entries.size()) return;

    const Entry& entry = m_entries[m_current];
    const float  total = spanOf(entry);

    const float rising  = glm::clamp(m_elapsed / FADE_SECONDS, 0.0f, 1.0f);
    const float falling = glm::clamp((total - m_elapsed) / FADE_SECONDS, 0.0f, 1.0f);

    // The values go to the screen without an sRGB curve, so a linear fade would seem to jump in.
    m_frame.logo    = entry.logo;
    m_frame.shape   = entry.shape;
    m_frame.glow    = entry.glow;
    m_frame.caption = entry.caption;
    m_frame.reveal  = entry.reveal;
    m_frame.opacity = glm::smoothstep(0.0f, 1.0f, std::min(rising, falling));
    m_frame.time    = m_elapsed;
    m_frame.ending  = falling < 1.0f && m_current + 1 == m_entries.size();
    ctx.sceneChange.setSplashShows(true);
}

} // namespace Vkm::Engine
