#pragma once

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/container/storage_index.h"
#include "resource/asset_type.h"

namespace Vkm::Engine {

struct EditorContext;
class AssetEditor;
class ResourceManager;

/**
 * @brief The open asset editors, a tab each in one window.
 */
class AssetEditors {
    public:
        static constexpr const char* WINDOW = "###Asset Window";  ///< The window's id. imgui.ini keeps its place under it.

    public:
        AssetEditors();
        ~AssetEditors();

        AssetEditors(const AssetEditors& other) = delete;
        AssetEditors& operator=(const AssetEditors& other) = delete;

        AssetEditors(AssetEditors && other) = delete;
        AssetEditors& operator=(AssetEditors && other) = delete;

    public:
        /**
         * @brief Whether assets of @p type have an editor.
         *
         * @param type The kind.
         * @return True when they have one.
         */
        static bool opens(AssetType type);

        /**
         * @brief Open an asset in a tab, and show that tab.
         *
         * @param type      The asset's kind. Nothing happens for one that opens() refuses.
         * @param key       The asset handle's key. Nothing happens for an asset that is not loaded.
         * @param resources Holds the asset.
         * @return Whether the asset's tab is now the shown one.
         */
        bool open(AssetType type, StorageIndex key, const ResourceManager& resources);

        /**
         * @brief Draw the window, and close the tabs that the user closed or whose asset is gone.
         *
         * @param ec      The frame.
         * @param forward Whether to bring the window to the front.
         */
        void draw(EditorContext& ec, bool forward);

    public:
        /// The number of open assets.
        size_t tabs() const { return m_open.size(); }

        /// The editor in the shown tab, or null while nothing is open.
        const AssetEditor* shown() const { return m_open.empty() ? nullptr : m_open[m_shown].editor.get(); }

    private:
        /// An open asset.
        struct Tab {
            std::unique_ptr<AssetEditor> editor;
            std::string                  name;     ///< The asset's name when the caption was made.
            std::string                  caption;  ///< The text on the tab.
        };

        /// What the user asked to close this frame.
        struct Closing {
            std::optional<size_t> one;          ///< The tab closed by its cross or a middle click.
            bool                  all = false;  ///< Whether the window's cross was clicked.
        };

        /// The measures of the strip of tabs, in screen pixels.
        struct TabStrip {
            float top    = 0.0f;
            float bottom = 0.0f;
            float midY   = 0.0f;
            float button = 0.0f;  ///< The side of the cross that closes every tab.
            float side   = 0.0f;  ///< The side of a tab's icon and of its cross.
            float pad    = 0.0f;  ///< The space between a tab's ends and its icon or cross.
            float gap    = 0.0f;  ///< The space between the parts of a tab, and between tabs.
            float bare   = 0.0f;  ///< The width of a tab without its caption.
            float most   = 0.0f;  ///< The widest that a caption is drawn.
        };

    private:
        /**
         * @brief Draw the strip of tabs.
         *
         * Nothing is closed here, because the shown editor still draws in the window.
         *
         * @return What to close, once the window has ended.
         */
        Closing drawTabs();

        /// Close each tab whose asset is gone, and make the caption of a renamed asset again.
        void followAssets(EditorContext& ec);

        /**
         * @brief Begin the window, titled with the shown asset's caption.
         *
         * @param forward Whether to bring the window to the front.
         * @return Whether the window is visible.
         */
        bool beginWindow(bool forward);

        /**
         * @brief Make the free space of the strip the handle that moves the window.
         *
         * @param width  The strip's width from the cursor.
         * @param height The strip's height.
         */
        void drawStripHandle(float width, float height);

        /**
         * @brief Work out the measures of the tabs.
         *
         * When they do not all fit, the captions share the space.
         *
         * @param strip Its top, bottom and button are set. The rest is written, for the current font.
         * @param left  The strip's left end.
         * @param right The strip's right end.
         */
        void fitCaptions(TabStrip& strip, float left, float right) const;

        /**
         * @brief Draw a tab.
         *
         * A click on it shows it.
         *
         * @param i       Index into m_open.
         * @param x       The tab's left end.
         * @param strip   The measures of the strip.
         * @param closing Receives the tab when it is closed.
         * @return The left end of the next tab.
         */
        float drawTab(size_t i, float x, const TabStrip& strip, Closing& closing);

        /**
         * @brief Close a tab and drop its picture.
         *
         * When it was the shown one, show the tab beside it.
         *
         * @param ec The frame.
         * @param i  Index into m_open.
         */
        void close(EditorContext& ec, size_t i);

    private:
        std::vector<Tab>   m_open;               ///< In the order they were opened.
        size_t             m_shown   = 0;        ///< Index into m_open of the shown tab.
        const AssetEditor* m_drawn   = nullptr;  ///< The editor that was shown last frame.
        bool               m_docked  = false;    ///< Whether the window was docked last frame.
        bool               m_onStrip = false;    ///< Whether the pointer was on the free space of the strip last frame.
};

} // namespace Vkm::Engine
