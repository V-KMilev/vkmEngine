// The editor's previews on the GPU, asked for as the editor asks (preview/preview_framing.h): an asset on the previews' stage, and a texture's picture.

#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <utility>
#include <vector>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include "vkm_opengl/core/gl.h"
#include "vkm_opengl/shader/shader_builds.h"

#include "core/frame_work.h"
#include "ecs/settings/environment.h"
#include "gl_backend.h"
#include "io/asset/engine_assets.h"
#include "io/project/render_settings.h"
#include "offline/gl_sky.h"
#include "preview/preview_assets.h"
#include "preview/preview_framing.h"
#include "resource/asset/texture_asset.h"
#include "resource/resource_manager.h"
#include "system/render/editor_render_hooks.h"
#include "system/render/render_backend.h"

#include "harness/check.h"
#include "harness/projects.h"
#include "render/opengl/gpu.h"
#include "render/opengl/scenery.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

constexpr uint32_t SIDE = 256;  ///< A tile's side, in pixels.

const glm::vec3 DARK = displayRGB(PREVIEW_SHADE) * 255.0f;  ///< The stage's dark, in levels.

Picture readBack(GpuTextureId drawn, uint32_t width, uint32_t height) {
    Picture picture;
    if (drawn == 0) return picture;

    const size_t row = static_cast<size_t>(width) * 4;
    std::vector<uint8_t> rgba(row * height);
    glGetTextureImage(
        static_cast<GLuint>(drawn),
        0,
        GL_RGBA,
        GL_UNSIGNED_BYTE,
        static_cast<GLsizei>(rgba.size()),
        rgba.data()
    );
    picture.width  = width;
    picture.height = height;
    picture.rgb.reserve(static_cast<size_t>(width) * height * 3);
    for (uint32_t y = height; y-- > 0;) {
        for (uint32_t x = 0; x < width; ++x) {
            const uint8_t* texel = &rgba[y * row + static_cast<size_t>(x) * 4];
            picture.rgb.insert(picture.rgb.end(), texel, texel + 3);
        }
    }
    return picture;
}

// Asks once a frame until it draws, as the editor does: the studio's image loads on a worker, and the room is made a piece at a time.
Picture preview(Screen& screen, const PreviewRequest& request) {
    EditorRenderHooks* hooks = screen.backend().editorHooks();
    GpuTextureId drawn = hooks->renderPreview(request, screen.resources());
    const auto drawnInAFrame = [&] {
        screen.game().engine().work().beginFrame(std::chrono::steady_clock::now(), 0.0f, true);
        drawn = hooks->renderPreview(request, screen.resources());
        return drawn != 0;
    };
    if (drawn == 0) WAIT_FOR(drawnInAFrame());
    return readBack(drawn, request.width, request.height);
}

PreviewRequest tileOf(
    const ResourceManager& resources,
    uint64_t key,
    MeshHandle mesh,
    MaterialHandle material,
    PreviewBackground background = PreviewBackground::Dark,
    glm::uvec2 size = glm::uvec2(SIDE)
) {
    PreviewRequest request;
    request.key    = key;
    request.width  = size.x;
    request.height = size.y;
    request.draws  = {{mesh, material}};
    const Math::AABB box = previewBox(resources, request.draws);
    PreviewFraming framing;
    framing.frame(box, framing.distance);
    framing.background = background;
    framing.apply(request, box);
    return request;
}

glm::vec3 patch(const Picture& picture, uint32_t x, uint32_t y, uint32_t side = 8) {
    return picture.mean({x, y, x + side, y + side});
}

} // namespace

