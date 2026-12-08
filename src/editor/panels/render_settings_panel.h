#pragma once

#include "ui/file_picker.h"
#include "io/project/render_settings.h"

namespace Vkm::Engine {

template <typename T>
class Rows;

struct EditorContext;

/**
 * @brief The Render Settings panel.
 *
 * It edits the project's RenderSettings, or the game's during a play session.
 *
 * Edits are undo steps, applied at once (editSettings), and File > Save writes the project's.
 *
 * A quality tier can be previewed over the project's settings, which cannot be edited then.
 */
class RenderSettingsPanel {
    public:
        RenderSettingsPanel() = default;
        ~RenderSettingsPanel() = default;

        RenderSettingsPanel(const RenderSettingsPanel& other) = delete;
        RenderSettingsPanel& operator=(const RenderSettingsPanel& other) = delete;

        RenderSettingsPanel(RenderSettingsPanel && other) = delete;
        RenderSettingsPanel& operator=(RenderSettingsPanel && other) = delete;

    public:
        /**
         * @brief Draw the content of the panel into the current window.
         *
         * @param ec      The settings of its project or game are edited.
         * @param playing Whether a play session runs.
         */
        void draw(EditorContext& ec, bool playing);

    private:
        /// Draw the Preview Tier row, which picks the tier to preview, or none.
        void drawPreview(EditorContext& ec, bool playing);

        /// Draw the rows for the color grading table and its strength.
        void drawGrading(EditorContext& ec, Rows<RenderSettings>& rows);

        /// Draw the Output card.
        void drawOutput(EditorContext& ec, Rows<RenderSettings>& rows);

        /// Draw the Reset to Defaults button and the dialog that confirms it.
        void drawReset(RenderSettings& settings);

    private:
        bool       m_confirmReset = false;  ///< Whether the dialog is open.
        FilePicker m_gradingPicker;         ///< Picks the file of RenderSettings::gradingLut.
};

} // namespace Vkm::Engine
