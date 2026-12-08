#pragma once

#include <imgui.h>

#include "base/container/storage_index.h"
#include "resource/asset_type.h"

#include "ui/style/editor_style.h"

namespace Vkm::Engine {

struct EditorContext;
class Resource;
class ResourceManager;

/// The editor of one asset, which fills a tab of the asset window.
class AssetEditor {
    public:
        /**
         * @brief An editor of an asset.
         *
         * @param type The asset's kind.
         * @param key  The asset handle's key.
         */
        AssetEditor(AssetType type, StorageIndex key)
            : m_type(type)
            , m_key(key)
        {}
        virtual ~AssetEditor() = default;

        AssetEditor(const AssetEditor& other) = delete;
        AssetEditor& operator=(const AssetEditor& other) = delete;

        AssetEditor(AssetEditor && other) = delete;
        AssetEditor& operator=(AssetEditor && other) = delete;

    public:
        /**
         * @brief The asset that is edited.
         *
         * @param resources Holds the asset.
         * @return The asset, or null once it is gone.
         */
        virtual const Resource* asset(const ResourceManager& resources) const = 0;

        /**
         * @brief Draw the content of the tab.
         *
         * Called only while asset() is not null.
         *
         * @param ec The frame.
         */
        virtual void draw(EditorContext& ec) = 0;

    public:
        AssetType    type() const { return m_type; }
        StorageIndex key() const { return m_key; }

    protected:
        /**
         * @brief Write at the foot of the picture how many entities use the asset.
         *
         * @param ec  The frame.
         * @param min The picture's top left corner, in screen pixels.
         * @param max Its bottom right corner.
         */
        void drawUsedBy(EditorContext& ec, ImVec2 min, ImVec2 max);

    private:
        AssetType    m_type;
        StorageIndex m_key;
};

/**
 * @brief Lay out a tab: @p view fills the left, and @p details is a column on the right.
 *
 * @param view    Draws the picture, in a child window that does not scroll.
 * @param details Draws the facts and the controls.
 */
template <typename View, typename Details>
void viewAndDetails(View&& view, Details&& details) {
    constexpr float DETAILS_WIDTH = 320.0f;  ///< The width of the details column, in design pixels.
    const float side    = EditorStyle::px(DETAILS_WIDTH);
    const float spacing = ImGui::GetStyle().ItemSpacing.x;
    const float wide    = ImGui::GetContentRegionAvail().x - side - spacing;
    const ImGuiWindowFlags still = ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;
    if (ImGui::BeginChild("##view", ImVec2(wide, 0.0f), ImGuiChildFlags_None, still)) view();
    ImGui::EndChild();
    ImGui::SameLine();
    if (ImGui::BeginChild("##details", ImVec2(0.0f, 0.0f))) details();
    ImGui::EndChild();
}

} // namespace Vkm::Engine