TEST("a preview stands on the editor's dark under either tonemap, and is the same picture under another sun") {
    Screen screen;
    Scene& scene = screen.scene();
    ResourceManager& r = screen.resources();
    yard(scene, r);
    const MeshHandle     ball = r.add(engineShape(EngineShapes::SPHERE), "test:preview ball");
    const MaterialHandle gold = material(r, "test:preview gold", {1.0f, 0.77f, 0.34f}, 0.3f, 1.0f);

    std::vector<Picture> seen;
    const std::function<void()> look = [&] { seen.push_back(
        preview(screen, tileOf(r, seen.size() + 1, ball, gold))
    ); };
    screen.shots({
        [&] {
            look();
            scene.environment().sky.sunAzimuth += 120.0f;
            scene.environment().sky.sunElevation = 8.0f;
        },
        [&] {
            look();
            RenderSettings settings = screen.graphics().settings();
            settings.tonemap = Tonemap::Hable;
            screen.graphics().set(settings);
        },
        look,
    });

    REQUIRE(seen.size() == 3u);
    for (const Picture& picture : seen) {
        REQUIRE(picture.width == SIDE);
        // The top corners are backdrop alone: above the floor's light, clear of the ball.
        CHECK(glm::length(patch(picture, 2, 2) - DARK) < 3.0f);
        CHECK(glm::length(patch(picture, SIDE - 10, 2) - DARK) < 3.0f);
        CHECK(luminance(patch(picture, SIDE / 2 - 4, SIDE / 2 - 4)) > 40.0f);
    }
    CHECK(differing(seen[0], seen[1], 2) < 0.001f);
    CHECK(differing(seen[0], seen[2]) > 0.02f);
}

TEST("a preview under the scene's sky is out of date once another sky is baked, and one on the stage is not") {
    constexpr int MOST = 3000;  // The most frames it plays; it only stops a hang.
    Screen screen;
    Scene& scene = screen.scene();
    yard(scene, screen.resources());
    const EditorRenderHooks& hooks = *screen.backend().editorHooks();
    const GLSky& sky = screen.gl().sky();
    const auto looks = [&hooks] { return std::array{hooks.previewLook(false), hooks.previewLook(true)}; };
    std::array<uint64_t, 2> before{}, after{};  // On the stage, and under the sky.
    bool changed = false;
    bool asked   = false;
    screen.play(MOST, [&](int) {
        if (!changed) {
            if (sky.baking() || !screen.readiness().ready()) return;
            before = looks();
            // Of what a preview takes from the scene, only the baked sky holds it.
            scene.environment().night.radiance = glm::vec3(0.5f);
            changed = true;
            return;
        }
        asked = asked || sky.baking();
        if (!asked || sky.baking()) return;
        after = looks();
        screen.finish();
    });
    CHECK(after[0] == before[0]);
    CHECK(after[1] != before[1]);
}

TEST("an asset shades the floor it stands on, and a clear one shows the floor through it") {
    Screen screen;
    ResourceManager& r = screen.resources();
    yard(screen.scene(), r);
    const MeshHandle ball = r.add(engineShape(EngineShapes::SPHERE), "test:preview ball");
    // White whatever the light, so that where the ball ends is plain to find.
    MaterialAsset plain;
    plain.type = MaterialType::Unlit;
    const MaterialHandle white = r.add(std::move(plain), "test:preview white");
    MaterialAsset glass;
    glass.type   = MaterialType::Transparent;
    glass.albedo = {0.9f, 0.95f, 1.0f, 0.5f};
    const MaterialHandle clear = r.add(std::move(glass), "test:preview glass");

    // Each ball on the dark and on the gray: [0] and [1] the white one, [2] and [3] the clear one.
    std::vector<Picture> seen;
    screen.shots({
        [&] {
            const PreviewBackground backgrounds[] = {PreviewBackground::Dark, PreviewBackground::Gray};
            uint64_t key = 0;
            for (const MaterialHandle material : {white, clear}) {
                for (const PreviewBackground background : backgrounds) {
                    seen.push_back(preview(screen, tileOf(r, ++key, ball, material, background)));
                }
            }
        },
    });
    REQUIRE(seen.size() == 4u);
    for (const Picture& picture : seen) REQUIRE(picture.width == SIDE);

    // Under the ball the floor is darker than beside it, at the same height in the picture.
    const Picture& solid = seen[0];
    uint32_t foot = 0;
    for (uint32_t y = SIDE / 2; y < SIDE; ++y) {
        if (luminance(solid.at(SIDE / 2, y)) > 128.0f) foot = y;
    }
    REQUIRE(foot > SIDE / 2);
    REQUIRE(foot + 14 < SIDE);
    const float under  = luminance(patch(solid, SIDE / 2 - 4, foot + 4));
    const float beside = luminance(patch(solid, 6, foot + 4));
    CHECK(beside > 12.0f);
    CHECK(under < 0.7f * beside);

    // From the dark backdrop to the gray, the white ball's middle keeps its color, and the half-clear ball's shows part of the change.
    const uint32_t middle = SIDE / 2 - 4;
    const float backdrops = glm::length(patch(seen[1], 2, 2) - patch(seen[0], 2, 2));
    REQUIRE(backdrops > 100.0f);
    CHECK(glm::length(patch(seen[1], middle, middle) - patch(seen[0], middle, middle)) < 0.03f * backdrops);
    const float through = glm::length(
        patch(seen[3], middle, middle) - patch(seen[2], middle, middle)
    ) / backdrops;
    CHECK(through > 0.25f);
    CHECK(through < 0.75f);
}

