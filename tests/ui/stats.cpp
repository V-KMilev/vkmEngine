// How the game runs, shown while the player chooses: each read is its label and what the last whole second held, or the lows of the latest frames.

#include <cmath>
#include <optional>
#include <string>
#include <vector>

#include "core/clock.h"
#include "core/frame/arrival/scene_change.h"
#include "core/player_settings.h"
#include "ecs/component/ui/ui_setting.h"
#include "ecs/component/ui/ui_stats.h"
#include "ecs/component/ui/ui_text.h"
#include "net/net_session.h"
#include "system/ui/stats_window.h"

#include "harness/check.h"
#include "harness/lockstep.h"
#include "harness/match.h"
#include "harness/scratch.h"
#include "harness/player.h"
#include "harness/screen.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

using Read  = UIStats::Read;
using Frame = StatsWindow::Frame;

const std::vector<Read> EVERY_READ = {
    Read::FrameRate, Read::Low1,    Read::Low01, Read::FrameTime, Read::Cpu,
    Read::Gpu,       Read::Latency, Read::Ping,  Read::Loss
};

std::string textOf(const StatsWindow& window, const std::vector<Read>& reads, bool stacked) {
    std::string text = "what it held before";
    window.write(reads, stacked, text);
    return text;
}

// The frame rate of frames that each last one fixed step.
std::string framesOf(const Clock& clock) {
    return "FPS " + std::to_string(std::lround(1.0f / clock.fixedStep()));
}

EntityId addStats(Scene& scene, EntityId canvas, UIStats stats = {}) {
    const EntityId shown = UI::text(scene, canvas, topLeft({100.0f, 100.0f}, {400.0f, 40.0f}), "");
    scene.add(shown, std::move(stats));
    return shown;
}

} // namespace

TEST("each read shows its label first, then what the last whole second held") {
    StatsWindow window;
    Frame frame;
    frame.times.worked       = 0.004;
    frame.link.roundTrip     = 0.032f;
    frame.link.packetsTaken  = 98;
    frame.link.packetsMissed = 2;
    // One frame of 1/32 s, then 124 of 1/128 s: 125 frames in a second, 8 ms each, and too few for a low of more than the slowest.
    for (int i = 0; i < 125; ++i) {
        frame.seconds       = i == 0 ? 1.0 / 32.0 : 1.0 / 128.0;
        frame.times.gpu     = i % 2 == 0 ? std::optional<double>(0.005) : std::nullopt;
        frame.times.latency = i % 4 == 0 ? std::optional<double>(0.012) : std::nullopt;
        CHECK(textOf(window, EVERY_READ, false).empty());
        window.add(frame);
    }

    const std::string line = "FPS 125  1% LOW 32 FPS  0.1% LOW 32 FPS  FRAME 8.0 MS  CPU 4.0 MS  "
        "GPU 5.0 MS  LATENCY 12 MS  PING 32 MS  LOSS 2.0%";
    CHECK(textOf(window, EVERY_READ, false) == line);
    const std::string stacked = "FPS 125\n1% LOW 32 FPS\n0.1% LOW 32 FPS\nFRAME 8.0 MS\nCPU 4.0 MS\n"
        "GPU 5.0 MS\nLATENCY 12 MS\nPING 32 MS\nLOSS 2.0%";
    CHECK(textOf(window, EVERY_READ, true) == stacked);
    CHECK(textOf(window, {Read::Ping, Read::FrameRate}, false) == "PING 32 MS  FPS 125");
    CHECK(textOf(window, {}, false).empty());
}

TEST("a time shows a tenth under ten and wholes from ten on, and the text changes only when a whole second closes") {
    StatsWindow window;
    Frame frame;
    frame.seconds      = 0.25;
    frame.times.worked = 0.00996;
    for (int i = 0; i < 4; ++i) window.add(frame);
    CHECK(textOf(window, {Read::Cpu}, false) == "CPU 10 MS");

    frame.times.worked = 0.00994;
    for (int i = 0; i < 3; ++i) window.add(frame);
    CHECK(textOf(window, {Read::Cpu}, false) == "CPU 10 MS");
    window.add(frame);
    CHECK(textOf(window, {Read::Cpu}, false) == "CPU 9.9 MS");
}

