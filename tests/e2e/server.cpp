// vkm_server, run as a user runs it, and a player in this process who joins it.

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <optional>
#include <string>
#include <system_error>
#include <thread>

#if !defined(_WIN32)
    #include <csignal>
    #include <fcntl.h>
    #include <sys/wait.h>
    #include <unistd.h>
#endif

#include "vkm_network/address.h"
#include "vkm_network/udp_socket.h"
#include "vkm_platform/process/child_process.h"

#include "core/input_map.h"
#include "ecs/component/scene/transform.h"
#include "ecs/scene.h"
#include "host.h"
#include "io/asset/asset_folder.h"
#include "io/asset/engine_assets.h"
#include "io/project/project.h"
#include "io/project/roots.h"
#include "net/net_session.h"
#include "net/wire/codecs.h"
#include "net/wire/protocol.h"
#include "system/script/module/script_module.h"

#include "e2e/game_project.h"
#include "e2e/hosts.h"
#include "fixture/fixture.h"
#include "harness/check.h"
#include "harness/game.h"
#include "harness/projects.h"
#include "harness/scratch.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;
using namespace Vkm::Network;
using namespace Vkm::Platform;

namespace {

uint16_t freePort() {
    UdpSocket probe;
    REQUIRE(probe.open(0));
    return probe.localPort();
}

void serveOnFreePort(const std::function<std::string(uint16_t port)>& serve) {
    while (countIn(serve(freePort()), "Cannot serve on port") > 0) {}
}

bool saysServing(const std::string& text) { return countIn(text, "Serving '") > 0; }

struct Server {
    ChildProcess process;
    uint16_t     port    = 0;
    std::string  output;  ///< What it has printed so far, on stderr.
    bool         serving = false;

    explicit Server(const std::filesystem::path& root) {
        noDisplay();
        serveOnFreePort([&](uint16_t free) {
            port = free;
            output.clear();
            REQUIRE(process.start(SERVER, {root.string(), "--port", std::to_string(port)}));
            const auto servingOrEnded = [&] {
                output += process.takeOutput();
                return saysServing(output) || !process.running();
            };
            WAIT_FOR(servingOrEnded());
            output += process.takeOutput();
            serving = saysServing(output);
            if (!serving) process.stop();
            return output;
        });
        if (!serving) std::printf("%s", output.c_str());
    }

    void terminate() {
        process.stop();
        output += process.takeOutput();
    }
};

std::filesystem::path servedProject(const std::string& behavior = "") {
    const std::filesystem::path root = openProject("game");
    writeProjectFile("scenes/main.json");
    const std::string crate = copyShape(EngineShapes::CUBE, "crate");
    authorScene("scenes/main.json", {{"Crate", crate, {0.0f, 0.5f, 0.0f}, 1.0f, "", behavior}});
    installModule("game_v1");
    const Ran cook = runProgram(COOK, {root.string()});
    REQUIRE(cook.exit == 0);
    std::error_code ec;
    std::filesystem::remove_all(root / Roots::Folder::assets, ec);
    REQUIRE(!std::filesystem::exists(root / Roots::Folder::assets));
    return root;
}

NetSession& givenGame(Game& client, const Project& project) {
    const InputMap& input = client.engine().input();
    NetSession& net = client.engine().net();
    net.setGame(project.tickRate, project.maxLag, input.actionCount(), input.actionFingerprint());
    return net;
}

void playAgainst(Game& client, const std::function<bool()>& done) {
    client.run(60 * 60, [&](int) {
        std::this_thread::sleep_for(std::chrono::milliseconds(16));
        if (done()) client.engine().quit();
    });
}

} // namespace

