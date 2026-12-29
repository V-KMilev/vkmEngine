#define VKM_LOG_CATEGORY "EDITOR"

#include "chrome/editor_system.h"

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <optional>
#include <stdexcept>
#include <string>
#include <system_error>
#include <utility>

#include <imgui.h>
#include <imgui_internal.h>
#include <imgui_impl_glfw.h>

#include "vkm_log/logger.h"

#include "vkm_platform/glfw_api.h"

#include "core/host_chrome.h"
#include "core/clock.h"
#include "core/cursor_asks.h"
#include "core/frame_context.h"
#include "core/frame/arrival/scene_change.h"
#include "debug/error/engine_error_log.h"
#include "base/profiler.h"
#include "ecs/scene.h"
#include "chrome/dock_islands.h"
#include "chrome/dock_layout.h"
#include "chrome/editor_status_bar.h"
#include "chrome/project_windows.h"
#include "chrome/toast_stack.h"
#include "ui/editor_context.h"
#include "editor_settings.h"
#include "actions/editor_commands.h"
#include "ui/editor_keys.h"
#include "ui/style/editor_fonts.h"
#include "ui/style/editor_style.h"
#include "ui/editor_dialogs.h"
#include "ui/style/editor_icons.h"
#include "ui/widgets/links.h"
#include "vkm_platform/window/window.h"
#include "system/audio/audio_system.h"
#include "view/camera_controller_system.h"
#include "core/frame/arrival/loading_frame.h"
#include "core/frame/splash_frame.h"
#include "core/frame/ui_draw_data.h"
#include "system/render/editor_render_hooks.h"
#include "system/render/render_system.h"
#include "system/script/behavior_system.h"
#include "system/script/module/script_module.h"
#include "io/project/roots.h"
#include "session/project/project_controller.h"
#include "overlays/faint_screens.h"
#include "overlays/overlay_strip.h"
#include "terrain_tool.h"
#include "overlays/viewport_notices.h"
#include "overlays/asset_drop.h"
#include "resource/resource_manager.h"

namespace Vkm::Engine {

namespace {

constexpr ImVec2 RUN_WINDOW(720.0f, 320.0f);  ///< For a build while there is no workspace, in design pixels.

void buildEditorFonts() {
    loadEditorFonts();
    loadEditorIconFont();
}

struct UiScale {
    float dpi  = 1.0f;
    float user = 1.0f;

    float product() const { return dpi * user; }
};

UiScale resolveUiScale(GLFWwindow* window, float userScale) {
    float scaleX = 1.0f, scaleY = 1.0f;
    glfwGetWindowContentScale(window, &scaleX, &scaleY);
    return UiScale{std::max(scaleX, 1.0f), userScale};
}

// The theme is applied again too, because ImGui keeps its spacings in pixels.
void applyUiScale(const UiScale& scale) {
    ImGuiStyle& style = ImGui::GetStyle();
    style.FontScaleDpi  = scale.dpi;
    style.FontScaleMain = scale.user;

    applyEditorTheme(scale.product());
}

EditorRenderHooks& requireEditorHooks(RenderSystem& renderSystem) {
    EditorRenderHooks* hooks = renderSystem.backend()->editorHooks();
    if (!hooks) throw std::runtime_error("The editor needs a render backend with editor hooks");
    return *hooks;
}

} // namespace

EditorSystem::EditorSystem(
    Platform::Window& window,
    CameraControllerSystem& cameraController,
    RenderSystem& renderSystem,
    AudioSystem& audioSystem,
    BehaviorSystem& behaviorSystem,
    ScriptModule& scriptModule
)
    : m_cameraController(cameraController)
    , m_renderSystem(renderSystem)
    , m_hooks(requireEditorHooks(renderSystem))
    , m_audioSystem(audioSystem)
    , m_scriptModule(scriptModule)
    , m_previews(m_hooks)
    , m_play(m_session, audioSystem)
    , m_session(cameraController, behaviorSystem)
    , m_scripts(scriptModule)
    , m_agents([this](const nlohmann::json& event) { return m_chat.hear(event); })
{
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();

    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
    // A panel can be dragged out of the main window.
    io.ConfigFlags |= ImGuiConfigFlags_ViewportsEnable;
    // A drag inside a window goes to its content.
    io.ConfigWindowsMoveFromTitleBarOnly = true;

    // ImGui keeps the pointer to the file's name, so the string is static.
    static const std::string s_iniPath = EditorSettings::layoutFile().string();
    io.IniFilename = s_iniPath.empty() ? nullptr : s_iniPath.c_str();
    // Without this, ImGui writes a log file into the working directory.
    io.LogFilename = nullptr;
    openLinksAside();

    buildEditorFonts();
    // init() loads the user's settings later, so only the display's scale counts here.
    const UiScale scale = resolveUiScale(window.glfwWindow(), m_state.person.prefs.uiScale);
    applyUiScale(scale);
    m_appliedUiScale = scale.product();

    m_hooks.initImGui(window);

    LOG_INFO("Initialized");
}

EditorSystem::~EditorSystem() = default;

void EditorSystem::shutdown(FrameContext& ctx) {
    ctx.sceneChange.setRestartHandler(nullptr);
    ctx.sceneChange.setQuitHandler(nullptr);
    LOG_DEBUG("Shutting down, saving settings");
    m_session.saveEditorSettings(m_state);
    if (m_state.project.open) m_session.leaveCopy(ctx, m_state, m_play.isPlaying());
    m_hooks.shutdownImGui();
    ImGui::DestroyContext();
}

void EditorSystem::init(FrameContext& ctx) {
    WorldChanges::answerGame(ctx, m_state, m_play);
    // update() says so again in each frame, but has not run yet.
    ctx.chrome.authoring = true;
    // The editor asks about unsaved changes first (serviceFrame).
    ctx.chrome.answersClose = true;
    EditorContext ec = makeContext(ctx);
    EditorSettings::loadUser(m_state.person);
    if (EditorSettings::folder().empty()) {
        m_state.shell.toasts.push(
            ToastKind::Warning,
            "No folder to keep the editor's settings in: they last this run"
        );
    }
    // The project named on the command line. Without one, the start screen is shown.
    ProjectController::open(
        ec,
        m_scriptModule,
        Roots::projectRoot().string(),
        ProjectController::OpenKind::Startup
    );
}

EditorContext EditorSystem::makeContext(FrameContext& ctx) {
    return EditorContext{
        {ctx, m_state, m_cameraController, m_hooks, m_audioSystem, m_session, m_play},
        m_renderSystem,
        m_previews,
        m_assetUsers
    };
}

namespace {

// A scope object, because ImGui asserts in the next NewFrame when Render was not called.
class ImGuiFrame {
    public:
        explicit ImGuiFrame(EditorRenderHooks& hooks)
            : m_hooks(hooks)
        {
            PROFILE_SCOPE("Editor/ImGuiNewFrame");
            m_hooks.beginImGuiFrame();
            ImGui_ImplGlfw_NewFrame();
            ImGui::NewFrame();
        }

