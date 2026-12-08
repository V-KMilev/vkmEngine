#include "overlays/gizmo/entity_markers.h"

#include <limits>
#include <utility>

#include <imgui.h>
#include <glm/glm.hpp>

#include "base/math/aabb.h"
#include "base/math/ray.h"
#include "core/frame_context.h"
#include "core/frame/hidden_set.h"
#include "core/frame/visibility.h"
#include "debug/draw/debug_category.h"
#include "debug/draw/debug_palette.h"
#include "ecs/component/audio/audio_listener.h"
#include "ecs/component/audio/audio_source.h"
#include "ecs/component/effect/decal.h"
#include "ecs/component/effect/particle_emitter.h"
#include "ecs/component/light/irradiance_volume.h"
#include "ecs/component/light/light.h"
#include "ecs/component/light/reflection_probe.h"
#include "ecs/component/physics/joint.h"
#include "ecs/component/physics/joint_ends.h"
#include "ecs/component/render/camera.h"
#include "ecs/component/scene/transform.h"
#include "ecs/component/scene/world_transform.h"
#include "ecs/scene.h"
#include "ui/editor_context.h"
#include "editor_state.h"
#include "overlays/gizmo/click_target.h"
#include "overlays/gizmo/shown_kinds.h"
#include "resource/resource_manager.h"
#include "entity_labels.h"
#include "ui/style/editor_style.h"
#include "overlays/viewport_projection.h"

namespace Vkm::Engine {

namespace {

constexpr ImU32 MARKER_DISC_COL = IM_COL32(15, 15, 18, 180);  ///< The disc behind a glyph.

// In design pixels.
constexpr float MARKER_RADIUS = 8.0f;  ///< The radius that a glyph is drawn inside.
constexpr float HIT_MARGIN    = 1.0f;  ///< How much larger the radius of the disc is.
constexpr float RING_GAP      = 2.0f;  ///< Between a disc and the ring around a sound that plays.

const Math::AABB DECAL_BOX{glm::vec3(-0.5f), glm::vec3(0.5f)};  ///< What a decal's Transform places.

float markerRadius() { return EditorStyle::px(MARKER_RADIUS); }

ImU32 markerColor(const EditorContext& ec, EntityId id, DebugPalette::Color color) {
    return EditorStyle::paletteU32(
        ec.state.document.selection.contains(id) ? DebugPalette::HIGHLIGHT : color
    );
}

} // namespace

float entityMarkerHitRadius() {
    return markerRadius() + EditorStyle::px(HIT_MARGIN);
}

class EntityMarkers::View {
    public:
        explicit View(const EditorContext& ec) {
            const FrameContext& ctx = ec.frame;
            if (!ctx.visibility || !ctx.visibility->hasCamera) return;
            m_viewProj = ctx.visibility->camera.viewProjection;
            m_min      = ec.viewportPos;
            m_size     = ec.viewportSize;
            m_dl       = ImGui::GetWindowDrawList();
            m_dl->PushClipRect(m_min, ImVec2(m_min.x + m_size.x, m_min.y + m_size.y), true);
        }

        ~View() {
            if (m_dl) m_dl->PopClipRect();
        }

        View(const View& other) = delete;
        View& operator=(const View& other) = delete;

        View(View && other) = delete;
        View& operator=(View && other) = delete;

    public:
        bool valid() const { return m_dl != nullptr; }

        bool project(const glm::vec3& world, ImVec2& screen) const {
            return projectToViewport(m_viewProj, world, m_min, m_size, screen);
        }

        ImDrawList* drawList() const { return m_dl; }