TEST("a read that nothing measured is left out, and a frame that lasts no time is not counted") {
    StatsWindow window;
    Frame frame;
    window.add(frame);
    frame.seconds = 0.125;
    for (int i = 0; i < 8; ++i) window.add(frame);
    CHECK(textOf(window, EVERY_READ, false) == "FPS 8  1% LOW 8 FPS  0.1% LOW 8 FPS  FRAME 125 MS");
    const std::vector<Read> unmeasured = {Read::Cpu, Read::Gpu, Read::Latency, Read::Ping, Read::Loss};
    CHECK(textOf(window, unmeasured, true).empty());
}

TEST("the lows are the frame rates of the slowest 1% and 0.1% of the latest frames, and a hitch leaves them once LOW_FRAMES frames follow it") {
    StatsWindow window;
    const std::vector<Read> lows = {Read::Low1, Read::Low01};
    const auto add = [&](int count, double seconds) {
        Frame frame;
        frame.seconds = seconds;
        for (int i = 0; i < count; ++i) window.add(frame);
    };
    REQUIRE(StatsWindow::LOW_FRAMES == 1000);
    // 990 frames of 1/128 s, nine of 1/64 s and a hitch of 1/8 s, which closes the eighth second.
    add(990, 1.0 / 128.0);
    add(9, 1.0 / 64.0);
    add(1, 1.0 / 8.0);
    // The slowest ten average (9/64 + 1/8) / 10 s, 38 a second, and the slowest one is 1/8 s.
    CHECK(textOf(window, lows, false) == "1% LOW 38 FPS  0.1% LOW 8 FPS");

    // A second more drops the oldest frames, and the hitch is still among the latest.
    add(128, 1.0 / 128.0);
    CHECK(textOf(window, lows, false) == "1% LOW 38 FPS  0.1% LOW 8 FPS");
    add(896, 1.0 / 128.0);
    CHECK(textOf(window, lows, false) == "1% LOW 128 FPS  0.1% LOW 128 FPS");
}

TEST("the frames behind the loading screen count in no low, and the lows start again as it lifts") {
    StatsWindow window;
    const std::vector<Read> lows = {Read::Low1, Read::Low01};
    const auto aSecond = [&](int frames, bool covered) {
        Frame frame;
        frame.seconds = 1.0 / frames;
        frame.covered = covered;
        for (int i = 0; i < frames; ++i) window.add(frame);
        return textOf(window, lows, false);
    };
    CHECK(aSecond(128, false) == "1% LOW 128 FPS  0.1% LOW 128 FPS");
    CHECK(aSecond(8, true).empty());
    CHECK(aSecond(128, false) == "1% LOW 128 FPS  0.1% LOW 128 FPS");

    // As the UI counts them.
    Screen screen;
    choose(screen.frame.player, [](PlayerSettings& chosen) { chosen.showStats = true; });
    const EntityId canvas    = UI::canvas(screen.scene(), "HUD");
    const EntityId stats     = addStats(screen.scene(), canvas, UIStats{{Read::Low1}});
    const std::string& shown = screen.scene().get<UIText>(stats).text;
    screen.frame.sceneChange.setScreenCovers(true);
    screen.showASecond();
    CHECK(shown.empty());
    screen.frame.sceneChange.setScreenCovers(false);
    screen.showASecond();
    CHECK(shown.rfind("1% LOW ", 0) == 0);
}

TEST("the stats allocate nothing as a second closes and as they are written, once the kept text is long enough") {
    StatsWindow window;
    Frame frame;
    frame.seconds        = 1.0 / 128.0;
    frame.times.worked   = 0.004;
    frame.times.gpu      = 0.005;
    frame.times.latency  = 0.012;
    frame.link.roundTrip = 0.032f;
    std::string text;
    const auto aSecond = [&] {
        for (int i = 0; i < 128; ++i) {
            frame.link.packetsTaken += 10;
            window.add(frame);
            window.write(EVERY_READ, true, text);
        }
    };
    aSecond();
    REQUIRE(text.find("\nLOSS 0.0%") != std::string::npos);

    const uint64_t before = allocations();
    aSecond();
    CHECK(allocations() == before);
}

