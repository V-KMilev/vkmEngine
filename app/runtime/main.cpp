#define VKM_LOG_CATEGORY "MAIN"

#include <cstdlib>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "vkm_log/logger.h"
#include "vkm_platform/process/discrete_gpu.h"

#include "base/reflect/enum_names.h"
#include "core/host_chrome.h"
#include "core/input_map.h"
#include "core/player_settings.h"
#include "core/render_mode.h"
#include "io/project/project.h"
#include "io/project/roots.h"
#include "net/net_session.h"
#include "system/render/render_system.h"
#include "system/script/module/script_module.h"
#include "system/ui/ui_fonts.h"

#include "backend_choice.h"
#include "engine.h"
#include "engine_app.h"
#include "host.h"
#include "host_boot.h"
#include "host_window.h"
#include "runtime/bench_system.h"

namespace {

struct Args {
    std::string             server;            ///< The address of a game to join, as it was typed. Empty for none.
    std::string             bench;             ///< The file of a bench plan to run, or empty.
    bool                    windowed = false;  ///< The game stays in a window, whatever the player chose.
    Vkm::Engine::RenderMode view{};            ///< A debug view to show in place of the picture. Lit is the picture itself.
};

constexpr Vkm::Engine::SystemStage BENCH_STAGE = Vkm::Engine::SystemStage::Simulation;  ///< The bench comes last in this stage, so that its camera wins over the game's.

std::string viewNames() {
    using Names = Vkm::Engine::Reflect::EnumNames<Vkm::Engine::RenderMode>;
    std::string names;
    for (size_t i = 0; i < Names::count; ++i) names += (i ? ", " : "") + std::string(Names::values[i]);
    return names;
}

std::optional<Args> readArgs(int argc, char** argv) {
    Args args;
    for (int i = Vkm::App::firstFlagIndex(argc, argv); i < argc; ++i) {
        const std::string arg = argv[i];

        if (arg == "--connect") {
            if (i + 1 >= argc) {
                LOG_ERROR("--connect needs an address to join, like --connect 10.0.0.4");
                return std::nullopt;
            }
            args.server = argv[++i];
            if (args.server.empty()) {
                LOG_ERROR("--connect needs an address to join, like --connect 10.0.0.4");
                return std::nullopt;
            }
        } else if (arg == "--windowed") {
            args.windowed = true;
        } else if (arg == "--view") {
            if (i + 1 >= argc || !Vkm::Engine::Reflect::enumFromNameChecked(argv[i + 1], args.view)) {
                LOG_ERROR("--view needs a debug view to show, one of: %s", viewNames().c_str());
                return std::nullopt;
            }
            ++i;
        } else if (arg == "--bench") {
            if (i + 1 >= argc) {
                LOG_ERROR("--bench needs a plan to run, like --bench bench.json");
                return std::nullopt;
            }
            args.bench = argv[++i];
        } else {
            const std::string program = Vkm::App::programName(argc, argv);
            LOG_ERROR("Unrecognized argument '%s'", arg.c_str());
            LOG_ERROR("Usage: %s [project] [--connect host[:port]] [--bench plan.json]", program.c_str());
            LOG_ERROR("       [--windowed] [--view <debug view>]");
            LOG_ERROR("To host a game, run its server instead");
            return std::nullopt;
        }
    }
    return args;
}

// How the window shows the game until its player chooses. Only a packaged game takes the whole screen from whoever starts it.
Vkm::Engine::WindowChoices hostWindow(const Args& args) {
    using Vkm::Platform::WindowMode;
    const bool windowed = args.windowed || !args.bench.empty() || !Vkm::Engine::Roots::isPackagedGame();
    return {windowed ? WindowMode::Windowed : WindowMode::Fullscreen, true, 0};
}

// The network is set up also when the command line joins no game, because the game can join or host one from its own menu (NetSession::connect, NetSession::host).
bool joinGame(Vkm::App::Host& host, const Args& args) {
    Vkm::Engine::NetSession& net = host.engine().net();
    const bool networked = host.module().setupNetwork(net, host.engine().carried());
    if (args.server.empty()) return true;
    if (!networked) {
        LOG_ERROR("This project has no vkmSetupNetwork entry, so it cannot join a game");
        return false;
    }
    return net.connect(args.server);
}

int play(int argc, char** argv, Vkm::App::Host& host) {
    const std::optional<Args> args = readArgs(argc, argv);
    if (!args) return EXIT_FAILURE;
    const bool benched = !args->bench.empty();
    std::optional<Vkm::App::BenchPlan> plan;
    if (benched) plan = Vkm::App::loadBenchPlan(args->bench);
    if (benched && !plan) return EXIT_FAILURE;
    if (!host.start()) return EXIT_FAILURE;

    const Vkm::Engine::Project& project = host.project();
    Vkm::Engine::Engine& engine = host.engine();
    engine.player().setHostWindow(hostWindow(*args));
    // A bench times the game as it ships, whoever runs it.
    if (!benched) {
        const std::string& folder = project.playerFolderOrName();
        engine.player().persistIn(Vkm::Engine::Roots::playerFile(folder, "settings.json"));
        engine.input().persistBindingsIn(Vkm::Engine::Roots::playerFile(folder, "controls.json"));
    }
    Vkm::Engine::WindowChoices window = engine.player().window();
    if (args->windowed) window.mode = Vkm::Platform::WindowMode::Windowed;
    // The right mode from the start, so that the desktop does not switch while the game shows.
    Vkm::App::openWindow(
        engine,
        project.name,
        *window.mode,
        Vkm::App::Backend::windowSurface(),
        Vkm::App::windowIcon(project)
    );
    host.systems().render.setBackend(std::make_unique<Vkm::App::Backend>(), engine.window());
    host.systems().render.setFreesPixels(true);
    const Vkm::App::BenchSystem* bench = plan
        ? &engine.addSystem<Vkm::App::BenchSystem>(BENCH_STAGE, std::move(*plan))
        : nullptr;
    if (args->view != Vkm::Engine::RenderMode::Lit) {
        Vkm::Engine::HostChrome::Display shown;
        shown.mode = args->view;
        engine.chrome().display = shown;
    }
    if (!benched) Vkm::Engine::showWindow(*engine.window(), engine.pacer(), window);
    Vkm::Engine::loadFonts(engine.resources(), project.fonts);

    if (!host.playWorld()) return EXIT_FAILURE;
    if (!joinGame(host, *args)) return EXIT_FAILURE;

    host.run();
    return bench && !bench->passed() ? EXIT_FAILURE : EXIT_SUCCESS;
}

} // namespace

VKM_PLATFORM_PREFER_DISCRETE_GPU()

int main(int argc, char** argv) {
    Vkm::App::HostRole game;
    game.shownAs = Vkm::App::programName(argc, argv);
    game.plays   = true;
    game.shows   = Vkm::App::Shows::Frames;

    const int status = Vkm::App::runHost(argc, argv, game, [&](Vkm::App::Host& host) {
        return play(argc, argv, host);
    });
    if (status == EXIT_SUCCESS) LOG_INFO("Shutdown successfully!");
    return status;
}