TEST("a preview shows its own parts where they stand, whatever the one before it showed") {
    Screen screen;
    ResourceManager& r = screen.resources();
    yard(screen.scene(), r);
    const MeshHandle ball = r.add(engineShape(EngineShapes::SPHERE), "test:preview ball");
    MaterialAsset plain;
    plain.type = MaterialType::Unlit;
    const MaterialHandle white = r.add(std::move(plain), "test:preview white");

    // A ball in the middle, then through the same camera two small ones beside it, a prefab's parts.
    const PreviewRequest one = tileOf(r, 1, ball, white);
    PreviewRequest two = one;
    two.key = 2;
    two.draws.clear();
    const glm::vec3 across = 0.35f * glm::vec3(one.camera.view[0][0], one.camera.view[1][0], one.camera.view[2][0]);
    for (const glm::vec3& at : {-across, across}) {
        const glm::mat4 there = glm::translate(glm::mat4(1.0f), at);
        two.draws.push_back({ball, white, glm::scale(there, glm::vec3(0.3f))});
    }
    std::vector<Picture> seen;
    const auto look = [&](const PreviewRequest& request) { seen.push_back(preview(screen, request)); };
    screen.shots({[&] {
        look(one);
        look(two);
        look(one);
    }});
    REQUIRE(seen.size() == 3u);

    // Whether the picture is white at a point, as only the balls are.
    const auto shows = [&](const Picture& picture, const glm::vec3& point) {
        const glm::vec4 clip = one.camera.viewProjection * glm::vec4(point, 1.0f);
        const glm::vec2 at   = (0.5f + 0.5f * glm::vec2(clip.x, -clip.y) / clip.w) * static_cast<float>(SIDE);
        return luminance(patch(picture, static_cast<uint32_t>(at.x) - 4, static_cast<uint32_t>(at.y) - 4)) > 128.0f;
    };
    for (const Picture* alone : {&seen[0], &seen[2]}) CHECK(shows(*alone, glm::vec3(0.0f)));
    CHECK(shows(seen[1], -across));
    CHECK(shows(seen[1], across));
    CHECK(!shows(seen[1], glm::vec3(0.0f)));
}

TEST("glass in a picture shows what is behind it, the rest of its model and the studio's room, in its own color") {
    Screen screen;
    ResourceManager& r = screen.resources();
    yard(screen.scene(), r);
    const MeshHandle ball = r.add(engineShape(EngineShapes::SPHERE), "test:preview ball");
    MaterialAsset plain;
    plain.type = MaterialType::Unlit;
    const MaterialHandle white = r.add(std::move(plain), "test:preview white");
    // Only blue light comes through it.
    MaterialAsset blue;
    blue.type                = MaterialType::Transparent;
    blue.transmission        = 1.0f;
    blue.thicknessFactor     = 0.01f;
    blue.attenuationDistance = 0.001f;
    blue.attenuationColor    = {0.01f, 0.01f, 1.0f};
    const MaterialHandle glass = r.add(std::move(blue), "test:preview glass");

    // A white ball inside one of glass: in a tile, and in a view, which has targets of its own.
    std::vector<Picture> seen;
    screen.shots({[&] {
        for (const glm::uvec2 size : {glm::uvec2(SIDE), glm::uvec2(WIDTH, HEIGHT)}) {
            PreviewRequest request = tileOf(r, seen.size() + 1, ball, glass, PreviewBackground::Dark, size);
            request.draws.push_back({ball, white, glm::scale(glm::mat4(1.0f), glm::vec3(0.4f))});
            seen.push_back(preview(screen, request));
        }
    }});
    REQUIRE(seen.size() == 2u);
    for (const Picture& picture : seen) {
        REQUIRE(picture.width > 0u);
        const glm::vec3 model = patch(picture, picture.width / 2 - 4, picture.height / 2 - 4);
        // Below the white ball, where the glass has only the room behind it.
        const glm::vec3 room = patch(picture, picture.width / 2 - 4, picture.height * 2 / 3);
        CHECK(model.z > 10.0f * model.x);
        CHECK(room.z > 10.0f * room.x);
        CHECK(model.z > 2.0f * room.z);
    }
}