        ~ImGuiFrame() {
            PROFILE_SCOPE("Editor/ImGuiRender");
            drawFloatingEdges();
            ImGui::Render();
            m_hooks.renderImGui(ImGui::GetDrawData());
        }

        ImGuiFrame(const ImGuiFrame& other) = delete;
        ImGuiFrame& operator=(const ImGuiFrame& other) = delete;

        ImGuiFrame(ImGuiFrame && other) = delete;
        ImGuiFrame& operator=(ImGuiFrame && other) = delete;

    private:
        EditorRenderHooks& m_hooks;
};

constexpr ImGuiWindowFlags ROOT_WINDOW_FLAGS = ImGuiWindowFlags_NoDecoration
    | ImGuiWindowFlags_NoMove
    | ImGuiWindowFlags_NoResize
    | ImGuiWindowFlags_NoBringToFrontOnFocus
    | ImGuiWindowFlags_NoNavFocus
    | ImGuiWindowFlags_NoDocking
    | ImGuiWindowFlags_NoSavedSettings
    | ImGuiWindowFlags_NoBackground
    | ImGuiWindowFlags_MenuBar;  ///< The root window holds the menu bar, the dockspace and the status bar. Nothing docks into it, and the scene shows through it.

float coverOpacity(const FrameContext& ctx) {
    return ctx.loading ? ctx.loading->opacity : 0.0f;
}

void setFlag(ImGuiConfigFlags& flags, ImGuiConfigFlags flag, bool on) {
    flags = on ? flags | flag : flags & ~flag;
}

// While a world opens, the camera still provides the view, or a world without a camera would have nothing to draw or bake behind the loading screen.
CameraControllerSystem::Stance stanceFor(const EditorCoreContext& ec) {
    using Stance = CameraControllerSystem::Stance;
    if (ec.input.gameHasViewport()) return Stance::Off;
    return ec.opening ? Stance::Still : Stance::Flies;
}

// The caller must end it, whatever this returns. It does not take the focus, so a group of tabs that is shown again opens on the tab chosen last.
bool beginPanel(const char* name, ImVec2 padding, const ImVec4& ink) {
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, padding);
    // ImGui draws the tab of a docked window in the text color that was set at its Begin.
    ImGui::PushStyleColor(ImGuiCol_Text, ink);
    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoFocusOnAppearing;
    const bool showing = beginTitledWindow(name, nullptr, flags);
    ImGui::PopStyleColor();
    ImGui::PopStyleVar();
    return showing;
}

// While another tab is in front of it, one that waits for the person has its name in color.
template<typename Draw>
void drawPanel(Shell& shell, EditorWindow window, const char* name, ImVec2 padding, Draw&& draw, bool waits = false) {
    const bool behind = isBehind(name);
    shell.behind.set(static_cast<size_t>(window), behind);
    const ImVec4& ink = !behind ? EditorStyle::TEXT : waits ? EditorStyle::ACCENT : EditorStyle::TEXT_LABEL;
    if (beginPanel(name, padding, ink)) draw();
    ImGui::End();
}

} // namespace

