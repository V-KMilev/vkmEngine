#define VKM_LOG_CATEGORY "SERVER"

#include <cstdint>
#include <cstdlib>
#include <optional>
#include <string>

#include "vkm_log/logger.h"

#include "vkm_network/address.h"

#include "vkm_platform/time/frame_pacer.h"

#include "io/project/project.h"
#include "net/net_session.h"
#include "system/script/module/script_module.h"

#include "engine.h"
#include "host.h"
#include "host_boot.h"

namespace {

std::optional<uint16_t> readPort(int argc, char** argv) {
    uint16_t port = 0;
    for (int i = Vkm::App::firstFlagIndex(argc, argv); i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--port") {
            if (i + 1 >= argc) {
                LOG_ERROR("--port needs a number to serve on");
                return std::nullopt;
            }
            if (!Vkm::Network::Address::parsePort(argv[++i], port)) {
                LOG_ERROR("'%s' is not a port to serve on", argv[i]);
                return std::nullopt;
            }
        } else {
            LOG_ERROR("Unrecognized argument '%s'", arg.c_str());
            LOG_ERROR("Usage: %s [project] [--port N]", Vkm::App::programName(argc, argv).c_str());
            return std::nullopt;
        }
    }
    return port;
}

int serve(int argc, char** argv, Vkm::App::Host& host) {
    const std::optional<uint16_t> port = readPort(argc, argv);
    if (!port) return EXIT_FAILURE;
    if (!host.start()) return EXIT_FAILURE;

    const Vkm::Engine::Project& project = host.project();
    Vkm::Engine::Engine& engine = host.engine();
    // No window sets the pace of a server, so it runs its frames at its tick rate.
    engine.pacer().setRate(static_cast<int>(project.tickRate));
    if (!host.playWorld()) return EXIT_FAILURE;

    if (!host.module().setupNetwork(engine.net(), engine.carried())) {
        LOG_ERROR(
            "Project '%s' has no vkmSetupNetwork entry, so it cannot take players",
            project.name.c_str()
        );
        return EXIT_FAILURE;
    }
    if (!engine.net().serve(*port != 0 ? *port : project.netPort, project.maxPlayers)) return EXIT_FAILURE;

    LOG_INFO(
        "Serving '%s' at %u Hz for up to %u player(s)",
        project.name.c_str(),
        project.tickRate,
        project.maxPlayers
    );
    host.run();
    return EXIT_SUCCESS;
}

} // namespace

int main(int argc, char** argv) {
    Vkm::App::HostRole server;
    server.plays = Vkm::App::PlayedWorld{"serve", "serving"};

    const int status = Vkm::App::runHost(argc, argv, server, [&](Vkm::App::Host& host) {
        return serve(argc, argv, host);
    });
    if (status == EXIT_SUCCESS) LOG_INFO("Stopped serving");
    return status;
}