TEST("of a model's two clear parts the nearer lies on top in its picture, and the farther shows through it") {
    Screen screen;
    ResourceManager& r = screen.resources();
    yard(screen.scene(), r);
    const MeshHandle ball = r.add(engineShape(EngineShapes::SPHERE), "test:preview ball");
    const MaterialHandle red   = glowing(r, "test:preview red", {1.0f, 0.0f, 0.0f});
    const MaterialHandle green = glowing(r, "test:preview green", {0.0f, 1.0f, 0.0f});

    // One behind the other, seen through a camera that frames a ball around both: first the red one nearer, then the green one.
    PreviewRequest request = tileOf(r, 1, ball, red);
    const glm::mat4& view  = request.camera.view;
    const glm::vec3 toward = 0.3f * glm::vec3(view[0][2], view[1][2], view[2][2]);
    std::vector<Picture> seen;
    screen.shots({[&] {
        for (const float side : {1.0f, -1.0f}) {
            const auto part = [&](float along) {
                const glm::mat4 there = glm::translate(glm::mat4(1.0f), along * toward);
                return glm::scale(there, glm::vec3(0.4f));
            };
            request.key   = seen.size() + 1;
            request.draws = {{ball, red, part(side)}, {ball, green, part(-side)}};
            seen.push_back(preview(screen, request));
        }
    }});
    REQUIRE(seen.size() == 2u);
    const uint32_t middle = SIDE / 2 - 4;
    const glm::vec3 redNearer   = patch(seen[0], middle, middle);
    const glm::vec3 greenNearer = patch(seen[1], middle, middle);
    std::printf("  the red one nearer: red %.0f, green %.0f; the green one: red %.0f, green %.0f\n", redNearer.x, redNearer.y, greenNearer.x, greenNearer.y);
    // The one on top gives twice the light of the one it half covers.
    CHECK(redNearer.x > 1.1f * redNearer.y);
    CHECK(greenNearer.y > 1.1f * greenNearer.x);
    CHECK_NEAR(redNearer.y, greenNearer.x, 10.0f);
}

TEST("a two-sided clear part shows its far side through its near one in its picture") {
    Screen screen;
    ResourceManager& r = screen.resources();
    yard(screen.scene(), r);
    const MeshHandle ball = r.add(engineShape(EngineShapes::SPHERE), "test:preview ball");
    const MaterialHandle clear = glowing(r, "test:preview clear", glm::vec3(0.3f));

    std::vector<Picture> seen;
    screen.shots({[&] {
        for (const bool sides : {false, true}) {
            r.edit(clear).doubleSided = sides;
            r.commit(clear);
            seen.push_back(preview(screen, tileOf(r, seen.size() + 1, ball, clear)));
        }
    }});
    REQUIRE(seen.size() == 2u);
    const uint32_t middle = SIDE / 2 - 4;
    const float oneSide   = luminance(patch(seen[0], middle, middle));
    const float twoSides  = luminance(patch(seen[1], middle, middle));
    std::printf("  its near side alone %.0f, with its far one %.0f\n", oneSide, twoSides);
    CHECK(twoSides > 1.1f * oneSide);
}

TEST("the previews' stage draws as it did") {
    Screen screen;
    ResourceManager& r = screen.resources();
    yard(screen.scene(), r);
    const MeshHandle     ball = r.add(engineShape(EngineShapes::SPHERE), "test:preview ball");
    const MaterialHandle gold = material(r, "test:preview gold", {1.0f, 0.77f, 0.34f}, 0.3f, 1.0f);

    // At the reference picture's size: a view this size has targets of its own, where a tile shares them.
    const PreviewRequest view = tileOf(r, 1, ball, gold, PreviewBackground::Dark, glm::uvec2(WIDTH, HEIGHT));
    Picture seen;
    screen.shots({[&] { seen = preview(screen, view); }});
    REQUIRE(seen.width == WIDTH);
    matchesReference(seen, "stage", screen.device());
}

