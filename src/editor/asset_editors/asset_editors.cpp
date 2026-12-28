#include "asset_editors/asset_editors.h"

#include <algorithm>
#include <cstdio>
#include <memory>
#include <string>

#include <imgui.h>
#include <imgui_internal.h>

#include "actions/asset_users.h"
#include "asset_editors/asset_editor.h"
#include "asset_editors/clip_viewer.h"
#include "asset_editors/material_editor.h"
#include "asset_editors/mesh_editor.h"
#include "asset_editors/texture_viewer.h"
#include "asset_labels.h"
#include "core/frame_context.h"
#include "ecs/scene.h"
#include "editor_state.h"
#include "overlays/overlay_strip.h"
#include "preview/preview_cache.h"
#include "resource/resource_manager.h"
#include "ui/editor_context.h"
#include "ui/editor_dialogs.h"
#include "ui/style/editor_icons.h"
#include "ui/style/editor_style.h"
#include "ui/style/editor_tips.h"
#include "ui/widgets/surfaces.h"
#include "ui/widgets/text_lines.h"

namespace Vkm::Engine {

namespace {

constexpr float WINDOW_WIDTH  = 880.0f;  ///< The size that the window first opens with, in design pixels.
constexpr float WINDOW_HEIGHT = 560.0f;

template <typename Editor>
std::unique_ptr<AssetEditor> makeEditor(StorageIndex key) {
    return std::make_unique<Editor>(key);
}

struct EditorKind {
    AssetType type;
    std::unique_ptr<AssetEditor> (*make)(StorageIndex key);
};

constexpr EditorKind EDITOR_KINDS[] = {
    {AssetType::Mesh,          &makeEditor<MeshEditor>},
    {AssetType::Texture,       &makeEditor<TextureViewer>},
    {AssetType::Material,      &makeEditor<MaterialEditor>},
    {AssetType::AnimationClip, &makeEditor<ClipViewer>},
};

const EditorKind* editorKind(AssetType type) {
    for (const EditorKind& kind : EDITOR_KINDS) {
        if (kind.type == type) return &kind;
    }
    return nullptr;
}

uint64_t viewportOf(const AssetEditor& editor) {
    return PreviewCache::viewportKey(editor.type(), editor.key());
}

} // namespace

void AssetEditor::drawUsedBy(EditorContext& ec, ImVec2 min, ImVec2 max) {
    const unsigned users = ec.assetUsers.of(ec, m_type).entitiesUsing(m_key.index);
    char usedBy[40];
    if (users == 0) {
        std::snprintf(usedBy, sizeof(usedBy), "No entity uses it");
    } else {
        std::snprintf(usedBy, sizeof(usedBy), "Used by %u %s", users, users == 1 ? "entity" : "entities");
    }
    // Level with the shape buttons of a material's tab.
    const float pad   = EditorStyle::px(EditorStyle::PAD);
    const float plate = ImGui::GetFrameHeight() + 2.0f * OverlayStrip::pad();
    const float midY  = max.y - pad - plate * 0.5f;
    EditorStyle::pushCaptionFont();
    const ImVec2 words = ImGui::CalcTextSize(usedBy);
    const ImVec2 from(std::max(min.x + pad, max.x - pad - words.x), midY - words.y * 0.5f);
    const ImU32 ink = ImGui::GetColorU32(EditorStyle::TEXT_SECONDARY);
    ImGui::GetWindowDrawList()->AddText(from, ink, usedBy);
    ImGui::PopFont();
}

AssetEditors::AssetEditors()  = default;
AssetEditors::~AssetEditors() = default;

bool AssetEditors::opens(AssetType type) {
    return editorKind(type) != nullptr;
}

bool AssetEditors::open(AssetType type, StorageIndex key, const ResourceManager& resources) {
    const auto same = [&](const Tab& tab) {
        return tab.editor->type() == type && tab.editor->key() == key;
    };
    const auto it = std::find_if(m_open.begin(), m_open.end(), same);
    if (it != m_open.end()) {
        m_shown = static_cast<size_t>(it - m_open.begin());
        return true;
    }
    const EditorKind* kind = editorKind(type);
    if (!kind) return false;
    std::unique_ptr<AssetEditor> made = kind->make(key);
    if (!made->asset(resources)) return false;
    m_open.push_back(Tab{std::move(made), {}, {}});
    m_shown = m_open.size() - 1;
    return true;
}

void AssetEditors::close(EditorContext& ec, size_t i) {
    ec.previews.evict(viewportOf(*m_open[i].editor));
    if (m_drawn == m_open[i].editor.get()) m_drawn = nullptr;
    m_open.erase(m_open.begin() + static_cast<std::ptrdiff_t>(i));
    // The tab after the closed one is shown, or the one before it when there is none.
    if (m_shown > i || (m_shown == i && i == m_open.size())) m_shown = m_shown > 0 ? m_shown - 1 : 0;
}

void AssetEditors::draw(EditorContext& ec, bool forward) {
    followAssets(ec);
    if (m_open.empty()) return;

    Closing closing;
    if (beginWindow(forward)) {
        m_docked = ImGui::IsWindowDocked();
        closing  = drawTabs();
        // Only the shown tab keeps the picture of its viewport.
        AssetEditor& shown = *m_open[m_shown].editor;
        if (m_drawn && m_drawn != &shown) ec.previews.evict(viewportOf(*m_drawn));
        m_drawn = &shown;
        const float pad = EditorStyle::px(EditorStyle::PAD);
        ImGui::Dummy(ImVec2(0.0f, pad - ImGui::GetStyle().ItemSpacing.y));
        const ImGuiWindowFlags still = ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;
        if (ImGui::BeginChild("##shown", ImVec2(0.0f, -pad), ImGuiChildFlags_None, still)) shown.draw(ec);
        ImGui::EndChild();
    }
    ImGui::End();

    if (closing.all) {
        for (size_t i = m_open.size(); i-- > 0;) close(ec, i);
    } else if (closing.one) {
        close(ec, *closing.one);
    }
}

void AssetEditors::followAssets(EditorContext& ec) {
    for (size_t i = m_open.size(); i-- > 0;) {
        const Resource* asset = m_open[i].editor->asset(ec.frame.resources);
        if (!asset) {
            close(ec, i);
        } else if (m_open[i].name != asset->name()) {
            m_open[i].name    = asset->name();
            m_open[i].caption = assetCaption(m_open[i].name);
        }
    }
}

bool AssetEditors::beginWindow(bool forward) {
    // The part after ### is the window's id, and the part before it is its title.
    char title[160];
    std::snprintf(title, sizeof(title), "%s%s", m_open[m_shown].caption.c_str(), WINDOW);
    const ImVec2 size(EditorStyle::px(WINDOW_WIDTH), EditorStyle::px(WINDOW_HEIGHT));
    const ImVec2 middle = ImGui::GetMainViewport()->GetCenter();
    ImGui::SetNextWindowPos(middle, ImGuiCond_FirstUseEver, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(size, ImGuiCond_FirstUseEver);
    // Docked alone, the window's own strip replaces ImGui's tab bar.
    ImGuiWindowClass alone;
    alone.DockNodeFlagsOverrideSet = ImGuiDockNodeFlags_AutoHideTabBar;
    ImGui::SetNextWindowClass(&alone);
    if (forward) ImGui::SetNextWindowFocus();
    // While the window floats, only its strip moves it.
    ImGuiWindowFlags flags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse
        | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;
    if (!m_docked && !m_onStrip) flags |= ImGuiWindowFlags_NoMove;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(EditorStyle::px(EditorStyle::GUTTER), 0.0f));
    // Hides the button that ImGui draws in the corner when the tab bar is hidden.
    for (const ImGuiCol shade : {ImGuiCol_Button, ImGuiCol_ButtonHovered, ImGuiCol_ButtonActive}) {
        ImGui::PushStyleColor(shade, EditorStyle::CLEAR);
    }
    const bool showing = beginTitledWindow(title, nullptr, flags);
    ImGui::PopStyleColor(3);
    ImGui::PopStyleVar();
    return showing;
}

AssetEditors::Closing AssetEditors::drawTabs() {
    Closing closing;
    const ImVec2 at    = ImGui::GetCursorScreenPos();
    const float  right = at.x + ImGui::GetContentRegionAvail().x;
    TabStrip     strip;
    strip.top    = at.y;
    strip.bottom = strip.top + EditorStyle::px(EditorStyle::TAB_STRIP);
    strip.midY   = (strip.top + strip.bottom) * 0.5f;
    strip.button = ImGui::GetFrameHeight();
    // Drawn before the tabs, so that a tab takes the pointer where it covers the handle.
    drawStripHandle(right - at.x, strip.bottom - strip.top);

    ImGui::SetCursorScreenPos(ImVec2(right - strip.button, strip.midY - strip.button * 0.5f));
    ImGui::PushStyleColor(ImGuiCol_Button, EditorStyle::CLEAR);
    closing.all = iconButton("closeAll", EditorIcon::Cross, "Close every asset", strip.button);
    EditorStyle::pushHeadingFont();
    fitCaptions(strip, at.x, right);
    float x = at.x;
    for (size_t i = 0; i < m_open.size(); ++i) x = drawTab(i, x, strip, closing);
    ImGui::PopFont();
    ImGui::PopStyleColor();

    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImU32 hairline = ImGui::GetColorU32(EditorStyle::HAIRLINE);
    const float edge  = ImGui::GetWindowPos().x;
    const float under = strip.bottom - 0.5f;
    dl->AddLine(ImVec2(edge, under), ImVec2(edge + ImGui::GetWindowWidth(), under), hairline);
    ImGui::SetCursorScreenPos(ImVec2(at.x, strip.bottom));
    ImGui::Dummy(ImVec2(0.0f, 0.0f));
    return closing;
}

void AssetEditors::drawStripHandle(float width, float height) {
    ImGui::SetNextItemAllowOverlap();
    ImGui::InvisibleButton("##strip", ImVec2(width, height));
    m_onStrip = ImGui::IsItemHovered();
    if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
        ImGuiWindow*   window = ImGui::GetCurrentWindow();
        ImGuiDockNode* node   = window->DockIsActive ? window->DockNode : nullptr;
        // Docked beside other panels, the window is moved by its tab there.
        if (!node || node->Windows.Size == 1) ImGui::StartMouseMovingWindowOrNode(window, node, true);
    }
}