std::string windowTitle(const EditorState& state, const Project& edited) {
    if (!state.project.open) return VKM_ENGINE_NAME;
    const std::string& path   = state.document.path;
    const std::string scene   = path.empty() ? "untitled" : std::filesystem::path(path).filename().string();
    const std::string project = edited.name.empty() ? std::string() : edited.name + " - ";
    return project + scene + (unsaved(state, edited) ? " *" : "") + " - " + VKM_ENGINE_NAME;
}

std::string errorToast(const ErrorReport& error) {
    return Roots::toProjectRelative(error.source) + ": " + error.message;
}

void setImGuiInput(const InputOwnership& input, const Platform::Window& window) {
    ImGuiConfigFlags& flags = ImGui::GetIO().ConfigFlags;
    setFlag(flags, ImGuiConfigFlags_NoMouse, input.pointer == PointerOwner::Captured);
    setFlag(flags, ImGuiConfigFlags_NavEnableKeyboard, !input.gameHasKeyboard());
    setFlag(flags, ImGuiConfigFlags_ViewportsEnable, window.mode() == Platform::WindowMode::Windowed);
    setFlag(flags, ImGuiConfigFlags_NoMouseCursorChange, window.cursorMode() != Platform::CursorMode::Normal);
}

void EditorSystem::update(FrameContext& ctx) {
    PROFILE_SCOPE("EditorSystem");

    EditorContext ec = beginFrame(ctx);
    resolveInput(ec);
    if (yieldToCover(ctx)) return;

    const ImGuiFrame imguiFrame(m_hooks);
    drawChrome(ec);
    endFrame(ec);
}

EditorContext EditorSystem::beginFrame(FrameContext& ctx) {
    applyUiScaleIfMoved(ctx);
    applyPreferences(ctx);

    EditorContext ec = makeContext(ctx);
    serviceFrame(ec);
    m_state.shell.changes.resolve(ec, m_scriptModule);
    m_previews.follow(Roots::projectRoot());
    m_previews.onFrameBegin(ctx.work, m_state.document.commands, m_play.isPlaying());
    m_play.update(ctx);

    ec.opening = worldOpens(ctx, coverInView(ctx));
    m_activity.follow(ctx, m_state.project.cook->unwrapsLeft());
    m_agents.update(ec, m_build);
    m_chat.update(ec, m_agents.port());
    return ec;
}

void EditorSystem::applyUiScaleIfMoved(FrameContext& ctx) {
    const UiScale scale = resolveUiScale(ctx.window->glfwWindow(), m_state.person.prefs.uiScale);
    if (scale.product() == m_appliedUiScale) return;
    applyUiScale(scale);
    m_appliedUiScale = scale.product();
}

void EditorSystem::applyPreferences(FrameContext& ctx) {
    const Preferences& prefs = m_state.person.prefs;
    m_cameraController.setSettings(prefs.camera);
    ctx.player.setHostWindow({prefs.windowMode, prefs.vsync, prefs.fpsCap});

    if (m_play.isPlaying()) return;
    Platform::Window& window = *ctx.window;

    // The editor has the focus while any of its windows has it.
    bool focused = glfwGetWindowAttrib(window.glfwWindow(), GLFW_FOCUSED) != 0;
    for (const ImGuiViewport* viewport : ImGui::GetPlatformIO().Viewports) {
        auto* own = static_cast<GLFWwindow*>(viewport->PlatformHandle);
        if (!focused && own) focused = glfwGetWindowAttrib(own, GLFW_FOCUSED) != 0;
    }
    const int idleCap = prefs.fpsCap > 0 ? std::min(prefs.fpsCap, IDLE_FRAMERATE) : IDLE_FRAMERATE;
    const int cap     = focused ? prefs.fpsCap : idleCap;
    showWindow(window, ctx.pacer, {prefs.windowMode, prefs.vsync, cap});
}

