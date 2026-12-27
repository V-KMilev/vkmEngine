// A skinned mesh, posed on the GPU by its rig's palette.

#include "harness/check.h"
#include "harness/projects.h"
#include "render/opengl/gpu.h"
#include "render/opengl/scenery.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

TEST("a skinned mesh at rest draws as the same mesh unskinned") {
    Screen screen;
    Scene& scene = screen.scene();
    ResourceManager& r = screen.resources();
    const Yard seen = yard(scene, r);

    const MeshHandle plain = scene.get<Mesh>(seen.red).mesh;
    showPosed(scene, r, seen.red);

    const std::vector<Picture> frames = screen.shots({
        [&] { scene.get<Mesh>(seen.red).mesh = plain; },
    });

    REQUIRE(frames.size() == 2u);
    CHECK(lit(frames[0]) > 0.99f);
    CHECK(differing(frames[0], frames[1]) < 0.001f);
}
