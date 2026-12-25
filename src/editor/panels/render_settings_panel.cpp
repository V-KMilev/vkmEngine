#include "panels/render_settings_panel.h"

#include <algorithm>
#include <filesystem>
#include <optional>
#include <string>
#include <system_error>

#include <imgui.h>

#include "undo/settings_edit_command.h"

#include "base/reflect/enum_names.h"
#include "core/player_settings.h"
#include "core/system.h"
#include "editor_state.h"
#include "ui/style/editor_style.h"
#include "ui/editor_dialogs.h"
#include "ui/widgets/cards.h"
#include "ui/widgets/fields.h"
#include "ui/rows.h"
#include "ui/editor_context.h"
#include "session/project/project_controller.h"

#include "cook/import_settings.h"
#include "decoded_image.h"
#include "ecs/scene.h"
#include "io/asset/asset_folder.h"
#include "io/asset/asset_names.h"
#include "io/asset/engine_assets.h"
#include "io/project/project.h"
#include "io/project/roots.h"
#include "system/render/render_system.h"

namespace Vkm::Engine {

namespace {

// Returns whether the project has it now.
bool bringNeutralGrading(EditorState& state) {
    const std::string neutral(EngineImages::NEUTRAL_GRADING.name);
    std::error_code ec;
    if (std::filesystem::exists(AssetFolder::project().resolve(neutral), ec)) return true;
    if (!AssetFolder::project().copyFileFrom(AssetFolder::engine(), neutral)) {
        state.shell.toasts.push(
            ToastKind::Error,
            "Could not copy the engine's " + neutral + " into the project: the Console says why"
        );
        return false;
    }
    state.shell.toasts.push(ToastKind::Done, "Brought in " + neutral);
    return true;
}

// Nearest filtering and no mips. With others, the cook would compress it. Returns whether the image grades now.
bool readAsTable(const std::string& strip, EditorState& state) {
    const auto refuse = [&](const std::string& why) {
        state.shell.toasts.push(ToastKind::Error, why);
        return false;
    };
    const DecodedImage image = decodeImageRGBA(strip);
    if (RenderSettings::gradingLutSize(image.width, image.height) == 0) {
        return refuse(strip + " is not a strip of N squares N texels on a side, so it does not grade");
    }
    const std::filesystem::path file = AssetFolder::project().resolve(strip);
    ImportSettings settings = ImportSettings::of(file);
    if (settings.filter == TextureFilterOverride::Nearest && !settings.mips) return true;
    settings.filter = TextureFilterOverride::Nearest;
    settings.mips   = false;
    if (settings.writeFor(file)) return true;
    return refuse("Could not write the settings beside " + strip + ", so it does not grade: the Console says why");
}

bool anisotropyCombo(uint32_t& degree, uint32_t ceiling) {
    static const char* const LABELS[] = {"Off", "2x", "4x", "8x", "16x"};
    static const uint32_t DEGREES[] = {1, 2, 4, 8, 16};
    int offered = 1;
    while (offered < 5 && DEGREES[offered] <= ceiling) ++offered;
    // The highest offered degree that is not above the stored one, which is what the driver gives.
    int current = 0;
    for (int i = 0; i < offered; ++i) {
        if (DEGREES[i] <= degree) current = i;
    }
    if (!comboList("##v", &current, LABELS, offered)) return false;
    degree = DEGREES[current];
    return true;
}

void drawEffects(Rows<RenderSettings>& rows) {
    if (beginComponentCard("Effects", EditorIcon::None, true)) {
        rows.row<&RenderSettings::gtao>();
        rows.row<&RenderSettings::bloom>();
        rows.row<&RenderSettings::ssr>();
        ImGui::BeginDisabled(!rows.value().ssr);
        rows.row<&RenderSettings::ssrHalfResolution>();
        ImGui::EndDisabled();
        rows.rowWith<&RenderSettings::probeResolution>([](uint32_t& edge, const FieldInfo&, MixedParts) {
            static const char* const LABELS[] = {"128", "256", "512", "1024"};
            return valueCombo("##v", LABELS, RenderSettings::PROBE_RESOLUTIONS, &edge);
        });
        rows.row<&RenderSettings::occlusionCulling>();
    }
    endComponentCard();
}

void drawShadows(Rows<RenderSettings>& rows) {
    if (beginComponentCard("Shadows", EditorIcon::None, true)) {
        rows.rowWith<&RenderSettings::shadowResolution>([](uint32_t& texels, const FieldInfo&, MixedParts) {
            static const char* const LABELS[] = {"1024", "2048", "4096"};
            return valueCombo("##v", LABELS, RenderSettings::SHADOW_RESOLUTIONS, &texels);
        });
        rows.row<&RenderSettings::softShadows>();
    }
    endComponentCard();
}

} // namespace

void RenderSettingsPanel::drawPreview(EditorContext& ec, bool playing) {
    using Tiers = Reflect::EnumNames<GraphicsPreset>;
    PlayerStore& player = ec.frame.player;
    const std::optional<GraphicsPreset> preview = player.settings().graphics.quality;
    const char* shown = preview ? Reflect::enumName(*preview) : "Project";
    bool picked = false;
    std::optional<GraphicsPreset> chosen;
    const char* tip = "See the scene as a player who chose this quality tier does; nothing is saved while one shows";
    ImGui::BeginDisabled(playing);
    propRow("Preview Tier", tip, [&] {
        if (!beginCombo("##tier", shown)) return false;
        picked = ImGui::Selectable("Project", !preview);
        for (size_t i = 0; i < Tiers::count; ++i) {
            const auto tier = static_cast<GraphicsPreset>(i);
            if (!ImGui::Selectable(Tiers::values[i], preview == tier)) continue;
            picked = true;
            chosen = tier;
        }
        ImGui::EndCombo();
        return false;
    });
    ImGui::EndDisabled();
    if (picked && chosen != preview) {
        if (chosen) player.setQuality(*chosen);
        else        player.reset();
    }
    if (preview) {
        const char* tier = Reflect::enumName(*preview);
        if (playing) cardNote(Note::Warning, "The player chose the %s tier, which is drawn over the settings below.", tier);
        else cardNote(Note::Warning, "Showing the %s tier; the settings below are the project's, back on Project.", tier);
    }
}

void RenderSettingsPanel::drawGrading(EditorContext& ec, Rows<RenderSettings>& rows) {
    // Not typed, because the renderer loads the texture of whatever name is set.
    FilePicker::Options tables;
    tables.title      = "Pick Grading Table";
    tables.root       = Roots::projectRoot();
    tables.recursive  = true;
    tables.extensions = {IMAGE_EXTENSIONS.begin(), IMAGE_EXTENSIONS.end()};
    tables.hint       = "A strip of N squares N texels on a side: 1024 by 32 for 32";
    rows.rowWith<&RenderSettings::gradingLut>([&](std::string& table, const FieldInfo&, MixedParts) {
        const std::string before = table;
        if (!m_gradingPicker.pathRow(table, tables)) return false;
        if (table.empty() || readAsTable(table, ec.state)) return true;
        table = before;
        return false;
    });
    if (rows.value().gradingLut.empty()) {
        drawPropertyLabel("");
        if (ImGui::Button("Bring In Neutral", ImVec2(-1.0f, 0.0f)) && bringNeutralGrading(ec.state)) {
            rows.value().gradingLut = EngineImages::NEUTRAL_GRADING.name;
            rows.edited<&RenderSettings::gradingLut>();
        }
        ImGui::SetItemTooltip("The engine's neutral table, copied into the project, to grade a screenshot with");
    }
    ImGui::BeginDisabled(rows.value().gradingLut.empty());
    rows.slider<&RenderSettings::gradingStrength>("%.2f");
    ImGui::EndDisabled();
}

void RenderSettingsPanel::drawOutput(EditorContext& ec, Rows<RenderSettings>& rows) {
    if (beginComponentCard("Output", EditorIcon::None, true)) {
        rows.row<&RenderSettings::tonemap>();
        rows.slider<&RenderSettings::exposure>("%+.1f EV");
        rows.row<&RenderSettings::autoExposure>();
        ImGui::BeginDisabled(!rows.value().autoExposure);
        rows.slider<&RenderSettings::exposureMinimum>("%+.1f EV");
        rows.slider<&RenderSettings::exposureMaximum>("%+.1f EV");
        ImGui::EndDisabled();
        drawGrading(ec, rows);
        rows.rowWith<&RenderSettings::msaaSamples>([](uint32_t& samples, const FieldInfo&, MixedParts) {
            static const char* const LABELS[] = {"Off", "2x", "4x", "8x"};
            return valueCombo("##v", LABELS, RenderSettings::MSAA_SAMPLE_COUNTS, &samples);
        });
        rows.slider<&RenderSettings::renderScale>("%.2f");
        const uint32_t ceiling = ec.renderSystem.backend()->maxAnisotropy();
        rows.rowWith<&RenderSettings::textureAnisotropy>([&](uint32_t& degree, const FieldInfo&, MixedParts) {
            return anisotropyCombo(degree, ceiling);
        });
    }
    endComponentCard();
}

void RenderSettingsPanel::drawReset(RenderSettings& settings) {
    ImGui::Spacing();
    if (ImGui::Button("Reset to Defaults", ImVec2(-1, 0))) m_confirmReset = true;
    ImGui::SetItemTooltip("Reset every render setting");
    if (beginDialog("Reset Render Settings", m_confirmReset)) {
        ImGui::TextUnformatted("Reset all render settings to their defaults?");
        if (dialogButtons(m_confirmReset, {"Reset"}) == DialogResult::Confirm) {
            settings = RenderSettings{};
        }
        endDialog();
    }
}

void RenderSettingsPanel::draw(EditorContext& ec, bool playing) {
    drawPreview(ec, playing);
    const bool previewing = !playing && ec.frame.player.settings().graphics.quality;
    ImGui::BeginDisabled(previewing);

    const Graphics& graphics = ec.frame.graphics;
    const RenderSettings shownAs = playing ? graphics.settings() : graphics.project();
    RenderSettings s = shownAs;

    Rows<RenderSettings> rows(s, {}, nullptr);
    drawOutput(ec, rows);
    drawEffects(rows);
    drawShadows(rows);
    drawReset(s);
    if (!previewing && s != shownAs) {
        const char* label = "Edit Render Settings";
        if (playing) {
            editSettings(ec.frame, ec.state, shownAs, s, label);
        } else {
            Project edited = ec.frame.project;
            edited.render = s;
            editSettings(ec.frame, ec.state, ec.frame.project, edited, label);
        }
    }

    ImGui::EndDisabled();
    if (playing) {
        ImGui::TextDisabled("In a session these are the game's; Stop puts the project's back.");
    } else if (!previewing) {
        ImGui::TextDisabled("%s", ProjectController::SAVED_BY);
    }
}

} // namespace Vkm::Engine