void EditorSystem::serviceFrame(EditorContext& ec) {
    FrameContext& ctx = ec.frame;
    syncWindowTitle(ctx);

    // totalPushed does not count repeats, so a behavior that keeps throwing makes one toast.
    if (const unsigned long long total = ctx.errors.totalPushed();
            total > m_lastErrorTotal) {
        m_lastErrorTotal = total;
        const auto& recent = ctx.errors.entries();
        if (!recent.empty()) {
            m_state.shell.toasts.push(ToastKind::Error, errorToast(recent.back()), ConsoleView::Errors);
        }
    }

    m_scripts.update(ec);
    m_state.project.cook->update(ec);
    m_build.update(m_state, m_scriptModule.modulePath());

    // Before any of the UI reads the selection.
    m_state.document.selection.prune(ctx.scene);

    if (ctx.window->closeClicked()) m_state.shell.changes.request(WorldChange::Quit);

    m_session.updateRecoveryCopy(ctx, m_state, m_play.isPlaying());
    m_console.poll();
}

void EditorSystem::syncWindowTitle(FrameContext& ctx) {
    std::string title = windowTitle(m_state, ctx.project);
    if (title == m_title) return;
    ctx.window->setTitle(title);
    m_title = std::move(title);
}

void EditorSystem::resolveInput(EditorContext& ec) {
    FrameContext& ctx = ec.frame;
    ctx.cursor.host = editorCursorMode(m_cameraController.isNavigating(), m_play.gameHasCursor(ctx.clock));

    ec.input = resolveInputOwnership(inputSignals(ctx));
    // The Console, the previews and Project Settings set these again while they draw, for the next frame.
    m_consoleKeys    = false;
    m_previewHovered = false;
    m_bindingAction  = false;

    setImGuiInput(ec.input, *ctx.window);
    m_cameraController.setStance(stanceFor(ec));
    if (m_cameraController.isActive()) m_state.shell.viewAim = m_cameraController.aim(ctx.scene);
}

InputSignals EditorSystem::inputSignals(const FrameContext& ctx) const {
    InputSignals signals;
    signals.popupOpen = ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup);
    if (m_state.shell.editorVisible) {
        signals.viewportHovered = m_viewportHovered;
        signals.overlayHovered  = m_viewportToolbar.isHovered() || m_navigationAxes.isHovered();
        signals.gizmoHovered    = m_gizmoOverlay.isGizmoOver();
        signals.gizmoDragging   = m_gizmoOverlay.isGizmoUsing();
        signals.stroking        = m_terrainTool.stroking();
    } else {
        // While the editor is hidden, only a popup or a dialog can cover the scene.
        signals.viewportHovered = !signals.popupOpen;
    }
    signals.gameUIHovered  = ctx.ui && ctx.ui->pointerTarget;
    signals.cursorCaptured = !ctx.chrome.hands && ctx.cursor.shown() == Platform::CursorMode::Disabled;
    signals.playing        = m_play.isPlaying();
    signals.ejected        = m_play.isEjected();
    signals.typing         = ImGui::GetIO().WantTextInput;
    signals.rebinding      = m_preferences.isCapturingKey() || m_bindingAction;
    signals.consoleKeys    = m_consoleKeys;
    signals.previewHovered = m_previewHovered;
    return signals;
}

bool EditorSystem::yieldToCover(FrameContext& ctx) {
    if (ctx.splash && ctx.splash->isShowing()) return true;
    if (coverInView(ctx) || coverOpacity(ctx) < 1.0f) return false;
    ctx.chrome.viewport = {0, 0, 0, 0};
    return true;
}

void EditorSystem::drawChrome(EditorContext& ec) {
    // Alt is held during an orbit, and ImGui would take its release as a tap that moves the keyboard to the menu bar.
    if (m_cameraController.isOrbiting()) ImGui::SetKeyOwner(ImGuiMod_Alt, ImGui::GetID("##orbit"));
    // When the loading screen fills the whole window, the UI fades in as the screen fades out.
    ImGui::GetStyle().Alpha = coverInView(ec.frame) ? 1.0f : 1.0f - coverOpacity(ec.frame);

    runSessionKeys(ec, isPressed);
    showOrHideEditor();
    publishChrome(ec);
    drawPrompts(ec);
    if (m_state.shell.editorVisible) drawShown(ec);
    else                             drawHidden(ec);
}

void EditorSystem::showOrHideEditor() {
    if (!m_state.shell.requests.consume(Request::ToggleEditor)) return;
    m_state.shell.editorVisible = !m_state.shell.editorVisible;
    if (!m_state.shell.editorVisible) m_state.document.commands.endGesture();
}

