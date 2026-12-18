#define VKM_LOG_CATEGORY "MAIN"

#include <cstdlib>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "vkm_log/logger.h"
#include "vkm_network/address.h"
#include "vkm_platform/process/discrete_gpu.h"

#include "base/reflect/enum_names.h"
#include "core/graphics.h"
#include "core/host_chrome.h"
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
    std::string             server;            ///< The address of a game to join, as text, because the project gives the port when it has none. Empty for none.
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

// The right mode from the start, so that the desktop does not switch while the game shows.
Vkm::Platform::WindowMode windowModeOf(const Args& args, const Vkm::Engine::Graphics& graphics) {
    if (args.windowed || !args.bench.empty()) return Vkm::Platform::WindowMode::Windowed;
    return graphics.window().mode.value_or(Vkm::Platform::WindowMode::Fullscreen);
}

void showPlayersWindow(Vkm::Engine::Engine& engine) {
    Vkm::Engine::WindowChoices shown = engine.graphics().window();
    shown.mode.reset();
    shown.vsync = shown.vsync.value_or(true);
    Vkm::Engine::showWindow(engine.window(), engine.pacer(), shown);
}

// The network is set up also when the command line joins no game, because the game can join one from its own menu (NetSession::connect).
bool joinGame(Vkm::App::Host& host, const Args& args) {
    Vkm::Engine::NetSession& net = host.engine().net();
    const bool networked = host.module().setupNetwork(net);
    if (args.server.empty()) return true;

    const Vkm::Network::Address server = Vkm::Network::Address::resolve(args.server, host.project().netPort);
    if (!server) {
        LOG_ERROR("'%s' is not an address this machine can reach", args.server.c_str());
        return false;
    }
    if (!networked) {
        LOG_ERROR("This project has no vkmSetupNetwork entry, so it cannot join a game");
        return false;
    }
    return net.connect(server);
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
    if (!benched) {
        engine.graphics().persistChoicesIn(Vkm::Engine::Roots::playerFile(project.name, "graphics.json"));
    }
    engine.sound().persistChoicesIn(Vkm::Engine::Roots::playerFile(project.name, "sound.json"));
    Vkm::App::openWindow(
        engine,
        project.name,
        windowModeOf(*args, engine.graphics()),
        Vkm::App::Backend::windowSurface(),
        Vkm::App::windowIcon(project)
    );
    host.systems().render.setBackend(std::make_unique<Vkm::App::Backend>(), engine.window());
    host.systems().render.setFreesUploadedPixels(true);
    const Vkm::App::BenchSystem* bench = plan
        ? &engine.addSystem<Vkm::App::BenchSystem>(BENCH_STAGE, std::move(*plan))
        : nullptr;
    if (args->view != Vkm::Engine::RenderMode::Lit) {
        Vkm::Engine::HostChrome::Display shown;
        shown.mode = args->view;
        engine.chrome().display = shown;
    }
    if (!benched) showPlayersWindow(engine);
    Vkm::Engine::loadFonts(engine.resources(), project.fonts);

    if (!host.playWorld()) return EXIT_FAILURE;
    engine.input().persistBindingsIn(Vkm::Engine::Roots::playerFile(project.name, "bindings.json"));
    if (!joinGame(host, *args)) return EXIT_FAILURE;

    host.run();
    return bench && !bench->passed() ? EXIT_FAILURE : EXIT_SUCCESS;
}

} // namespace

VKM_PLATFORM_PREFER_DISCRETE_GPU()

int main(int argc, char** argv) {
    Vkm::App::HostRole game;
    game.shownAs = Vkm::App::programName(argc, argv);
    game.plays   = Vkm::App::PlayedWorld{"play", "playing"};
    game.shows   = Vkm::App::Shows::Frames;

    const int status = Vkm::App::runHost(argc, argv, game, [&](Vkm::App::Host& host) {
        return play(argc, argv, host);
    });
    if (status == EXIT_SUCCESS) LOG_INFO("Shutdown successfully!");
    return status;
}