    private:
        glm::mat4   m_viewProj{1.0f};
        ImVec2      m_min{0.0f, 0.0f};
        ImVec2      m_size{0.0f, 0.0f};
        ImDrawList* m_dl = nullptr;
};

void EntityMarkers::draw(const EditorContext& ec) {
    m_markers.clear();
    const View view(ec);
    if (!view.valid()) return;

    using Pass = void (EntityMarkers::*)(const EditorContext&, const View&);
    static constexpr std::pair<DebugCategory, Pass> PASSES[] = {
        {DebugCategory::Lights,    &EntityMarkers::markLights},
        {DebugCategory::Cameras,   &EntityMarkers::markCameras},
        {DebugCategory::Probes,    &EntityMarkers::markProbes},
        {DebugCategory::Effects,   &EntityMarkers::markEffects},
        {DebugCategory::Audio,     &EntityMarkers::markAudio},
        {DebugCategory::Colliders, &EntityMarkers::markJoints},
    };  ///< Each kind that has markers.
    const GizmoVisibility gizmos = displayedGizmos(ec.state.project.gizmos, ec.input.gameHasViewport());
    for (const auto& [category, pass] : PASSES) {
        if (shows(gizmos, category)) (this->*pass)(ec, view);
    }
}

void EntityMarkers::markEntity(
    const EditorContext& ec,
    const View& view,
    const Marker& marker,
    EditorIcon icon,
    ImU32 col
) {
    if (isHidden(ec.frame.hidden, marker.id)) return;
    ImDrawList* dl = view.drawList();
    dl->AddCircleFilled(marker.screen, entityMarkerHitRadius(), MARKER_DISC_COL, 16);
    drawEditorIcon(dl, icon, marker.screen, markerRadius() * 0.85f, col);
    if (pickable(ec.world(), marker.id, ec.state.document.lockedInView)) m_markers.push_back(marker);
}

void EntityMarkers::markLights(const EditorContext& ec, const View& view) {
    const Scene& scene = ec.world();
    scene.forEach<Light, Transform>([&](EntityId id, const Light& light, const Transform& tf) {
        const glm::vec3 pos = resolvedWorldPosition(scene, id, tf);
        ImVec2 sp;
        if (!view.project(pos, sp)) return;
        const ImU32 col = markerColor(ec, id, DebugPalette::ofLight(light.color));
        markEntity(ec, view, {id, sp, pos}, lightIcon(light.type), col);
    });
}

void EntityMarkers::markProbes(const EditorContext& ec, const View& view) {
    const Scene& scene = ec.world();
    const auto mark = [&](EntityId id, const Transform& tf, EditorIcon icon, DebugPalette::Color color) {
        const glm::vec3 pos = resolvedWorldPosition(scene, id, tf);
        ImVec2 sp;
        if (view.project(pos, sp)) markEntity(ec, view, {id, sp, pos}, icon, markerColor(ec, id, color));
    };
    const DebugPalette::Color probe = DebugPalette::of(DebugCategory::Probes);
    scene.forEach<ReflectionProbe, Transform>([&](EntityId id, const ReflectionProbe&, const Transform& tf) {
        mark(id, tf, EditorIcon::Probe, probe);
    });
    const auto markVolume = [&](EntityId id, const IrradianceVolume&, const Transform& tf) {
        mark(id, tf, EditorIcon::Volume, DebugPalette::IRRADIANCE_VOLUME);
    };
    scene.forEach<IrradianceVolume, Transform>(markVolume);
}

EntityId EntityMarkers::pointedDecal(const EditorContext& ec, const View& view) {
    if (!ec.input.clickPicks()) return {};
    const ImVec2 pointer = ImGui::GetMousePos();
    const CameraData& camera = ec.frame.visibility->camera;
    const Math::Ray ray = viewportRay(
        camera.invView,
        camera.invProjection,
        pointer,
        ec.viewportPos,
        ec.viewportSize
    );
    const Scene& scene = ec.world();
    EntityId nearest{};
    float least = std::numeric_limits<float>::max();
    scene.forEach<Decal, Transform>([&](EntityId id, const Decal&, const Transform& tf) {
        if (isHidden(ec.frame.hidden, id) || !pickable(scene, id, ec.state.document.lockedInView)) return;
        const glm::mat4 model   = resolvedWorldMatrix(scene, id, tf);
        const glm::mat4 toLocal = glm::inverse(model);
        const glm::vec3 from(toLocal * glm::vec4(ray.origin, 1.0f));
        const glm::vec3 along(toLocal * glm::vec4(ray.direction, 0.0f));
        float  t;
        ImVec2 middle;
        if (!Math::rayIntersectsAABB(from, 1.0f / along, DECAL_BOX, t)) return;
        if (!view.project(glm::vec3(model[3]), middle)) return;
        const float dx   = middle.x - pointer.x;
        const float dy   = middle.y - pointer.y;
        const float away = dx * dx + dy * dy;
        if (away >= least) return;
        least   = away;
        nearest = id;
    });
    return nearest;
}

void EntityMarkers::markEffects(const EditorContext& ec, const View& view) {
    const Scene& scene = ec.world();
    const auto mark = [&](EntityId id, const Transform& tf, EditorIcon icon, DebugPalette::Color color) {
        const glm::vec3 pos = resolvedWorldPosition(scene, id, tf);
        ImVec2 sp;
        if (view.project(pos, sp)) markEntity(ec, view, {id, sp, pos}, icon, markerColor(ec, id, color));
    };
    const EntityId   pointed  = pointedDecal(ec, view);
    const Selection& selected = ec.state.document.selection;
    scene.forEach<Decal, Transform>([&](EntityId id, const Decal& decal, const Transform& tf) {
        const bool seen = decal.material && ec.frame.resources.isAlive(decal.material) && decal.strength > 0.0f;
        if (seen && id != pointed && !selected.contains(id)) return;
        mark(id, tf, EditorIcon::Decal, DebugPalette::DECAL);
    });
    const DebugPalette::Color emitter = DebugPalette::of(DebugCategory::Effects);
    scene.forEach<ParticleEmitter, Transform>([&](EntityId id, const ParticleEmitter&, const Transform& tf) {
        mark(id, tf, EditorIcon::Particle, emitter);
    });
}

void EntityMarkers::markAudio(const EditorContext& ec, const View& view) {
    const Scene& scene = ec.world();
    const ResourceManager& resources = ec.frame.resources;
    const DebugPalette::Color audio = DebugPalette::of(DebugCategory::Audio);

    scene.forEach<AudioSource, Transform>([&](EntityId id, const AudioSource& source, const Transform& tf) {
        const glm::vec3 pos = resolvedWorldPosition(scene, id, tf);
        ImVec2 sp;
        if (!view.project(pos, sp)) return;
        const bool  armed = source.clip && resources.isAlive(source.clip);
        const ImU32 col   = markerColor(ec, id, armed ? audio : DebugPalette::QUIET_AUDIO);
        markEntity(ec, view, {id, sp, pos}, source.spatial ? EditorIcon::Audio : EditorIcon::Audio2D, col);
        if (source.playing) {
            const float ring = entityMarkerHitRadius() + EditorStyle::px(RING_GAP);
            view.drawList()->AddCircle(sp, ring, col, 0, EditorStyle::px(EditorStyle::MARK_LINE));
        }
    });

    const EntityId ear = findActiveListener(scene);
    const EntityId eye = ec.frame.visibility->cameraEntity;
    scene.forEach<AudioListener, Transform>([&](EntityId id, const AudioListener&, const Transform& tf) {
        // The viewer itself has no marker.
        if (id == eye) return;
        const glm::vec3 pos = resolvedWorldPosition(scene, id, tf);
        ImVec2 sp;
        if (!view.project(pos, sp)) return;
        const ImU32 col = markerColor(ec, id, id == ear ? audio : DebugPalette::QUIET_AUDIO);
        markEntity(ec, view, {id, sp, pos}, EditorIcon::Listener, col);
    });
}

void EntityMarkers::markCameras(const EditorContext& ec, const View& view) {
    const Scene& scene = ec.world();
    const DebugPalette::Color camera = DebugPalette::of(DebugCategory::Cameras);
    const EntityId eye = ec.frame.visibility->cameraEntity;
    scene.forEach<Camera, Transform>([&](EntityId id, const Camera&, const Transform& tf) {
        if (id == eye) return;
        const glm::vec3 pos = resolvedWorldPosition(scene, id, tf);
        ImVec2 sp;
        if (!view.project(pos, sp)) return;
        markEntity(ec, view, {id, sp, pos}, EditorIcon::Camera, markerColor(ec, id, camera));
    });
}

void EntityMarkers::markJoints(const EditorContext& ec, const View& view) {
    const Scene& scene = ec.world();
    const Selection& selected = ec.state.document.selection;
    scene.forEach<Joint, Transform>([&](EntityId id, const Joint& joint, const Transform& tf) {
        const bool  either = selected.contains(id) || (joint.connected && selected.contains(joint.connected));
        const ImU32 col    = EditorStyle::paletteU32(either ? DebugPalette::HIGHLIGHT : DebugPalette::JOINT);
        // At the joint's only end when it is off.
        const JointEnds ends = jointEnds(scene, id, joint, tf);
        const glm::vec3 at   = ends.other ? (ends.own + *ends.other) * 0.5f : ends.own;
        ImVec2 sp;
        if (view.project(at, sp)) markEntity(ec, view, {id, sp, at}, EditorIcon::Joint, col);
    });
}

} // namespace Vkm::Engine