TEST("loss is the share of the server's packets missed in the last second, none with none sent, counted anew for a new connection") {
    StatsWindow window;
    const std::vector<Read> loss = {Read::Loss};
    const auto aSecond = [&](uint64_t taken, uint64_t missed) {
        Frame frame;
        frame.seconds            = StatsWindow::SECONDS;
        frame.link.packetsTaken  = taken;
        frame.link.packetsMissed = missed;
        window.add(frame);
        return textOf(window, loss, false);
    };
    CHECK(aSecond(100, 0) == "LOSS 0.0%");
    CHECK(aSecond(190, 10) == "LOSS 10%");
    CHECK(aSecond(190, 10).empty());
    CHECK(aSecond(48, 2) == "LOSS 4.0%");
}

TEST("stats show once the frames of a second have passed while the player shows them, and hide with all below them while not") {
    Screen screen;
    addEngineFont(screen.frame.resources);
    Scene& scene = screen.scene();
    const EntityId canvas = UI::canvas(scene, "HUD");
    const EntityId stats  = addStats(scene, canvas);
    const EntityId column = addStats(scene, canvas, UIStats{{Read::FrameRate, Read::FrameTime}, true});
    UI::text(scene, stats, topLeft({0.0f, 40.0f}, {400.0f, 40.0f}), "BELOW");
    const EntityId show = UI::toggle(scene, canvas, topLeft({100.0f, 300.0f}, {80.0f, 40.0f}), false);
    scene.add(show, UISetting{UISetting::Choice::ShowStats});
    CHECK(glyphsIn(screen.show()) == 0);

    screen.click(screen.middleOf(show));
    CHECK(screen.frame.player.settings().showStats);
    screen.showASecond();
    const Clock& clock = screen.frame.clock;
    CHECK(glyphsIn(screen.show()) > 0);
    CHECK(scene.get<UIText>(stats).text == framesOf(clock));
    CHECK(scene.get<UIText>(column).text.rfind(framesOf(clock) + "\nFRAME ", 0) == 0);

    choose(screen.frame.player, [](PlayerSettings& chosen) { chosen.showStats = false; });
    CHECK(glyphsIn(screen.show()) == 0);
}

TEST("stats show the ping and the loss beside the frame rate once a client measures them, and the frame rate alone offline") {
    Match  match;
    Game&  client = match.client;
    Scene& scene  = client.scene();
    client.engine().chrome().viewport = {0, 0, 1920, 1080};
    choose(client.engine().player(), [](PlayerSettings& chosen) { chosen.showStats = true; });
    const UIStats reads{{Read::FrameRate, Read::Ping, Read::Loss}};
    // In the same slots at both ends, as every end loads the same world.
    addStats(match.server.scene(), UI::canvas(match.server.scene(), "HUD"), reads);
    const EntityId stats = addStats(scene, UI::canvas(scene, "HUD"), reads);
    const auto     shown = [&] { return scene.get<UIText>(stats).text; };

    // Each frame runs one tick, so a second is TICK_RATE frames.
    const auto  second  = static_cast<int>(TICK_RATE);
    const auto  offline = framesOf(client.clock());
    std::string online;
    const int measured = runLockstepUntil({&match.server, &client}, 10 * second, [&](int frame) {
        if (frame == second + 2) {
            CHECK(shown() == offline);
            REQUIRE(client.join(loopback(match.port), TICK_RATE));
        }
        if (frame <= second + 2) return false;
        online = shown();
        return online.find("  PING ") != std::string::npos;
    });
    REQUIRE(measured > 0);
    const std::string ping = offline + "  PING ";
    const std::string loss = " MS  LOSS 0.0%";
    CHECK(online.rfind(ping, 0) == 0);
    REQUIRE(online.size() > ping.size() + loss.size());
    CHECK(online.compare(online.size() - loss.size(), loss.size(), loss) == 0);
}