TEST("a texture's picture shows its colors as they read on screen, over a checker where it is clear") {
    Screen screen;
    ResourceManager& r = screen.resources();
    yard(screen.scene(), r);
    // Two texels: a mid ember, opaque, and the same color clear.
    TextureAsset image;
    image.params.width          = 2;
    image.params.height         = 1;
    image.params.internalFormat = TextureInternalFormat::SRGBA8;
    image.params.wrapS          = TextureWrapMode::ClampToEdge;
    image.params.wrapT          = TextureWrapMode::ClampToEdge;
    image.params.filterOverride = TextureFilterOverride::Nearest;
    image.pixelData             = {200, 120, 60, 255, 200, 120, 60, 0};
    const TextureHandle texture = r.add(std::move(image), "test:two texels");

    Picture seen;
    screen.shots({[&] {
        const TexturePictureRequest tile = textureTile(1, SIDE, texture, r.get(texture));
        seen = readBack(screen.backend().editorHooks()->renderTexturePicture(tile, r), SIDE, SIDE);
    }});
    REQUIRE(seen.width == SIDE);

    // The left half shows the ember as stored and the right half the checker; above and below the image, half as tall as wide, is the dark.
    CHECK(glm::length(patch(seen, SIDE / 8, SIDE / 2 - 4) - glm::vec3(200.0f, 120.0f, 60.0f)) < 3.0f);
    const glm::vec3 clear = patch(seen, SIDE * 5 / 8, SIDE / 2 - 4, 4);
    CHECK(std::abs(clear.x - clear.z) < 8.0f);
    CHECK(clear.x > 60.0f);
    CHECK(glm::length(patch(seen, SIDE / 2 - 4, 4) - DARK) < 3.0f);
}

TEST("a normal map's picture is the blue a person knows it by, though its file holds red and green alone") {
    Screen screen;
    ResourceManager& r = screen.resources();
    yard(screen.scene(), r);
    // Straight up, then bent halfway to the right.
    TextureAsset image;
    image.params.width          = 2;
    image.params.height         = 1;
    image.params.internalFormat = TextureInternalFormat::RG8;
    image.params.wrapS          = TextureWrapMode::ClampToEdge;
    image.params.wrapT          = TextureWrapMode::ClampToEdge;
    image.params.filterOverride = TextureFilterOverride::Nearest;
    image.pixelData             = {128, 128, 218, 128};
    const TextureHandle texture = r.add(std::move(image), "test:two normals");

    Picture seen;
    screen.shots({[&] {
        const TexturePictureRequest tile = textureTile(1, SIDE, texture, r.get(texture));
        seen = readBack(screen.backend().editorHooks()->renderTexturePicture(tile, r), SIDE, SIDE);
    }});
    REQUIRE(seen.width == SIDE);
    CHECK(glm::length(patch(seen, SIDE / 8, SIDE / 2 - 4) - glm::vec3(128.0f, 128.0f, 255.0f)) < 3.0f);
    CHECK(glm::length(patch(seen, SIDE * 5 / 8, SIDE / 2 - 4) - glm::vec3(218.0f, 128.0f, 217.0f)) < 3.0f);
}

TEST("a texture's window shows the part of its image and the channels it asks for, colors as they read on screen") {
    Screen screen;
    ResourceManager& r = screen.resources();
    yard(screen.scene(), r);
    // The two texels of the tile's test.
    TextureAsset image;
    image.params.width          = 2;
    image.params.height         = 1;
    image.params.internalFormat = TextureInternalFormat::SRGBA8;
    image.params.wrapS          = TextureWrapMode::ClampToEdge;
    image.params.wrapT          = TextureWrapMode::ClampToEdge;
    image.params.filterOverride = TextureFilterOverride::Nearest;
    image.pixelData             = {200, 120, 60, 255, 200, 120, 60, 0};
    const TextureHandle texture = r.add(std::move(image), "test:two texels");

    // The left texel alone, its red alone; then the right one with its alpha hidden, which shows it opaque.
    TexturePictureRequest red;
    red.key      = 1;
    red.width    = SIDE;
    red.height   = SIDE;
    red.texture  = texture;
    red.rect     = glm::vec4(0.0f, 0.0f, 0.5f, 1.0f);
    red.channels = glm::bvec4(true, false, false, true);
    TexturePictureRequest opaque = red;
    opaque.key      = 2;
    opaque.rect     = glm::vec4(0.5f, 0.0f, 1.0f, 1.0f);
    opaque.channels = glm::bvec4(true, true, true, false);
    Picture seenRed;
    Picture seenOpaque;
    screen.shots({[&] {
        EditorRenderHooks* hooks = screen.backend().editorHooks();
        seenRed    = readBack(hooks->renderTexturePicture(red, r), SIDE, SIDE);
        seenOpaque = readBack(hooks->renderTexturePicture(opaque, r), SIDE, SIDE);
    }});
    REQUIRE(seenRed.width == SIDE);
    REQUIRE(seenOpaque.width == SIDE);
    const uint32_t middle = SIDE / 2 - 4;
    CHECK(glm::length(patch(seenRed, middle, middle) - glm::vec3(200.0f, 0.0f, 0.0f)) < 3.0f);
    CHECK(glm::length(patch(seenOpaque, middle, middle) - glm::vec3(200.0f, 120.0f, 60.0f)) < 3.0f);
}

