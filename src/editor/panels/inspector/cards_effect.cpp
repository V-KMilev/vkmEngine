#include "panels/inspector/cards.h"
#include "panels/inspector/component_cards.h"

#include <imgui.h>

#include "ecs/component/effect/decal.h"
#include "ecs/component/effect/particle_emitter.h"
#include "editor_state.h"
#include "session/play_session.h"
#include "core/frame/live_particles.h"
#include "ui/style/editor_tips.h"
#include "ui/widgets/cards.h"
#include "ui/widgets/fields.h"
#include "ui/style/editor_icons.h"
#include "ui/style/editor_style.h"

namespace Vkm::Engine {

namespace {

void drawEffectPreviewControls(HostChrome::EffectPreview& effects) {
    const float side   = ImGui::GetFrameHeight();
    const float gap    = EditorStyle::px(EditorStyle::PAD);
    const bool running = effects.playing && !effects.paused;
    const char* tip    = running
        ? "Hold the effect where it is, still drawn"
        : "Play the effect in the viewport while the world stands still; changes nothing of the scene";
    const ImVec4* ink = running ? &EditorStyle::ACCENT : nullptr;
    if (signButton("effectPlay", running ? Sign::Pause : Sign::Play, tip, side, ink)) {
        if (!effects.playing) {
            effects.playing = true;
            effects.paused  = false;
        } else {
            effects.paused = !effects.paused;
        }
    }
    ImGui::SameLine(0, gap);
    const char* restartTip = "Start it over from nothing, its burst fired again";
    if (signButton("effectRestart", Sign::Restart, restartTip, side)) {
        effects.playing = true;
        effects.paused  = false;
        ++effects.restarts;
    }
    ImGui::SameLine(0, gap);
    ImGui::BeginDisabled(!effects.playing);
    if (signButton("effectStop", Sign::Stop, "Stop the preview", side)) {
        effects.playing = false;
        effects.paused  = false;
    }
    ImGui::EndDisabled();
    ImGui::SameLine(0, gap);
    ImGui::AlignTextToFramePadding();
    checkbox("All", &effects.all);
    itemTip("Every emitter in the scene, not only the selection and what is under it. A burst fires for the selection alone");
}

void drawEmission(Rows<ParticleEmitter>& c) {
    c.section("Emission", true, [&] {
        c.row<&ParticleEmitter::emitting>();
        c.row<&ParticleEmitter::rate>("%.1f /s");
        c.row<&ParticleEmitter::ratePerMeter>("%.1f /m");
        c.row<&ParticleEmitter::burst>();
        if (c.value().burst > 0) c.row<&ParticleEmitter::burstOnStart>();
        c.row<&ParticleEmitter::destroyWhenSpent>();
    });
}

void drawShape(Rows<ParticleEmitter>& c) {
    const ParticleEmitter& e = c.value();
    c.section("Shape", false, [&] {
        c.row<&ParticleEmitter::shape>();
        if (e.shape == EmitShape::Box)        c.row<&ParticleEmitter::halfExtents>("%.2f m");
        else if (e.shape != EmitShape::Point) c.row<&ParticleEmitter::radius>("%.2f m");
        if (e.shape == EmitShape::Cone || e.shape == EmitShape::Box) c.angle<&ParticleEmitter::angle>();
        if (e.shape != EmitShape::Point) c.row<&ParticleEmitter::fromSurface>();
    });
}

void drawMotion(Rows<ParticleEmitter>& c) {
    const ParticleEmitter& e = c.value();
    c.section("Motion", false, [&] {
        c.row<&ParticleEmitter::lifetime>("%.2f s");
        c.row<&ParticleEmitter::speed>("%.2f m/s");
        c.row<&ParticleEmitter::inheritVelocity>();
        c.row<&ParticleEmitter::follow>();
        c.row<&ParticleEmitter::acceleration>();
        c.row<&ParticleEmitter::drag>("%.2f /s");
        ImGui::BeginDisabled(e.drag <= 0.0f);
        c.row<&ParticleEmitter::wind>();
        ImGui::EndDisabled();
        c.row<&ParticleEmitter::turbulence>();
        if (e.turbulence > 0.0f) c.row<&ParticleEmitter::turbulenceScale>("%.2f m");
    });
}

void drawLook(Rows<ParticleEmitter>& c) {
    const ParticleEmitter& e = c.value();
    // Only a billboard has a rotation.
    const bool turns = e.render == ParticleRender::Billboard;
    const bool strip = e.render == ParticleRender::Trail;
    c.section("Look", true, [&] {
        c.row<&ParticleEmitter::blend>();
        c.row<&ParticleEmitter::size>("%.3f m");
        c.row<&ParticleEmitter::sizeOverLife>();
        c.row<&ParticleEmitter::color>();
        if (e.blend == ParticleBlend::Distortion) {
            c.note(Note::Info, "Its alpha over its life fades its bend; the color is unread.");
            c.row<&ParticleEmitter::distortion>("%.3f");
        } else {
            c.row<&ParticleEmitter::intensity>();
        }
        if (e.blend == ParticleBlend::Alpha) c.row<&ParticleEmitter::emission>();
        if (turns) {
            c.angle<&ParticleEmitter::rotation>("%.0f deg");
            c.angle<&ParticleEmitter::spin>("%.0f deg/s");
        }
        c.row<&ParticleEmitter::texture>();
        if (!e.texture) {
            c.row<&ParticleEmitter::softness>();
        } else if (!strip) {
            c.row<&ParticleEmitter::sheetColumns>();
            c.row<&ParticleEmitter::sheetRows>();
            if (sheetFrames(e) > 1) {
                c.row<&ParticleEmitter::sheetFps>("%.1f");
                c.row<&ParticleEmitter::randomFrame>();
                c.row<&ParticleEmitter::sheetBlend>();
            }
        }
        if (e.blend == ParticleBlend::Alpha && !strip) c.row<&ParticleEmitter::normalMap>();
    });
}

void drawRendering(Rows<ParticleEmitter>& c) {
    const ParticleEmitter& e = c.value();
    const bool strip = e.render == ParticleRender::Trail;
    c.section("Draw", false, [&] {
        c.row<&ParticleEmitter::render>();
        if (e.render == ParticleRender::Stretched) c.row<&ParticleEmitter::stretch>("%.3f s");
        if (strip) c.row<&ParticleEmitter::trailLength>("%.2f s");
        c.row<&ParticleEmitter::seenBy>();
    });
}

void drawCollision(Rows<ParticleEmitter>& c) {
    const ParticleEmitter& e = c.value();
    c.section("Collision", false, [&] {
        c.row<&ParticleEmitter::collide>();
        if (e.collide) {
            c.row<&ParticleEmitter::bounce>();
            c.row<&ParticleEmitter::lifeLostOnHit>();
        }
    });
}

void drawLight(Rows<ParticleEmitter>& c) {
    const ParticleEmitter& e = c.value();
    c.section("Light", false, [&] {
        c.row<&ParticleEmitter::lightIntensity>("%.1f");
        if (e.lightIntensity > 0.0f) {
            c.row<&ParticleEmitter::lightColor>();
            c.row<&ParticleEmitter::lightRadius>("%.1f m");
        }
    });
}

} // namespace

CardInfo cardInfo(Tag<Decal>) {
    return {"Decal", AddSection::Effect, "A material laid onto what lies in its box", EditorIcon::Decal};
}

void drawCard(Rows<Decal>& c, CardContext&) {
    c.row<&Decal::material>();
    if (!c.value().material) cardNote(Note::Danger, "No material: this projects nothing.");
    c.row<&Decal::color>();
    c.row<&Decal::angleFade>();
    c.row<&Decal::strength>();
    c.row<&Decal::landsOn>();
}

CardInfo cardInfo(Tag<ParticleEmitter>) {
    const char* hint = "Sparks, smoke, fire: particles it spawns";
    return {"Particle Emitter", AddSection::Effect, hint, EditorIcon::Particle};
}

void drawCard(Rows<ParticleEmitter>& c, CardContext& card) {
    if (!card.ec.play.isPlaying()) drawEffectPreviewControls(card.state().document.effects);
    drawEmission(c);
    drawShape(c);
    drawMotion(c);
    drawLook(c);
    drawRendering(c);
    drawCollision(c);
    drawLight(c);
    const LiveParticles::Pool* live = card.ec.frame.particles
        ? card.ec.frame.particles->poolOf(card.id)
        : nullptr;
    ImGui::TextDisabled("Live: %d particle(s).", live ? static_cast<int>(live->particles.size()) : 0);
}

VKM_COMPONENT_CARD(Decal)
VKM_COMPONENT_CARD(ParticleEmitter)

} // namespace Vkm::Engine
