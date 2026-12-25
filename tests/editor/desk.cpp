#include "editor/desk.h"

#include <memory>

#include <imgui.h>
#include <nlohmann/json.hpp>

#include "core/frame/arrival/scene_change.h"
#include "core/frame_context.h"
#include "io/asset/asset_loader.h"
#include "io/json/json_file.h"
#include "io/scene/scene_serializer.h"
#include "net/net_session.h"
#include "system/audio/audio_system.h"
#include "system/render/render_system.h"
#include "system/script/behavior_system.h"

#include "chrome/project_windows.h"
#include "cook/cook.h"
#include "session/asset/editor_cook.h"

#include "harness/check.h"
#include "harness/scratch.h"

using namespace Vkm::Engine;

namespace Vkm::Test {

Desk::Desk(
    FrameContext& frame,
    CameraControllerSystem& view,
    RenderSystem& render,
    AudioSystem& audio,
    BehaviorSystem& behaviors
)
    : play(session, audio)
    , session(view, behaviors)
    , ec{{frame, state, view, hooks, audio, session, play}, render, previews, assetUsers}
{
    setCooker(&Cook::cookAsset);
}

void Desk::drawDialogs() {
    unsaved.draw(ec);
    ProjectWindows& windows = ProjectWindows::of(state.project);
    windows.saveSceneAs.draw(ec);
    windows.recoverScene.draw(ec);
    windows.openScene.draw(state);
}

void Desk::startPlay() {
    play.play(ec.frame, state);
    play.togglePause(ec.frame);
}

void Desk::open(const std::string& path) {
    session.loadPath(ec.frame, state, path);
    ec.frame.sceneChange.update(ec.frame);
}

void Desk::runCook() {
    // A job lands after those before it, so an empty one marks them as done. Twice, because an image's bake is queued when its copy lands.
    for (int round = 0; round < 2; ++round) {
        const auto landed = std::make_shared<bool>(false);
        state.project.cook->post("a test's mark", [landed]() -> EditorCook::Completion {
            return [landed](EditorCoreContext&) { *landed = true; };
        });
        const auto marked = [&] {
            state.project.cook->update(ec);
            return *landed;
        };
        WAIT_FOR(marked());
    }
}

bool Desk::said(const std::string& words) const {
    for (const Toast& toast : state.shell.toasts.shown()) {
        if (toast.message.find(words) != std::string::npos) return true;
    }
    return false;
}

std::vector<std::string> Desk::sayings() const {
    std::vector<std::string> words;
    for (const Toast& toast : state.shell.toasts.shown()) words.push_back(toast.message);
    return words;
}

std::string Desk::sceneText() { return SceneSerializer::saveToString(scene(), resources()); }

namespace {

nlohmann::json withoutRootLinks(const std::string& text) {
    nlohmann::json doc = parseJson(text);
    for (nlohmann::json& entity : doc["entities"]) {
        nlohmann::json& components = entity["components"];
        const auto link = components.find("Hierarchy");
        if (link != components.end() && link->value("parent", 0) == 0) components.erase(link);
    }
    return doc;
}

} // namespace

std::string changes(const std::string& from, const std::string& to) {
    const nlohmann::json patch = nlohmann::json::diff(withoutRootLinks(from), withoutRootLinks(to));
    return patch.empty() ? std::string() : patch.front().dump();
}

bool holds(const std::filesystem::path& file, const std::string& bytes) { return readText(file) == bytes; }

std::vector<EntityId> entityIds(const Scene& scene) {
    std::vector<EntityId> ids;
    scene.forEachEntity([&](EntityId id) { ids.push_back(id); });
    return ids;
}

Bench::Bench()
    : render(std::make_unique<RenderSystem>())
    , audio(std::make_unique<AudioSystem>())
    , behaviors(std::make_unique<BehaviorSystem>())
    , desk(frame, view, *render, *audio, *behaviors)
{}

Bench::~Bench() = default;

EditorHost& EditorHost::on(Game& game) {
    auto& view = game.engine().addSystem<CameraControllerSystem>(SystemStage::Input);
    return game.engine().addSystem<EditorHost>(SystemStage::Editor, game, view);
}

void EditorHost::init(FrameContext& ctx) {
    m_desk.emplace(ctx, m_view, m_game.systems().render, m_game.systems().audio, m_game.systems().behaviors);
}

void EditorHost::update(FrameContext& ctx) {
    m_desk->session.updateRecoveryCopy(ctx, m_desk->state, m_desk->play.isPlaying());
    m_desk->state.shell.changes.resolve(m_desk->ec, m_module);
    m_desk->play.update(ctx);
}

Pointer::Pointer() {
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.LogFilename = nullptr;
    io.DisplaySize = ImVec2(WIDTH, HEIGHT);
    io.DeltaTime   = 1.0f / 60.0f;
    // The textures a frame asks for are never made, since nothing is drawn.
    io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
}

Pointer::~Pointer() { ImGui::DestroyContext(); }

void Pointer::frame(const std::function<void()>& draw) {
    ImGui::NewFrame();
    ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
    ImGui::SetNextWindowSize(ImGui::GetIO().DisplaySize);
    ImGui::Begin("Viewport", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoBackground);
    draw();
    ImGui::End();
    ImGui::Render();
}

void Pointer::aimAt(EditorContext& ec) {
    ec.viewportPos   = ImVec2(0.0f, 0.0f);
    ec.viewportSize  = ImVec2(WIDTH, HEIGHT);
    ec.input.pointer = PointerOwner::Scene;
}

} // namespace Vkm::Test