void EditorSystem::publishChrome(EditorContext& ec) {
    FrameContext& ctx    = ec.frame;
    HostChrome&   chrome = ctx.chrome;

    // The engine keeps results for the meshes that do not move only while nothing can edit the world.
    const bool running = m_play.isPlaying() && !ctx.clock.isPaused() && !m_play.isEjected();
    chrome.authoring = !running || m_state.shell.editorVisible;
    // A running world plays the effects itself.
    HostChrome::EffectPreview& fx = chrome.effectPreview;
    fx         = m_state.document.effects;
    fx.playing = fx.playing && !m_play.isPlaying();
    if (fx.playing) fx.roots = m_state.document.selection.entities();
    chrome.display = ec.pictured != Pictured::Nothing ? HostChrome::Display{} : displayedView(m_state.project.display, ec.input.gameHasViewport());
    // The roots only. HierarchySystem marks their subtrees.
    chrome.hiddenInView = m_state.document.hiddenInView;
    // The player sees every screen in full. So does the author while the game has the view or the editor is hidden, and an agent in its picture.
    const bool editing = m_state.shell.editorVisible && !ec.input.gameHasViewport() && ec.pictured == Pictured::Nothing;
    chrome.faintScreens = editing ? faintScreens(ctx.scene, m_state) : std::vector<EntityId>{};

    // An agent that plays has a pointer and keys of its own, wherever the person's are.
    chrome.capturePointer  = !chrome.hands && ec.input.hostOwnsPointer();
    chrome.captureKeyboard = !chrome.hands && ec.input.hostOwnsKeyboard();
    chrome.viewTaken       = m_play.isEjected() || ec.pictured == Pictured::Place;
    m_cameraController.setCapture(ec.input.panelsOwnPointer(), ec.input.panelsOwnKeyboard());
}

void EditorSystem::drawPrompts(EditorContext& ec) {
    m_unsavedChanges.draw(ec);
    ProjectWindows& windows = ProjectWindows::of(m_state.project);
    windows.saveSceneAs.draw(ec);
    windows.recoverScene.draw(ec);
    windows.openScene.draw(m_state);
}

void EditorSystem::drawHidden(EditorContext& ec) {
    // An empty rectangle stands for the whole window.
    ec.frame.chrome.viewport = {0, 0, 0, 0};
    m_gizmoOverlay.showWorldGizmos(ec, false);
    drawHiddenHint();
    drawToasts(ec);
}

void EditorSystem::drawHiddenHint() {
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    const float pad = EditorStyle::px(EditorStyle::GUTTER);

    char hint[80];
    snprintf(
        hint,
        sizeof(hint),
        "Press %s to show editor",
        keyLabel(m_state.person.prefs.keybinds.toggleEditor).buf
    );

    const ImVec2 corner(vp->WorkPos.x + vp->WorkSize.x - pad, vp->WorkPos.y + vp->WorkSize.y - pad);
    ImGui::SetNextWindowPos(corner, ImGuiCond_Always, ImVec2(1.0f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, EditorStyle::OVERLAY_BG);
    const ImGuiWindowFlags hintFlags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs
        | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoMove
        | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize;
    ImGui::Begin("##EditorHiddenHint", nullptr, hintFlags);
    ImGui::TextDisabled("%s", hint);
    ImGui::End();
    ImGui::PopStyleColor();
}

void EditorSystem::drawShown(EditorContext& ec) {
    runEditorKeys(ec, isPressed);
    const bool workspace = drawRootWindow(ec);

    // Taken before any window begins, so that the window asked for is drawn in this frame.
    const std::optional<EditorWindow> asked = m_state.shell.requests.consume<EditorWindow>();
    // Without the dockspace in this frame, ImGui would undock the panels.
    if (workspace) drawPanels(ec);
    // Some toasts say that something has ended, such as "Opened", which is true only when the world is there.
    if (!ec.opening) drawToasts(ec);
    if (!workspace) drawRunWindow();
    drawFloatingWindows(ec);
    focusWindows(asked);
}

bool EditorSystem::drawRootWindow(EditorContext& ec) {
    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(viewport->WorkPos);
    ImGui::SetNextWindowSize(viewport->WorkSize);

    // Rounded corners would leave gaps in the menu bar's. ImGui takes the bar's height from the frame padding, and draws a line under it as thick as the frame border.
    const ImVec2 barPadding(ImGui::GetStyle().FramePadding.x, EditorStyle::paddingFor(EditorStyle::TOP_BAR));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, barPadding);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);

    // The glow of the start screen shows behind the bar.
    const bool starting = !m_state.project.open;
    if (starting) ImGui::PushStyleColor(ImGuiCol_MenuBarBg, EditorStyle::CLEAR);
    const bool rooted = ImGui::Begin("##Editor", nullptr, ROOT_WINDOW_FLAGS);
    if (starting) ImGui::PopStyleColor();
    ImGui::PopStyleVar(4);

    const bool workspace = rooted && drawRootContent(ec);
    ImGui::End();
    return workspace;
}

bool EditorSystem::drawRootContent(EditorContext& ec) {
    PROFILE_SCOPE("Editor/Panels");
    ProjectWindows& windows = ProjectWindows::of(m_state.project);
    m_menuBar.draw(ec, m_build);
    m_newProject.draw(m_state);
    m_openProject.draw(m_state);
    m_updateProject.draw(m_state);
    windows.packageGame.draw(m_state, ec.frame.project);
    windows.modelImport.draw(m_state);
    importDroppedFiles(ec);
    windows.placePrefab.draw(ec);
    if (!m_state.project.open) {
        m_startScreen.draw(ec);
        return false;
    }
    drawWorkspace(ec);
    return true;
}

