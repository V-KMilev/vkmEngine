#define VKM_LOG_CATEGORY "MAIN"

#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <iterator>
#include <memory>
#include <string>
#include <string_view>

#include <nlohmann/json.hpp>

#include "vkm_log/logger.h"
#include "vkm_platform/process/discrete_gpu.h"

#include "agent/agent_door.h"
#include "agent/mcp_server.h"
#include "chat/claude_code_session.h"
#include "chrome/editor_system.h"
#include "cook/cook.h"
#include "core/clock.h"
#include "editor_settings.h"
#include "io/asset/asset_loader.h"
#include "io/project/project.h"
#include "io/project/roots.h"
#include "system/render/render_system.h"
#include "view/camera_controller_system.h"

#include "backend_choice.h"
#include "engine.h"
#include "host.h"
#include "host_boot.h"
#include "host_window.h"

namespace {

uint16_t portIn(const char* word) { return static_cast<uint16_t>(std::strtoul(word, nullptr, 10)); }

// The AI agent that started this program talks to it over its input and output, until it closes them. The tools run in the editor that is called.
int serveAgent(Vkm::Engine::AgentCaller& editor) {
    Vkm::Engine::McpServer server([&editor](const auto&... call) { return editor.call(call...); });
    for (std::string line; std::getline(std::cin, line);) {
        if (const auto answer = server.answer(line)) std::cout << *answer << std::endl;
    }
    return EXIT_SUCCESS;
}

// Claude Code started this program, as a hook of the talk in the AI Chat of the editor whose door is at that port. Where no editor answers it writes nothing, and Claude Code goes on in its terminal alone.
int serveHook(uint16_t port) {
    const std::string event{std::istreambuf_iterator<char>(std::cin), {}};
    Vkm::Engine::AgentCaller editor(port);
    const auto answer = editor.tell(Vkm::Engine::ClaudeCodeSession::shortened(event));
    if (!answer.refused) std::cout << answer.text;
    return EXIT_SUCCESS;
}

int edit(int argc, char** argv, Vkm::App::Host& host) {
    if (!Vkm::App::refuseExtraArgs(argc, argv)) return EXIT_FAILURE;
    Vkm::Engine::setCooker(&Vkm::Engine::Cook::cookAsset);
    if (!host.start()) return EXIT_FAILURE;

    // The title is the engine's name until a project opens (syncWindowTitle), and the icon is always the engine's. The first frame switches to the whole screen if the user chose it (applyPreferences).
    Vkm::Engine::Engine& engine = host.engine();
    Vkm::App::openWindow(
        engine,
        VKM_ENGINE_NAME,
        Vkm::Platform::WindowMode::Windowed,
        Vkm::App::EditorBackend::windowSurface(),
        Vkm::App::windowIcon(Vkm::Engine::Project{})
    );
    host.systems().render.setBackend(std::make_unique<Vkm::App::EditorBackend>(), engine.window());
    engine.clock().setPaused(true);

    // Only in the editor, because a right-drag takes the pointer.
    using Vkm::Engine::SystemStage;
    auto& cameraController = engine.addSystem<Vkm::Engine::CameraControllerSystem>(SystemStage::Input);
    engine.addSystem<Vkm::Engine::EditorSystem>(
        SystemStage::Editor,
        *engine.window(),
        cameraController,
        host.systems().render,
        host.systems().audio,
        host.systems().behaviors,
        host.module()
    );

    host.run();
    return EXIT_SUCCESS;
}

} // namespace

VKM_PLATFORM_PREFER_DISCRETE_GPU()

int main(int argc, char** argv) {
    using Vkm::Engine::AgentCaller;
    using Vkm::Engine::McpServer;
    if (argc == 3 && argv[2] == std::string_view(McpServer::FLAG)) {
        AgentCaller editor{std::filesystem::path(argv[1])};
        return serveAgent(editor);
    }
    if (argc == 3 && argv[1] == std::string_view(McpServer::FLAG)) {
        AgentCaller editor(portIn(argv[2]));
        return serveAgent(editor);
    }
    if (argc == 3 && argv[1] == std::string_view(Vkm::Engine::ClaudeCodeSession::HOOK)) return serveHook(portIn(argv[2]));

    const std::filesystem::path own = Vkm::Engine::EditorSettings::folder();

    Vkm::App::HostRole editor;
    editor.shownAs = VKM_ENGINE_NAME;
    editor.ownLogs = own.empty() ? own : own / Vkm::Engine::Roots::Folder::logs;
    editor.shows   = Vkm::App::Shows::Frames;

    const int status = Vkm::App::runHost(argc, argv, editor, [&](Vkm::App::Host& host) {
        return edit(argc, argv, host);
    });
    if (status == EXIT_SUCCESS) LOG_INFO("Shutdown successfully!");
    return status;
}