TEST("vkm_server serves a project with no display, seats a player who joins, and on SIGTERM says goodbye and stops") {
    const std::filesystem::path root = servedProject();
    Server server(root);
    REQUIRE(server.serving);

    AssetFolder::project().open();
    ScriptModule module;
    REQUIRE(Vkm::App::bootGameplayModule(module, "playing"));
    Project project = loadProject(root).value_or(Project{});
    Game client;
    client.engine().open(project);
    REQUIRE(Vkm::App::bootPlayedWorld(client.engine(), "play"));
    NetSession& net = client.engine().net();
    REQUIRE(module.setupNetwork(net, client.engine().carried()));
    REQUIRE(client.join(Address{0x7F000001u, server.port}, project.tickRate));

    // Read while the client runs, because it closes its own session when it stops.
    glm::vec3   seatedAt(0.0f);
    bool stopped = false;
    bool dropped = false;
    NetEnd why   = NetEnd::None;
    playAgainst(client, [&] {
        const Transform* mine = client.scene().tryGet<Transform>(net.localEntity());
        if (!stopped && net.isPlaying() && mine && mine->position.x > 1.0f) {
            seatedAt = mine->position;
            stopped  = true;
            server.terminate();
        }
        dropped = stopped && net.isDisconnected();
        why     = net.ending();
        return dropped;
    });

    REQUIRE(stopped);
    // Player 1 stands 3 m along X (tests/fixture/game.cpp).
    CHECK_NEAR(seatedAt, glm::vec3(3.0f, 0.0f, 0.0f), 1e-3f);
    CHECK(countIn(server.output, "Player 1 joined") == 1);
    CHECK(dropped);
    CHECK(why == NetEnd::ServerClosed);
    CHECK(countIn(server.output, "Stopped serving") == 1);
}

TEST("a server refuses a player whose game replicates other types, and both ends say what they hold") {
    const std::filesystem::path root = servedProject();
    Server server(root);
    REQUIRE(server.serving);

    // Without the game's module only the engine's types replicate.
    AssetFolder::project().open();
    registerEngineNetTypes();
    Project project = loadProject(root).value_or(Project{});
    Game client;
    client.engine().open(project);
    REQUIRE(Vkm::App::bootPlayedWorld(client.engine(), "play"));
    NetSession& net = client.engine().net();
    REQUIRE(client.join(Address{0x7F000001u, server.port}, project.tickRate));

    bool seated  = false;
    bool refused = false;
    playAgainst(client, [&] {
        seated  = net.isPlaying();
        refused = net.isDisconnected();
        return seated || refused;
    });
    server.terminate();

    CHECK(!seated);
    CHECK(refused);
    CHECK(net.ending() == NetEnd::Refused);
    CHECK(net.refusal() == NetRefusal::Mismatch);
    CHECK(countInLog("This end replicates: ") == 1);
    CHECK(countInLog("Health") == 0);
    CHECK(countIn(server.output, ": a different build or project. This end replicates: ") == 1);
    CHECK(countIn(server.output, ", Health") >= 2);
    CHECK(countIn(server.output, "Stopped serving") == 1);
}

TEST("two servers on one project each keep a log of their own") {
    const std::filesystem::path root = servedProject();
    Server first(root);
    REQUIRE(first.serving);
    Server second(root);
    REQUIRE(second.serving);
    // Named after the program, as it was started.
    const std::string program   = SERVER.stem().string();
    const std::string firstLog  = readText(root / Roots::Folder::logs / (program + ".log"));
    const std::string secondLog = readText(root / Roots::Folder::logs / (program + "-2.log"));
    first.terminate();
    second.terminate();

    // One banner for each host.
    const std::string banner = std::string(VKM_ENGINE_NAME) + ": ";
    CHECK(countIn(firstLog, banner) == 1);
    CHECK(countIn(secondLog, banner) == 1);
}

TEST("a host ends the thread pool before it unmaps the game's module, so a task the game left running ends on code still there") {
    // The task keeps a worker busy until the pool has begun to shut down (tests/fixture/game.cpp). With the module unmapped by then, it would run code that is gone.
    const std::filesystem::path root = servedProject("Straggler");
    Ran host;
    serveOnFreePort([&](uint16_t port) {
        host = runProgram(SERVER, {root.string(), "--port", std::to_string(port)});
        return host.output;
    });

    CHECK(host.exit == 0);
    CHECK(countIn(host.output, "The straggler ended") == 1);
}