void EditorSystem::importDroppedFiles(EditorContext& ec) {
    if (ec.frame.device.droppedFiles().empty() || runCommand(ec, EditorCommand::ImportDroppedFiles)) return;
    const char* why = ec.opening
        ? "The world is still opening - drop the files once it is"
        : "Open a project to import files into it";
    m_state.shell.toasts.push(ToastKind::Info, why);
}

void EditorSystem::drawWorkspace(EditorContext& ec) {
    const ImGuiID dockspace = ImGui::GetID("##Workspace");

    // The margin to the sides of the window, in the background color.
    const float  margin = EditorStyle::px(EditorStyle::ISLAND_GAP);
    const ImVec2 avail  = ImGui::GetContentRegionAvail();
    const ImVec2 size(
        std::max(1.0f, avail.x - 2.0f * margin),
        std::max(1.0f, avail.y - EditorStatusBar::height())
    );
    const ImVec2 corner = ImGui::GetCursorScreenPos();
    const ImU32 frame = ImGui::GetColorU32(EditorStyle::GAP);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(corner, ImVec2(corner.x + margin, corner.y + size.y), frame);
    const ImVec2 rightMin(corner.x + margin + size.x, corner.y);
    dl->AddRectFilled(rightMin, ImVec2(corner.x + avail.x, corner.y + size.y), frame);

    if (m_state.shell.requests.consume(Request::ResetLayout) || !hasLayout(dockspace)) {
        buildDefaultLayout(dockspace, size.x, size.y);
    }
    if (size.x != m_fittedWidth || EditorStyle::designScale() != m_fittedScale) {
        fitSides(dockspace, size.x);
        m_fittedWidth = size.x;
        m_fittedScale = EditorStyle::designScale();
    }

    // Any spacing would push the status bar past the bottom of the window.
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));
    ImGui::SetCursorScreenPos(ImVec2(corner.x + margin, corner.y));
    islandDockSpace(dockspace, size);
    ImGui::SetCursorScreenPos(ImVec2(corner.x, corner.y + size.y));
    {
        PROFILE_SCOPE("Panel/StatusBar");
        EditorStatusBar::draw(ec, m_console, m_activity, m_agents);
    }
    ImGui::PopStyleVar();
}

void EditorSystem::drawPanels(EditorContext& ec) {
    // The highlight of a row in the Hierarchy comes close to the panel's edge.
    const ImVec2 sidePad(EditorStyle::px(EditorStyle::ROW_INSET), EditorStyle::px(EditorStyle::PAD));
    const ImVec2 panelPad(EditorStyle::px(EditorStyle::TITLE_INSET), EditorStyle::px(EditorStyle::PAD));
    const Panels& shown     = m_state.person.panels;
    ProjectWindows& windows = ProjectWindows::of(m_state.project);

    // Before the view is drawn, where the terrain brush reads it.
    followTerrainSelection(m_state, ec.frame.scene);

    if (shown.showHierarchy) {
        drawPanel(m_state.shell, EditorWindow::Hierarchy, HIERARCHY_WINDOW, sidePad, [&] {
            PROFILE_SCOPE("Panel/Hierarchy");
            windows.hierarchy.draw(ec);
        });
    }
    drawViewport(ec);
    if (shown.showInspector) {
        drawPanel(m_state.shell, EditorWindow::Inspector, INSPECTOR_WINDOW, panelPad, [&] {
            PROFILE_SCOPE("Panel/Inspector");
            windows.inspector.draw(ec);
        });
    }
    drawAssetWindow(ec);
    if (shown.showTerrain) {
        drawPanel(m_state.shell, EditorWindow::Terrain, TERRAIN_WINDOW, panelPad, [&] {
            PROFILE_SCOPE("Panel/Terrain");
            // While another world opens, the terrain in the scene still belongs to the old one.
            ImGui::BeginDisabled(ec.opening);
            windows.terrainEditor.draw(ec);
            ImGui::EndDisabled();
        });
    }
    drawRenderSettings(ec, panelPad);
    if (shown.showChat) {
        // A layout from before this window was there has no place for it.
        const ImGuiWindow* inspector = ImGui::FindWindowByName(INSPECTOR_WINDOW);
        if (inspector) ImGui::SetNextWindowDockID(inspector->DockId, ImGuiCond_FirstUseEver);
        drawPanel(m_state.shell, EditorWindow::Chat, CHAT_WINDOW, panelPad, [&] {
            PROFILE_SCOPE("Panel/Chat");
            m_chatPanel.draw(m_state, m_chat);
        }, m_chat.waitsForPerson());
    }
    drawBottomRow(ec, panelPad);
}

