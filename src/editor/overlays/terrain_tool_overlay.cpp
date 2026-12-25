#include "overlays/terrain_tool_overlay.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>

#include <imgui.h>
#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include "system/terrain/terrain_brush.h"
#include "undo/asset_commands.h"
#include "core/frame_context.h"
#include "ecs/component/scene/transform.h"
#include "ecs/component/scene/world_transform.h"
#include "ecs/component/landscape/terrain.h"
#include "ecs/scene.h"
#include "ui/editor_context.h"
#include "editor_state.h"
#include "ui/editor_keys.h"
#include "overlays/viewport_projection.h"
#include "resource/resource_manager.h"
#include "core/frame/visibility.h"
#include "ui/style/editor_style.h"

#include "terrain_tool.h"
#include "overlays/viewport_notices.h"

namespace Vkm::Engine {

namespace {

constexpr float RAISE_RATE  = 0.5f;     ///< Of Raise at full strength, in the middle of the brush: meters a second for each meter of the brush's radius.
constexpr float BLEND_RATE  = 4.0f;     ///< Of Smooth, Flatten, Paint and Plants at full strength: the share of the way they go each second.

constexpr int   RIM_SEGMENTS = 64;
constexpr float RIM_WIDTH    = 2.0f;  ///< In design pixels.
constexpr float AIM_RADIUS   = 2.5f;  ///< Of the dot at the point under the pointer, in design pixels.

const char* strokeLabel(TerrainTool tool) {
    switch (tool) {
        case TerrainTool::Raise:   return "Raise Terrain";
        case TerrainTool::Lower:   return "Lower Terrain";
        case TerrainTool::Smooth:  return "Smooth Terrain";
        case TerrainTool::Flatten: return "Flatten Terrain";
        case TerrainTool::Paint:   return "Paint Terrain";
        case TerrainTool::Plants:  return "Grow Plants";
        case TerrainTool::None:
        case TerrainTool::Count:   break;
    }
    return "Terrain Stroke";
}

struct BrushSpot {
    const TerrainAsset& terrain;
    glm::mat4           model;
    glm::vec3           at;
};

void drawRim(const EditorContext& ec, const BrushSpot& spot, float radius, ImU32 color) {
    const glm::mat4& viewProj = ec.frame.visibility->camera.viewProjection;
    const glm::vec2  center(spot.at.x, spot.at.z);
    ImDrawList* dl    = ImGui::GetWindowDrawList();
    const float width = EditorStyle::px(RIM_WIDTH);
    ImVec2 last;
    bool lastShown = false;
    for (int k = 0; k <= RIM_SEGMENTS; ++k) {
        const float turn   = glm::two_pi<float>() * static_cast<float>(k % RIM_SEGMENTS) / RIM_SEGMENTS;
        const glm::vec2 xz = center + radius * glm::vec2(std::cos(turn), std::sin(turn));
        const glm::vec3 point(spot.model * glm::vec4(xz.x, spot.terrain.heightAt(xz.x, xz.y), xz.y, 1.0f));
        ImVec2 at;
        const bool shown = projectToViewport(viewProj, point, ec.viewportPos, ec.viewportSize, at);
        if (shown && lastShown) dl->AddLine(last, at, color, width);
        last      = at;
        lastShown = shown;
    }
}

bool pointedAt(
    const EditorContext& ec,
    const TerrainAsset& terrain,
    const glm::mat4& model,
    bool stroking,
    glm::vec3& at
) {
    const glm::mat4 toLocal = glm::inverse(model);
    const Math::Ray ray     = viewportRay(
        ec.frame.visibility->camera.invView,
        ec.frame.visibility->camera.invProjection,
        ImGui::GetMousePos(),
        ec.viewportPos,
        ec.viewportSize
    );
    const glm::vec3 origin    = glm::vec3(toLocal * glm::vec4(ray.origin, 1.0f));
    const glm::vec3 direction = glm::normalize(glm::mat3(toLocal) * ray.direction);
    float t = 0.0f;
    const float reach = ec.frame.visibility->camera.zFar;
    const bool overScene = ec.input.pointer == PointerOwner::Scene || stroking;
    if (!overScene || !TerrainBrush::hit(terrain, origin, direction, reach, t)) return false;
    at = origin + direction * t;
    return true;
}

// Not with DebugDraw, which has already collected this frame's lines.
void drawBrush(const EditorContext& ec, const BrushSpot& spot, bool invert) {
    const TerrainToolSettings& brush = ec.state.shell.terrainTool;
    const bool invertible = brush.tool == TerrainTool::Raise || brush.tool == TerrainTool::Lower
        || brush.tool == TerrainTool::Plants;
    const ImU32 color = invert && invertible
        ? ImGui::GetColorU32(EditorStyle::WARNING)
        : EditorStyle::HIGHLIGHT_U32;
    drawRim(ec, spot, brush.radius, color);
    // A fainter rim marks the core, inside which the brush works at full strength.
    if (brush.hardness > 0.0f && brush.hardness < 1.0f) {
        ImVec4 faint = ImGui::ColorConvertU32ToFloat4(color);
        faint.w *= 0.5f;
        const float core = brush.radius * brush.hardness;
        drawRim(ec, spot, core, ImGui::ColorConvertFloat4ToU32(faint));
    }
    const glm::mat4& viewProj = ec.frame.visibility->camera.viewProjection;
    const glm::vec3  aimedAt(spot.model * glm::vec4(spot.at, 1.0f));
    ImVec2 aimed;
    if (projectToViewport(viewProj, aimedAt, ec.viewportPos, ec.viewportSize, aimed)) {
        ImGui::GetWindowDrawList()->AddCircleFilled(aimed, EditorStyle::px(AIM_RADIUS), color);
    }
}

GridRegion applyDab(
    TerrainAsset& terrain,
    TerrainToolSettings& brush,
    glm::vec3 at,
    bool invert,
    float flatten
) {
    const float dt = ImGui::GetIO().DeltaTime;
    TerrainBrush::Dab dab;
    dab.center   = {at.x, at.z};
    dab.radius   = brush.radius;
    dab.hardness = brush.hardness;
    dab.strength = std::min(brush.strength * BLEND_RATE * dt, 1.0f);
    switch (brush.tool) {
        case TerrainTool::Raise:
        case TerrainTool::Lower: {
            const bool up = (brush.tool == TerrainTool::Raise) != invert;
            const float meters = brush.strength * RAISE_RATE * brush.radius * dt;
            dab.strength = 1.0f;
            return TerrainBrush::raise(terrain, dab, up ? meters : -meters);
        }
        case TerrainTool::Smooth:  return TerrainBrush::smooth(terrain, dab);
        case TerrainTool::Flatten: return TerrainBrush::flatten(terrain, dab, flatten);
        case TerrainTool::Paint:   return TerrainBrush::paint(terrain, dab, brush.layer);
        case TerrainTool::Plants:
            // The chosen layer can be past the end, when it was chosen on another terrain or its Add was undone.
            if (!terrain.foliage.empty()) {
                const auto last = static_cast<uint32_t>(terrain.foliage.size() - 1);
                brush.foliage = std::min(brush.foliage, last);
            }
            return TerrainBrush::grow(terrain, dab, brush.foliage, invert ? 0.0f : 1.0f);
        case TerrainTool::None:
        case TerrainTool::Count:
            break;
    }
    return {};
}

} // namespace

bool TerrainToolOverlay::update(EditorContext& ec) {
    FrameContext& ctx   = ec.frame;
    EditorState&  state = ec.state;

    TerrainHandle  handle;
    const EntityId target = terrainToolApplies(ec) ? state.document.terrainTarget : EntityId{};
    if (target && ctx.visibility && ctx.visibility->hasCamera) {
        handle = ec.world().get<Terrain>(target).terrain;
    }
    // A stroke ends when the button is let go, and when the tool or the terrain changes.
    if (m_terrain && (m_terrain != handle || !ImGui::IsMouseDown(ImGuiMouseButton_Left))) finish(ec);
    if (!handle) return false;

    TerrainAsset& terrain = ctx.resources.edit(handle);
    const glm::mat4 model = terrainModel(ec.world(), target, ec.world().get<Transform>(target));
    TerrainToolSettings& brush = state.shell.terrainTool;
    const auto [least, greatest] = brushRadii(terrain);
    brush.radius = std::clamp(brush.radius, least, greatest);
    glm::vec3 at;
    if (!pointedAt(ec, terrain, model, stroking(), at)) return false;

    const bool invert = ImGui::GetIO().KeyShift;
    drawBrush(ec, {terrain, model, at}, invert);

    const bool clicked = ImGui::IsMouseClicked(ImGuiMouseButton_Left) && ec.input.clickPicks();
    // Takes the height under the cursor, for the strokes after it.
    if (clicked && !m_terrain && brush.tool == TerrainTool::Flatten && ImGui::GetIO().KeyCtrl) {
        brush.height      = at.y;
        brush.fixedHeight = true;
        return true;
    }
    if (clicked && !m_terrain) {
        state.document.commands.beginGesture();
        m_terrain = handle;
        m_before  = TerrainAsset(terrain);
        m_touched.clear();
        m_flatten = brush.fixedHeight ? brush.height : at.y;
        m_label   = strokeLabel(brush.tool);
    }
    if (!m_terrain) return false;

    const GridRegion touched = applyDab(terrain, brush, at, invert, m_flatten);
    if (!touched.empty()) {
        addApart(m_touched, touched);
        ctx.resources.commit(handle, touched);
    }
    return clicked;
}

void TerrainToolOverlay::showNotice(ViewportNotices& notices, const EditorContext& ec) const {
    if (!terrainToolApplies(ec)) return;
    const TerrainToolSettings& brush = ec.state.shell.terrainTool;
    const auto& keys = ec.state.person.prefs.keybinds;
    char line[256];
    snprintf(
        line,
        sizeof(line),
        "%s   %.1f m   \xc2\xb7   %s   \xc2\xb7   %s %s size   \xc2\xb7   %s puts it down",
        Reflect::enumName(brush.tool),
        brush.radius,
        terrainToolHint(brush.tool),
        keyLabel(keys.terrainBrushSmaller).buf,
        keyLabel(keys.terrainBrushLarger).buf,
        keyLabel(keys.deselect).buf
    );
    notices.show(ViewportNotices::Place::Head, {line});
}

void TerrainToolOverlay::finish(EditorContext& ec) {
    ResourceManager& resources = ec.frame.resources;
    if (!m_touched.empty() && resources.isAlive(m_terrain)) {
        using Patch = TerrainStrokeCommand::Patch;
        const TerrainAsset& now = resources.get(m_terrain);
        std::vector<TerrainStrokeCommand::Stroke> strokes;
        for (const GridRegion& region : m_touched) {
            strokes.push_back({region, Patch::cut(m_before, region), Patch::cut(now, region)});
        }
        ec.state.document.commands.push(
            std::make_unique<TerrainStrokeCommand>(resources, m_terrain, std::move(strokes), m_label)
        );
    }
    m_terrain = {};
    m_touched.clear();
    m_before = TerrainAsset{};
}

} // namespace Vkm::Engine