#if !defined(_WIN32)
namespace {

// Starts vkm_server as a shell starts a background job: with SIGINT ignored, which exec keeps.
pid_t startInBackground(const std::filesystem::path& root, uint16_t port, const std::filesystem::path& gate) {
    const std::string program = SERVER.string();
    const std::string project = root.string();
    const std::string number  = std::to_string(port);
    noDisplay();

    setenv("VKM_FIXTURE_LOAD_GATE", gate.string().c_str(), 1);
    const pid_t host = fork();
    if (host == 0) {
        // Before the exec, only functions that a forked child of a threaded process may call are used.
        std::signal(SIGINT, SIG_IGN);
        const int quiet = open("/dev/null", O_WRONLY);
        dup2(quiet, STDOUT_FILENO);
        dup2(quiet, STDERR_FILENO);
        execl(
            program.c_str(),
            program.c_str(),
            project.c_str(),
            "--port",
            number.c_str(),
            static_cast<char*>(nullptr)
        );
        _exit(127);
    }
    unsetenv("VKM_FIXTURE_LOAD_GATE");
    REQUIRE(host > 0);
    return host;
}

std::optional<int> interruptBoot(pid_t host, const std::filesystem::path& log, const std::filesystem::path& gate) {
    const std::string banner = std::string(VKM_ENGINE_NAME) + ": ";
    WAIT_FOR(countIn(readText(log), banner) > 0);
    kill(host, SIGINT);
    writeText(gate, "");

    int status = 0;
    WAIT_FOR(waitpid(host, &status, WNOHANG) == host);
    return WIFEXITED(status) ? std::optional<int>(WEXITSTATUS(status)) : std::nullopt;
}

} // namespace
#endif

TEST("a server stopped while it boots ends at its first frame, though it was started with SIGINT ignored") {
#if defined(_WIN32)
    skip("a SIGINT its parent ignored is POSIX's");
#else
    const std::filesystem::path root = servedProject();
    const std::filesystem::path log  = root / Roots::Folder::logs / (SERVER.stem().string() + ".log");
    const std::filesystem::path gate = scratch() / "gate";
    std::optional<int> code;
    serveOnFreePort([&](uint16_t port) {
        // The log of the last try could be mistaken for this one's.
        std::error_code ec;
        std::filesystem::remove(log, ec);
        std::filesystem::remove(gate, ec);
        code = interruptBoot(startInBackground(root, port, gate), log, gate);
        return readText(log);
    });

    CHECK(code == 0);
    CHECK(countIn(readText(log), "Stopped serving") == 1);
#endif
}

TEST("a game whose server ends as it starts is told so") {
    noDisplay();
    openProject("empty");  // no server can serve it
    Game game;
    NetSession& net = givenGame(game, Project{});
    REQUIRE(net.host(freePort()));
    playAgainst(game, [&] { return net.isDisconnected(); });
    CHECK(net.ending() == NetEnd::ServerEnded);
}

#if defined(__linux__)
TEST("leaving a hosted game holds up no frame, though its server does not answer, and the next one starts once that server is gone") {
    noDisplay();
    openProject("empty");
    Game game;
    NetSession& net     = givenGame(game, Project{});
    const uint16_t port = freePort();
    REQUIRE(net.host(port));
    pid_t server = 0;
    std::ifstream("/proc/thread-self/children") >> server;
    REQUIRE(server > 0);
    REQUIRE(::kill(server, SIGSTOP) == 0);
    siginfo_t stopped{};
    REQUIRE(::waitid(P_PID, server, &stopped, WSTOPPED | WEXITED | WNOWAIT) == 0);
    REQUIRE(stopped.si_code == CLD_STOPPED);

    const auto left = std::chrono::steady_clock::now();
    net.close();
    CHECK(std::chrono::steady_clock::now() - left < ChildProcess::DEFAULT_GRACE / 2);
    REQUIRE(net.host(port));
    CHECK(::kill(server, 0) != 0);
}
#endif

TEST("a game that hosts from its menu starts its server beside it, plays there, and stops it as it leaves") {
    const std::string program = Roots::serverProgram().stem().string();
    const std::filesystem::path root = servedProject();
    const std::filesystem::path log  = root / Roots::Folder::logs / (program + ".log");
    noDisplay();
    AssetFolder::project().open();
    ScriptModule module;
    REQUIRE(Vkm::App::bootGameplayModule(module, "playing"));
    Project project = loadProject(root).value_or(Project{});
    bool seated     = false;
    serveOnFreePort([&](uint16_t port) {
        // The log of the last try could be mistaken for this one's.
        std::error_code ec;
        std::filesystem::remove(log, ec);
        Game client;
        client.engine().open(project);
        REQUIRE(Vkm::App::bootPlayedWorld(client.engine(), "play"));
        NetSession& net = givenGame(client, project);
        REQUIRE(module.setupNetwork(net, client.engine().carried()));
        REQUIRE(net.host(port));

        playAgainst(client, [&] {
            seated = net.isPlaying();
            return seated || net.isDisconnected();
        });
        net.close();
        return readText(log);
    });

    const std::string served = readText(log);
    CHECK(seated);
    CHECK(countIn(served, "Player 1 joined") == 1);
    CHECK(countIn(served, "Stopped serving") == 1);
}