void EditorSystem::drawAssetWindow(EditorContext& ec) {
    AssetEditors& editors = ProjectWindows::of(m_state.project).assetEditors;
    const std::optional<AssetToEdit> asked = m_state.shell.requests.consume<AssetToEdit>();
    const bool opened = asked && editors.open(asked->type, asked->key, ec.frame.resources);
    PROFILE_SCOPE("Panel/AssetEditors");
    editors.draw(ec, opened);
    m_previewHovered = ec.previewHovered;
}

void EditorSystem::drawRenderSettings(EditorContext& ec, ImVec2 padding) {
    if (!m_state.person.panels.showRenderSettings) {
        // A previewed tier ends with its panel; in play the choices are the player's.
        if (!m_play.isPlaying()) ec.frame.player.reset();
        return;
    }
    drawPanel(m_state.shell, EditorWindow::RenderSettings, RENDER_SETTINGS_WINDOW, padding, [&] {
        PROFILE_SCOPE("Panel/RenderSettings");
        ProjectWindows::of(m_state.project).renderSettings.draw(ec, m_play.isPlaying());
    });
}

void EditorSystem::drawBottomRow(EditorContext& ec, ImVec2 padding) {
    if (const std::optional<ConsoleView> view = m_state.shell.requests.consume<ConsoleView>()) {
        m_console.show(*view);
    }
    if (!m_state.person.panels.showAssets) return;

    ProjectWindows& windows = ProjectWindows::of(m_state.project);
    drawPanel(m_state.shell, EditorWindow::Assets, ASSETS_WINDOW, padding, [&] {
        PROFILE_SCOPE("Panel/AssetBrowser");
        windows.assetBrowser.draw(ec);
    });
    drawPanel(m_state.shell, EditorWindow::Animation, ANIMATION_WINDOW, padding, [&] {
        PROFILE_SCOPE("Panel/Animation");
        windows.animation.draw(ec);
    });

    const size_t errors = ec.frame.errors.entries().size();
    char console[48];
    if (errors > 0) snprintf(console, sizeof(console), "Console (%zu)%s", errors, CONSOLE_WINDOW);
    else            snprintf(console, sizeof(console), "Console%s", CONSOLE_WINDOW);
    drawPanel(m_state.shell, EditorWindow::Console, console, padding, [&] {
        m_console.draw(ec.frame.errors, m_build);
        m_consoleKeys = m_console.ownsKeys();
    });
}

void EditorSystem::drawViewport(EditorContext& ec) {
    PROFILE_SCOPE("Panel/Viewport");

    setViewportWindowClass();
    // The scene is drawn into the framebuffer of the main window, so its panel cannot leave that window.
    const ImGuiViewport* main = ImGui::GetMainViewport();
    ImGui::SetNextWindowViewport(main->ID);

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    const ImGuiWindowFlags viewportFlags = ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollbar
        | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoCollapse
        | ImGuiWindowFlags_NoFocusOnAppearing;
    const bool showing = ImGui::Begin(VIEWPORT_WINDOW, nullptr, viewportFlags);
    ImGui::PopStyleVar();

    // This child window covers exactly the scene's rectangle, with or without a tab bar.
    ImGui::PushStyleColor(ImGuiCol_ChildBg, EditorStyle::CLEAR);
    const ImVec2 vpMin  = ImGui::GetCursorScreenPos();
    const ImVec2 vpSize = ImGui::GetContentRegionAvail();
    const ImGuiWindowFlags areaFlags = ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;
    if (showing && ImGui::BeginChild("##ViewportArea", ImVec2(0, 0), ImGuiChildFlags_None, areaFlags)) {
        ec.viewportPos  = vpMin;
        ec.viewportSize = vpSize;
        // For the next frame. ImGui's coordinates are those of the desktop.
        const float vpScale = ec.frame.framebufferScale();
        ec.frame.chrome.viewport = {
            static_cast<uint32_t>(std::max(0.0f, (vpMin.x - main->Pos.x) * vpScale)),
            static_cast<uint32_t>(std::max(0.0f, (vpMin.y - main->Pos.y) * vpScale)),
            static_cast<uint32_t>(std::max(1.0f, vpSize.x * vpScale)),
            static_cast<uint32_t>(std::max(1.0f, vpSize.y * vpScale))
        };
        m_viewportHovered = nextViewportHover(
            m_viewportHovered,
            ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows),
            ec.input
        );
        // A field or the terminal would keep the keys that fly.
        if (m_cameraController.isNavigating()) ImGui::SetWindowFocus();

        // The toasts still need the top of the view.
        if (ec.opening) ec.viewportHead = ViewportNotices(ec).head();
        else            drawViewOverlays(ec);
    } else {
        m_viewportHovered = nextViewportHover(m_viewportHovered, false, ec.input);
    }
    if (showing) ImGui::EndChild();
    ImGui::PopStyleColor();
    ImGui::End();
}

