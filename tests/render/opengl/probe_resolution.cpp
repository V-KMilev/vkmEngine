// Every reflection probe is captured at the frame's RenderSettings::probeResolution, which the project, a game or a tier sets.

#include <string>
#include <vector>

#include "harness/check.h"
#include "harness/scratch.h"
#include "render/opengl/gpu.h"
#include "render/opengl/scenery.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

std::vector<std::string> bakedSizes() {
    const std::string log  = logText();
    const std::string said = "Reflection probe baked: layer ";
    std::vector<std::string> sizes;
    for (size_t at = log.find(said); at != std::string::npos; at = log.find(said, at + said.size())) {
        const size_t from = log.find(", ", at) + 2;
        sizes.push_back(log.substr(from, log.find(" a face", from) - from));
    }
    return sizes;
}

} // namespace

TEST_WITH_INFO_LOG("every probe is captured at the frame's probe resolution, and again at a new one") {
    Screen screen;
    Scene& scene = screen.scene();
    yard(scene, screen.resources());
    for (const float x : {-2.0f, 2.0f}) {
        const EntityId probe = scene.createEntity();
        Transform at;
        at.position = {x, 1.0f, 2.0f};
        scene.add(probe, at);
        ReflectionProbe captured;
        captured.halfExtents = {1.5f, 1.0f, 1.5f};
        scene.add(probe, captured);
    }

    RenderSettings look = screen.graphics().settings();
    look.probeResolution = 256;
    screen.graphics().set(look);
    size_t before = 0;
    screen.play(2, [&](int frame) {
        if (frame != 1) return;
        before               = bakedSizes().size();
        look.probeResolution = 128;
        screen.graphics().set(look);
        screen.freezeUntilReady();
    });

    const std::vector<std::string> sizes = bakedSizes();
    REQUIRE(before >= 2u);
    REQUIRE(sizes.size() >= before + 2u);
    for (size_t i = 0; i < before; ++i) CHECK(sizes[i] == "256");
    for (size_t i = before; i < sizes.size(); ++i) CHECK(sizes[i] == "128");
    CHECK(screen.readiness().ready());
}