TEST("a picture read back to be kept holds every byte its texture holds") {
    Screen screen;
    ResourceManager& r = screen.resources();
    yard(screen.scene(), r);
    TextureAsset image;
    image.params.width          = 2;
    image.params.height         = 1;
    image.params.internalFormat = TextureInternalFormat::SRGBA8;
    image.pixelData             = {200, 120, 60, 255, 30, 90, 210, 128};
    const TextureHandle texture = r.add(std::move(image), "test:two texels");

    Picture    seen;
    PictureRead read;
    bool refused = false;
    screen.shots({[&] {
        EditorRenderHooks* hooks = screen.backend().editorHooks();
        const TexturePictureRequest tile = textureTile(1, SIDE, texture, r.get(texture));
        const GpuTextureId drawn = hooks->renderTexturePicture(tile, r);
        seen    = readBack(drawn, SIDE, SIDE);
        refused = !hooks->readPicture(2);
        if (!hooks->readPicture(1)) return;
        // It lands later, unwaited; the test waits for it.
        for (int frame = 0; frame < 100 && !hooks->collectPicture(read); ++frame) glFinish();
    }});
    CHECK(refused);
    REQUIRE(seen.width == SIDE);
    REQUIRE(read.key == 1u);
    REQUIRE(read.side == SIDE);
    REQUIRE(read.pixels.size() == static_cast<size_t>(SIDE) * SIDE * 4);

    // The kept rows run bottom-up, as a texture's; the picture read back runs top row first.
    size_t differing = 0;
    for (uint32_t y = 0; y < SIDE; ++y) {
        for (uint32_t x = 0; x < SIDE; ++x) {
            const uint8_t* kept  = &read.pixels[(static_cast<size_t>(SIDE - 1 - y) * SIDE + x) * 4];
            const uint8_t* shown = &seen.rgb[(static_cast<size_t>(y) * SIDE + x) * 3];
            if (kept[0] != shown[0] || kept[1] != shown[1] || kept[2] != shown[2]) ++differing;
        }
    }
    CHECK(differing == 0u);
}

TEST("the first pictures of a session wait for no shader to be built") {
    Screen screen;
    ResourceManager& r = screen.resources();
    yard(screen.scene(), r);
    const MeshHandle     ball = r.add(engineShape(EngineShapes::SPHERE), "test:first ball");
    const MaterialHandle gold = material(r, "test:first gold", {1.0f, 0.77f, 0.34f}, 0.3f, 1.0f);
    TextureAsset image;
    image.params.width          = 1;
    image.params.height         = 1;
    image.params.internalFormat = TextureInternalFormat::SRGBA8;
    image.pixelData             = {200, 120, 60, 255};
    const TextureHandle texture = r.add(std::move(image), "test:first texel");

    uint32_t before = 0;
    uint32_t after  = 0;
    bool drawn = false;
    screen.shots({[&] {
        before = Vkm::OpenGL::countShaders().live;

        const Picture model = preview(screen, tileOf(r, 1, ball, gold));
        const TexturePictureRequest tile = textureTile(2, SIDE, texture, r.get(texture));

        drawn = model.width == SIDE && screen.backend().editorHooks()->renderTexturePicture(tile, r) != 0;
        after = Vkm::OpenGL::countShaders().live;
    }});
    REQUIRE(drawn);
    CHECK(before > 0u);
    CHECK(after == before);
}