void EditorSystem::drawViewOverlays(EditorContext& ec) {
    const ImVec2 vpMin  = ec.viewportPos;
    const ImVec2 vpSize = ec.viewportSize;
    // The axes are not drawn in a view that is too small for them.
    const float inset     = OverlayStrip::inset();
    const float needWidth = inset + OverlayStrip::columnWidth()
        + OverlayStrip::groupGap() + NavigationAxes::extent();
    const float needHeight = ViewportToolbar::viewBarBottom()
        + OverlayStrip::groupGap() + NavigationAxes::extent();
    const bool axesFit = vpSize.x >= needWidth && vpSize.y >= needHeight;
    m_navigationAxes.draw(ec, axesFit && m_cameraController.isActive());
    // The engine draws the gizmo shapes in the next frame. The markers, which can be clicked, are drawn here.
    m_gizmoOverlay.showWorldGizmos(ec, ec.pictured == Pictured::Nothing);
    m_gizmoOverlay.markers().draw(ec);
    m_gizmoOverlay.drawTransformGizmo(ec);
    m_gizmoOverlay.drawUIRectTool(ec);
    m_viewportToolbar.draw(ec);
    m_viewportToolbar.drawViewBar(ec);
    EditorActions::acceptViewportDrop(ec);
    if (!m_terrainTool.update(ec)) m_gizmoOverlay.handleViewportPick(ec);
    // Over the markers, because they are text to be read.
    ViewportNotices notices(ec);
    m_terrainTool.showNotice(notices, ec);
    showViewportNotices(notices, ec, m_cameraController);
    ec.viewportHead = notices.head();
    if (m_play.isPlaying()) {
        const ImVec2 vpMax(vpMin.x + vpSize.x, vpMin.y + vpSize.y);
        const ImU32  ring  = ImGui::GetColorU32(EditorStyle::SESSION);
        const float  round = EditorStyle::px(EditorStyle::RADIUS_ISLAND);
        ImDrawList*  dl    = ImGui::GetWindowDrawList();
        dl->AddRect(
            vpMin,
            vpMax,
            ring,
            round,
            ImDrawFlags_RoundCornersAll,
            EditorStyle::px(EditorStyle::MARK_LINE)
        );
    }
}

void EditorSystem::drawToasts(EditorContext& ec) {
    const ImGuiViewport* window = ImGui::GetMainViewport();
    const float topBar = m_state.shell.editorVisible ? EditorStyle::px(EditorStyle::TOP_BAR) : 0.0f;
    const float top    = window->WorkPos.y + topBar + EditorStyle::px(EditorStyle::GUTTER);
    ImVec2 head(window->WorkPos.x + window->WorkSize.x * 0.5f, top);
    if (ec.viewportSize.x > 0.0f) head = ImVec2(ec.viewportPos.x + ec.viewportSize.x * 0.5f, ec.viewportHead);
    const float elapsed = ec.frame.clock.deltaTime();
    if (const std::optional<ConsoleView> asked = ToastStack::draw(m_state.shell.toasts, elapsed, head)) {
        showConsole(m_state, *asked);
    }
}

void EditorSystem::drawRunWindow() {
    if (m_build.status() == BuildController::Status::Idle) return;
    const ImVec2 size(EditorStyle::px(RUN_WINDOW.x), EditorStyle::px(RUN_WINDOW.y));
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_FirstUseEver, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(size, ImGuiCond_FirstUseEver);
    if (beginTitledWindow("Build##start", nullptr, ImGuiWindowFlags_NoCollapse)) m_console.drawBuild(m_build);
    ImGui::End();
}

void EditorSystem::drawFloatingWindows(EditorContext& ec) {
    if (const std::optional<PreferencesPage> page = m_state.shell.requests.consume<PreferencesPage>()) {
        m_preferences.show(*page);
    }
    const Panels& shown = m_state.person.panels;
    if (shown.showPreferences) {
        PROFILE_SCOPE("Panel/Preferences");
        m_preferences.draw(ec);
    }
    if (shown.showProjectSettings && m_state.project.open) {
        PROFILE_SCOPE("Panel/ProjectSettings");
        ProjectSettingsPanel& settings = ProjectWindows::of(m_state.project).projectSettings;
        settings.draw(ec);
        m_bindingAction = settings.isListening();
    }
}

void EditorSystem::endFrame(EditorContext& ec) {
    // A drag of the gizmo holds the mouse button without an active ImGui item, and a slider changed with the keyboard is active without a mouse button.
    if (!ImGui::IsAnyMouseDown()) m_state.document.commands.followWidget(ImGui::GetActiveID());
    m_state.shell.changes.pauseGameForChange(ec.frame, m_state, m_play);
}

} // namespace Vkm::Engine