void AssetEditors::fitCaptions(TabStrip& strip, float left, float right) const {
    strip.side = ImGui::GetFontSize();
    strip.pad  = EditorStyle::px(EditorStyle::PAD);
    strip.gap  = EditorStyle::px(EditorStyle::TIGHT);
    strip.bare = strip.pad + strip.side + strip.gap + strip.gap + strip.side + strip.pad;
    const auto count = static_cast<float>(m_open.size());
    float natural    = 0.0f;
    for (const Tab& tab : m_open) natural += ImGui::CalcTextSize(tab.caption.c_str()).x;
    const float room = right - strip.button - strip.gap - left - count * (strip.bare + strip.gap);
    strip.most = natural > room ? std::max(room / count, strip.side) : natural;
}

float AssetEditors::drawTab(size_t i, float x, const TabStrip& strip, Closing& closing) {
    ImDrawList* dl     = ImGui::GetWindowDrawList();
    const Tab& tab     = m_open[i];
    const bool isShown = i == m_shown;
    const float words  = std::min(ImGui::CalcTextSize(tab.caption.c_str()).x, strip.most);
    const ImVec2 min(x, strip.midY - strip.button * 0.5f);
    const ImVec2 max(x + strip.bare + words, strip.midY + strip.button * 0.5f);
    ImGui::PushID(static_cast<int>(i));

    // Drawn before the cross, so that the cross takes the clicks on it.
    ImGui::SetCursorScreenPos(min);
    ImGui::SetNextItemAllowOverlap();
    if (ImGui::InvisibleButton("##tab", ImVec2(max.x - min.x, max.y - min.y))) m_shown = i;
    if (ImGui::IsItemHovered() && ImGui::IsMouseReleased(ImGuiMouseButton_Middle)) closing.one = i;
    itemTip("%s", tab.name.c_str());
    // IsItemHovered() would be false while the pointer is on the cross.
    const bool over = ImGui::IsWindowHovered() && ImGui::IsMouseHoveringRect(min, max);
    if (isShown || over) tabPill(dl, ImVec2(min.x, strip.top), ImVec2(max.x, strip.bottom), isShown);

    const float side     = strip.side;
    const ImU32 glyphInk = ImGui::GetColorU32(isShown ? EditorStyle::ACCENT : EditorStyle::TEXT_LABEL);
    const ImVec2 glyphAt(x + strip.pad + side * 0.5f, strip.midY);
    drawEditorIcon(dl, assetIcon(tab.editor->type()), glyphAt, side * 0.42f, glyphInk);
    const ImVec2 text(x + strip.pad + side + strip.gap, strip.midY - side * 0.5f);
    const ImU32 ink = ImGui::GetColorU32(isShown ? EditorStyle::TEXT : EditorStyle::TEXT_LABEL);
    if (words < ImGui::CalcTextSize(tab.caption.c_str()).x) {
        dl->AddText(text, ink, elidedLine(tab.caption.c_str(), words).c_str());
    } else {
        dl->AddText(text, ink, tab.caption.c_str());
    }

    ImGui::SetCursorScreenPos(ImVec2(max.x - strip.pad - side, strip.midY - side * 0.5f));
    if (iconButton("close", EditorIcon::Cross, "Close", side)) closing.one = i;
    ImGui::PopID();
    return max.x + strip.gap;
}

} // namespace Vkm::Engine
