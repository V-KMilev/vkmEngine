#define VKM_LOG_CATEGORY "LOADING"

#include "system/loading/loading_system.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <system_error>
#include <tuple>
#include <utility>

#include <glm/gtc/constants.hpp>

#include "vkm_log/logger.h"
#include "vkm_platform/window/window.h"

#include "base/profiler.h"
#include "core/clock.h"
#include "core/host_chrome.h"
#include "core/frame/arrival/render_readiness.h"
#include "core/frame/arrival/scene_change.h"
#include "core/frame/splash_frame.h"
#include "ecs/component/ui/ui_canvas.h"
#include "ecs/component/ui/ui_shape.h"
#include "io/asset/asset_folder.h"
#include "io/asset/asset_loader.h"
#include "io/asset/engine_assets.h"
#include "io/asset/texture_uses.h"
#include "io/project/project.h"
#include "io/project/roots.h"
#include "resource/resource_manager.h"
#include "system/loading/loading_palette.h"
#include "system/ui/text_layout.h"
#include "system/ui/ui_fonts.h"

namespace Vkm::Engine {

namespace {

using Stage = Arrival::Stage;

constexpr std::array STEPS = {Stage::Programs, Stage::Assets, Stage::Lighting};  ///< From left to right.

// In reference pixels at a window UICanvas::REFERENCE_HEIGHT tall, places from the middle of the viewport.
constexpr float MARK_TALL   = 150.0f;  ///< With its words.
constexpr float MARK_TOP    = -210.0f;
constexpr float TITLE_AT    = 6.0f;    ///< The middle of the game's name.
constexpr float SCENE_AT    = 32.0f;   ///< The middle of the scene's name.
constexpr float BAR_AT      = 70.0f;   ///< The top of the steps' bars.
constexpr float BAR_TALL    = 4.0f;
constexpr float WORDS_BELOW = 20.0f;   ///< The middle of a step's words, below the top of its bar.
constexpr float SHARE_BELOW = 38.0f;   ///< The middle of its share.
constexpr float STEP_WIDE   = 150.0f;  ///< The least width of a step's column.
constexpr float STEP_GAP    = 6.0f;
constexpr float BLOCK_WIDE  = 640.0f;  ///< The width of the three steps with a margin. In a narrower viewport everything is drawn smaller.
constexpr float BLOCK_TALL  = 460.0f;  ///< The height of everything with a margin, about the middle. In a shorter viewport everything is drawn smaller.
constexpr float GLOW_UP     = -90.0f;  ///< The middle of the glow.
constexpr float GLOW_WIDE   = 420.0f;  ///< How far the glow reaches to each side.
constexpr float GLOW_TALL   = 300.0f;
constexpr float GLOW_ALPHA  = 0.16f;   ///< At the middle of the glow.
constexpr float DONE_ALPHA  = 0.55f;   ///< Of the bar of a step that is done.
constexpr float TITLE_SIZE  = 22.0f;
constexpr float SCENE_SIZE  = 17.0f;
constexpr float STEP_SIZE   = 15.0f;   ///< A step's words and share.

// Over a game's picture, the steps stand at its foot over a shade that rises from it.
constexpr float FOOT_BAR   = 90.0f;   ///< From the viewport's foot up to the top of the steps' bars.
constexpr float FOOT_SHADE = 220.0f;  ///< How high the shade rises.
constexpr float FOOT_ALPHA = 0.85f;   ///< The shade's at the foot.

// A light crosses the bar of the step at work, so something moves every frame while its count stands.
constexpr float SHEEN_WIDE    = 48.0f;
constexpr float SHEEN_ALPHA   = 0.5f;  ///< At the middle of its crossing.
constexpr float LONGEST_FRAME = 0.1f;  ///< The most seconds of a frame the sheen moves on, so a held-up frame does not throw it across.

// As the display shows it.
glm::vec4 hex(uint32_t rgb) {
    return glm::vec4(
        static_cast<float>((rgb >> 16) & 0xFF) / 255.0f,
        static_cast<float>((rgb >> 8) & 0xFF) / 255.0f,
        static_cast<float>(rgb & 0xFF) / 255.0f,
        1.0f
    );
}

glm::vec4 withAlpha(glm::vec4 color, float alpha) {
    color.w = alpha;
    return color;
}

const glm::vec4 SHADE = hex(LoadingPalette::SHADE);
const glm::vec4 EMBER = hex(LoadingPalette::ACCENT);          ///< The mark, the glow and the bars' fill.
const glm::vec4 TEXT  = hex(LoadingPalette::TEXT);            ///< The game's name, and the words of the step at work.
const glm::vec4 LABEL = hex(LoadingPalette::TEXT_LABEL);      ///< The scene's name and a share.
const glm::vec4 QUIET = hex(LoadingPalette::TEXT_SECONDARY);  ///< The words of a step not at work.
const glm::vec4 TRACK = hex(LoadingPalette::RAISED);          ///< A bar's empty part.

enum class Standing { Done, AtWork, Pending };

// A world still to arrive is at the step it will begin at, so no step is said done and then at work again.
Stage stepAtWork(const FrameContext& ctx, Stage arriving) {
    if (arriving != Stage::Expected) return arriving;
    return ctx.readiness.compiling() ? Stage::Programs : Stage::Assets;
}

Standing standingOf(Stage step, Stage working) {
    if (working == Stage::Ready) return Standing::Done;
    if (step == working) return Standing::AtWork;
    for (const Stage s : STEPS) {
        if (s == working) return Standing::Pending;
        if (s == step) return Standing::Done;
    }
    return Standing::Pending;
}

float shareOf(Standing standing, const Arrival& arrival) {
    if (standing == Standing::Done) return 1.0f;
    return standing == Standing::AtWork ? arrival.share : 0.0f;
}

UIText textOf(float pixelSize, const glm::vec4& color, UIText::Align align) {
    UIText text;
    text.pixelSize = pixelSize;
    text.color     = color;
    text.shadow    = glm::vec4(0.0f);
    text.align     = align;
    text.valign    = UIText::VAlign::Middle;
    return text;
}

} // namespace

LoadingSystem::LoadingSystem()
    : m_title(textOf(TITLE_SIZE, TEXT, UIText::Align::Center))
    , m_scene(textOf(SCENE_SIZE, LABEL, UIText::Align::Center))
{
    for (StepWords& step : m_steps) {
        step.words = textOf(STEP_SIZE, QUIET, UIText::Align::Left);
        step.share = textOf(STEP_SIZE, LABEL, UIText::Align::Left);
    }
}

LoadingSystem::~LoadingSystem() = default;

void LoadingSystem::init(FrameContext& ctx) {
    pick(ctx);
}

void LoadingSystem::update(FrameContext& ctx) {
    PROFILE_SCOPE("LoadingSystem");

    static_cast<Arrival&>(m_frame) = ctx.sceneChange.arrival();
    const float delta  = ctx.clock.deltaTime();
    const bool waiting = m_frame.waiting();
    const bool comes   = waiting && !m_frame.isShowing();
    m_frame.opacity = waiting ? 1.0f : std::max(m_frame.opacity - delta / FADE_SECONDS, 0.0f);
    ctx.sceneChange.setScreenCovers(m_frame.covers());
    ctx.loading = &m_frame;

    const bool another   = waiting && (comes || ctx.sceneChange.arrivingScene() != m_asked) && pick(ctx);
    const bool splashing = ctx.splash && ctx.splash->isShowing();
    // A picture that is up only as the screen fades out stays out, so a short load shows the shade alone and never a flash.
    const bool rises = !ctx.readiness.loadingPending && (waiting || !m_frame.isShowing());
    if (splashing || another) m_frame.content = 0.0f;
    else if (rises)           m_frame.content = std::min(m_frame.content + delta / CONTENT_SECONDS, 1.0f);

    if (!m_frame.isShowing()) return;
    m_seconds = comes ? 0.0f : m_seconds + std::min(delta, LONGEST_FRAME);
    layOut(ctx);
}

bool LoadingSystem::pick(const FrameContext& ctx) {
    m_asked = ctx.sceneChange.arrivingScene();
    // A scene outside the project, as an editor's own default one, has no name or picture of its own.
    const std::string relative = Roots::toProjectRelative(m_asked);
    const bool inside = !relative.empty() && std::filesystem::path(relative).is_relative();
    m_scene.text = inside ? std::filesystem::path(relative).stem().string() : std::string();

    const EngineImage& mark = EngineImages::LOGO;
    NamedImage picture{&AssetFolder::engine(), std::string(mark.name), mark.use()};
    AssetFolder& folder = AssetFolder::project();
    const LoadingScreen& games = ctx.project.loading;
    const std::string& named = games.pictureFor(inside ? relative : std::string());
    const bool own = !named.empty() && canRead(folder, named);
    if (own) {
        // A package holds no file to have been written.
        std::error_code ec;
        picture = {&folder, named, textureUseOf(games, "picture"), std::filesystem::last_write_time(folder.resolve(named), ec)};
    } else if (!named.empty()) {
        LOG_WARNING("Loading picture '%s' is not in its asset table; the engine's own screen shows in its place", named.c_str());
    }
    LoadingBackdrop& backdrop = m_frame.backdrop;
    backdrop.fills = own;
    if (picture == backdrop.picture) return false;
    backdrop.picture = std::move(picture);
    return true;
}

void LoadingSystem::layOut(FrameContext& ctx) {
    const HostChrome::ViewportRect vp = ctx.chrome.viewportIn(ctx.window.get());
    if (vp.width == 0 || vp.height == 0) return;
    const glm::vec2 size(static_cast<float>(vp.width), static_cast<float>(vp.height));
    // As large as a game's UI on its window, without one as at its reference height, and smaller where the viewport is too small.
    const float reference = UICanvas::REFERENCE_HEIGHT;
    const float tall      = ctx.window ? static_cast<float>(ctx.window->height()) : reference;
    const float scale     = std::min({tall / reference, size.x / BLOCK_WIDE, size.y / BLOCK_TALL});
    const auto  at        = [scale](float units) { return std::round(units * scale); };

    m_cover.clear();
    ctx.cover = &m_cover;
    const UIRect  whole{glm::vec2(0.0f), size};
    const UIPlace place{whole, whole, scale, m_frame.opacity * m_frame.content};

    LoadingBackdrop& backdrop = m_frame.backdrop;
    backdrop.shade = SHADE;
    if (backdrop.fills) {
        backdrop.glow = glm::vec4(0.0f);
        backdrop.tint = withAlpha(glm::vec4(1.0f), m_frame.content);
        UIShape rising;
        rising.gradient    = true;
        rising.bottomColor = withAlpha(SHADE, FOOT_ALPHA);
        UIPlace foot = place;
        foot.rect    = UIRect{glm::vec2(0.0f, size.y - at(FOOT_SHADE)), glm::vec2(size.x, at(FOOT_SHADE))};
        m_writer.addShape(m_cover, foot, withAlpha(SHADE, 0.0f), rising);
        layOutSteps(ctx, place, size.y - at(FOOT_BAR));
        return;
    }

    const glm::vec2 middle = glm::round(size * 0.5f);
    backdrop.glow       = withAlpha(EMBER, GLOW_ALPHA);
    backdrop.glowMiddle = middle + glm::vec2(0.0f, at(GLOW_UP));
    backdrop.glowReach  = glm::vec2(GLOW_WIDE, GLOW_TALL) * scale;
    backdrop.pictureBox = UIRect{glm::vec2(0.0f, middle.y + at(MARK_TOP)), glm::vec2(size.x, at(MARK_TALL))};
    backdrop.tint       = withAlpha(EMBER, m_frame.content);

    const auto line = [&](const UIText& text, float y) {
        UIPlace across = place;
        across.rect = UIRect{glm::vec2(0.0f, middle.y + at(y)), glm::vec2(size.x, 0.0f)};
        m_writer.addText(m_cover, across, text, ctx.resources);
    };
    m_title.text = ctx.project.name;
    line(m_title, TITLE_AT);
    line(m_scene, SCENE_AT);
    layOutSteps(ctx, place, middle.y + at(BAR_AT));
}

void LoadingSystem::layOutSteps(const FrameContext& ctx, const UIPlace& place, float barTop) {
    static_assert(STEPS.size() == std::tuple_size_v<decltype(m_steps)>, "a step has its words");
    const float scale = place.scale;
    const auto  at    = [scale](float units) { return std::round(units * scale); };

    // As wide as the widest words, so no column's words run into the next.
    float wide = at(STEP_WIDE);
    if (const FontHandle font = uiFont(ctx.resources, {})) {
        const FontAsset& face = ctx.resources.get(font);
        for (const Stage step : STEPS) {
            wide = std::max(wide, std::ceil(measureText(face, stageWords(step), STEP_SIZE * scale, false)));
        }
    }
    const float gap  = at(STEP_GAP);
    const float tall = std::max(1.0f, at(BAR_TALL));
    const float left = std::round((place.rect.size.x - 3.0f * wide - 2.0f * gap) * 0.5f);
    UIShape bar;
    bar.cornerRadius = BAR_TALL * 0.5f;

    for (size_t i = 0; i < STEPS.size(); ++i) {
        const Standing standing = standingOf(STEPS[i], stepAtWork(ctx, m_frame.stage));
        const float share = shareOf(standing, m_frame);
        UIPlace track = place;
        track.rect = UIRect{glm::vec2(left + static_cast<float>(i) * (wide + gap), barTop), {wide, tall}};
        m_writer.addShape(m_cover, track, TRACK, bar);
        if (share > 0.0f) {
            UIPlace filled = track;
            filled.rect.size.x = std::round(wide * share);
            const glm::vec4 fill = standing == Standing::Done ? withAlpha(EMBER, DONE_ALPHA) : EMBER;
            m_writer.addShape(m_cover, filled, fill, bar);
        }
        if (standing == Standing::AtWork) {
            const float phase = std::fmod(m_seconds, SHEEN_SECONDS) / SHEEN_SECONDS;
            const float reach = at(SHEEN_WIDE);
            UIPlace sheen     = track;
            sheen.clip        = track.rect.intersected(place.clip);
            sheen.rect.pos.x  = track.rect.pos.x - reach + phase * (wide + reach);
            sheen.rect.size.x = reach;
            sheen.opacity    *= std::sin(glm::pi<float>() * phase);
            m_writer.addShape(m_cover, sheen, withAlpha(TEXT, SHEEN_ALPHA), bar);
        }

        StepWords& said = m_steps[i];
        said.words.text.assign(stageWords(STEPS[i]));
        said.words.color = standing == Standing::AtWork ? TEXT : QUIET;
        UIPlace words = place;
        words.rect    = UIRect{glm::vec2(track.rect.pos.x, barTop + at(WORDS_BELOW)), glm::vec2(wide, 0.0f)};
        m_writer.addText(m_cover, words, said.words, ctx.resources);
        if (standing != Standing::AtWork) continue;

        char hundredths[8];
        std::snprintf(hundredths, sizeof(hundredths), "%d%%", static_cast<int>(share * 100.0f));
        said.share.text.assign(hundredths);
        UIPlace below = words;
        below.rect.pos.y = barTop + at(SHARE_BELOW);
        m_writer.addText(m_cover, below, said.share, ctx.resources);
    }
}

} // namespace Vkm::Engine
