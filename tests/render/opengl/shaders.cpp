// The renderer's programs as the driver builds them, and the texture units they read.

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <iterator>
#include <map>
#include <numeric>
#include <regex>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include "vkm_opengl/core/gl.h"
#include "vkm_opengl/shader/shader_builds.h"

#include "convention/gl_bindings.h"
#include "convention/gl_shader_path.h"
#include "ecs/component/effect/decal.h"
#include "ecs/component/effect/particle_emitter.h"
#include "ecs/component/landscape/terrain.h"
#include "ecs/component/landscape/water.h"
#include "ecs/settings/environment.h"
#include "gl_backend.h"
#include "resource/asset/terrain_asset.h"
#include "system/render/editor_render_hooks.h"

#include "harness/check.h"
#include "harness/projects.h"
#include "harness/scratch.h"
#include "render/opengl/draw_hook.h"
#include "render/opengl/gpu.h"
#include "render/opengl/scenery.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

bool isSampler(GLenum type) {
    constexpr GLenum SAMPLERS[] = {
        GL_SAMPLER_1D, GL_SAMPLER_2D, GL_SAMPLER_3D, GL_SAMPLER_CUBE, GL_SAMPLER_1D_SHADOW, GL_SAMPLER_2D_SHADOW, GL_SAMPLER_CUBE_SHADOW,
        GL_SAMPLER_1D_ARRAY, GL_SAMPLER_2D_ARRAY, GL_SAMPLER_1D_ARRAY_SHADOW, GL_SAMPLER_2D_ARRAY_SHADOW, GL_SAMPLER_CUBE_MAP_ARRAY, GL_SAMPLER_CUBE_MAP_ARRAY_SHADOW,
        GL_SAMPLER_2D_MULTISAMPLE, GL_SAMPLER_2D_MULTISAMPLE_ARRAY, GL_SAMPLER_BUFFER, GL_SAMPLER_2D_RECT, GL_SAMPLER_2D_RECT_SHADOW,
        GL_INT_SAMPLER_1D, GL_INT_SAMPLER_2D, GL_INT_SAMPLER_3D, GL_INT_SAMPLER_CUBE, GL_INT_SAMPLER_1D_ARRAY, GL_INT_SAMPLER_2D_ARRAY, GL_INT_SAMPLER_CUBE_MAP_ARRAY,
        GL_INT_SAMPLER_2D_MULTISAMPLE, GL_INT_SAMPLER_2D_MULTISAMPLE_ARRAY, GL_INT_SAMPLER_BUFFER, GL_INT_SAMPLER_2D_RECT,
        GL_UNSIGNED_INT_SAMPLER_1D, GL_UNSIGNED_INT_SAMPLER_2D, GL_UNSIGNED_INT_SAMPLER_3D, GL_UNSIGNED_INT_SAMPLER_CUBE, GL_UNSIGNED_INT_SAMPLER_1D_ARRAY, GL_UNSIGNED_INT_SAMPLER_2D_ARRAY, GL_UNSIGNED_INT_SAMPLER_CUBE_MAP_ARRAY,
        GL_UNSIGNED_INT_SAMPLER_2D_MULTISAMPLE, GL_UNSIGNED_INT_SAMPLER_2D_MULTISAMPLE_ARRAY, GL_UNSIGNED_INT_SAMPLER_BUFFER, GL_UNSIGNED_INT_SAMPLER_2D_RECT,
    };
    return std::find(std::begin(SAMPLERS), std::end(SAMPLERS), type) != std::end(SAMPLERS);
}

std::vector<std::string> unitsShared(GLuint program) {
    GLint uniforms = 0;
    glGetProgramInterfaceiv(program, GL_UNIFORM, GL_ACTIVE_RESOURCES, &uniforms);
    std::map<GLint, std::string> onUnit;
    std::vector<std::string>     shared;
    for (GLint i = 0; i < uniforms; ++i) {
        const GLenum asked[] = {GL_TYPE, GL_LOCATION, GL_ARRAY_SIZE};
        GLint found[3] = {};
        glGetProgramResourceiv(program, GL_UNIFORM, static_cast<GLuint>(i), 3, asked, 3, nullptr, found);
        if (!isSampler(static_cast<GLenum>(found[0]))) continue;
        char name[128] = {};
        glGetProgramResourceName(program, GL_UNIFORM, static_cast<GLuint>(i), sizeof(name), nullptr, name);
        // An array's elements each name a unit, at locations one after another.
        for (GLint element = 0; element < found[2]; ++element) {
            GLint unit = -1;
            glGetUniformiv(program, found[1] + element, &unit);
            const auto [first, fresh] = onUnit.emplace(unit, name);
            if (fresh) continue;
            shared.push_back(
                labelOf(program) + ": " + first->second + " and " + name + " on unit " + std::to_string(unit)
            );
        }
    }
    return shared;
}

constexpr uint32_t WATCHED[] = {
    GLBindings::IBLTextureSlots::ENV_CUBE,
    GLBindings::PostTextureSlots::FOG_VOLUME,
    GLBindings::IrradianceVolumeSlots::SH0,
    GLBindings::IrradianceVolumeSlots::SH1,
    GLBindings::IrradianceVolumeSlots::SH2,
    GLBindings::IrradianceVolumeSlots::SH3,
    GLBindings::DecalTextureSlots::COLOR,
    GLBindings::DecalTextureSlots::SURFACE,
};  ///< The units the draw watch looks at; the shore map shares the env cube's.

// A uniform component whose value `off` turns every read of a sampler off; a program without the uniform is not switched by it.
struct Switch {
    const char* sampler;
    const char* uniform;
    int         component;
    float       off;
};

constexpr Switch SWITCHES[] = {
    {"u_envCube",      "u_hasSky",              0, 0.0f},  // the skybox, with no sky to show
    {"u_envCube",      "u_skyView",             0, 1.0f},  // the skybox, drawing the procedural sky from its table
    {"u_envCube",      "u_hasIBL",              0, 0.0f},  // the irradiance relight, with no sky baked
    {"u_shoreMap",     "u_shore",               3, 0.0f},  // water, with no shore captured
    {"u_fog",          "u_hasFog",              0, 0.0f},
    {"u_shVolume0",    "u_hasIrradianceVolume", 0, 0.0f},
    {"u_shVolume1",    "u_hasIrradianceVolume", 0, 0.0f},
    {"u_shVolume2",    "u_hasIrradianceVolume", 0, 0.0f},
    {"u_shVolume3",    "u_hasIrradianceVolume", 0, 0.0f},
};  ///< What turns each sampler on a watched unit off, as its shader reads it.

GLenum bindingOf(GLenum type) {
    switch (type) {
        case GL_SAMPLER_2D: case GL_SAMPLER_2D_SHADOW: case GL_INT_SAMPLER_2D: case GL_UNSIGNED_INT_SAMPLER_2D:
            return GL_TEXTURE_BINDING_2D;
        case GL_SAMPLER_3D: case GL_INT_SAMPLER_3D: case GL_UNSIGNED_INT_SAMPLER_3D:
            return GL_TEXTURE_BINDING_3D;
        case GL_SAMPLER_CUBE: case GL_SAMPLER_CUBE_SHADOW: case GL_INT_SAMPLER_CUBE: case GL_UNSIGNED_INT_SAMPLER_CUBE:
            return GL_TEXTURE_BINDING_CUBE_MAP;
        case GL_SAMPLER_2D_ARRAY: case GL_SAMPLER_2D_ARRAY_SHADOW: case GL_INT_SAMPLER_2D_ARRAY: case GL_UNSIGNED_INT_SAMPLER_2D_ARRAY:
            return GL_TEXTURE_BINDING_2D_ARRAY;
        case GL_SAMPLER_CUBE_MAP_ARRAY: case GL_SAMPLER_CUBE_MAP_ARRAY_SHADOW: case GL_INT_SAMPLER_CUBE_MAP_ARRAY: case GL_UNSIGNED_INT_SAMPLER_CUBE_MAP_ARRAY:
            return GL_TEXTURE_BINDING_CUBE_MAP_ARRAY;
        case GL_SAMPLER_2D_MULTISAMPLE: case GL_INT_SAMPLER_2D_MULTISAMPLE: case GL_UNSIGNED_INT_SAMPLER_2D_MULTISAMPLE:
            return GL_TEXTURE_BINDING_2D_MULTISAMPLE;
        default:
            return 0;
    }
}

bool boundOn(GLint unit, GLenum binding) {
    GLint active = 0;
    glGetIntegerv(GL_ACTIVE_TEXTURE, &active);
    glActiveTexture(GL_TEXTURE0 + static_cast<GLenum>(unit));
    GLint texture = 0;
    glGetIntegerv(binding, &texture);
    glActiveTexture(static_cast<GLenum>(active));
    return texture != 0;
}

bool switchedOff(GLuint program, const std::string& sampler) {
    for (const Switch& by : SWITCHES) {
        if (sampler != by.sampler) continue;
        const GLint location = glGetUniformLocation(program, by.uniform);
        if (location < 0) continue;
        GLfloat value[4] = {};
        glGetnUniformfv(program, location, sizeof(value), value);
        if (value[by.component] == by.off) return true;
    }
    return false;
}

bool active(GLuint program, const char* uniform) {
    return glGetProgramResourceIndex(program, GL_UNIFORM, uniform) != GL_INVALID_INDEX;
}

// vkmOpenGL deletes a stage once the program is linked, which leaves it attached and so still there to ask.
std::vector<GLuint> shadersOf(GLuint program) {
    GLint count = 0;
    glGetProgramiv(program, GL_ATTACHED_SHADERS, &count);
    std::vector<GLuint> shaders(static_cast<size_t>(count));
    glGetAttachedShaders(program, count, nullptr, shaders.data());
    return shaders;
}

std::vector<std::pair<GLenum, std::string>> stagesOf(GLuint program) {
    std::vector<std::pair<GLenum, std::string>> stages;
    for (const GLuint shader : shadersOf(program)) {
        GLint type   = 0;
        GLint length = 0;
        glGetShaderiv(shader, GL_SHADER_TYPE, &type);
        glGetShaderiv(shader, GL_SHADER_SOURCE_LENGTH, &length);
        std::string source(static_cast<size_t>(length), '\0');
        glGetShaderSource(shader, length, &length, source.data());
        source.resize(static_cast<size_t>(length));
        stages.emplace_back(static_cast<GLenum>(type), std::move(source));
    }
    return stages;
}

// The storage blocks @p shader declares, asked of a program linked from it alone. A driver holds them all against its limits; GL_REFERENCED_BY_* leaves out those the shader never reads, and on some drivers some it does read.
uint32_t storageBlocksOf(GLuint shader) {
    const GLuint alone = glCreateProgram();
    glAttachShader(alone, shader);
    glLinkProgram(alone);
    GLint linked = GL_FALSE;
    GLint blocks = 0;
    glGetProgramiv(alone, GL_LINK_STATUS, &linked);
    glGetProgramInterfaceiv(alone, GL_SHADER_STORAGE_BLOCK, GL_ACTIVE_RESOURCES, &blocks);
    glDeleteProgram(alone);
    REQUIRE(linked == GL_TRUE);
    return static_cast<uint32_t>(blocks);
}

// @p source with @p by's uniform replaced by a macro that holds its component off, so the paths taken only while the switch is on are dead.
std::string heldOff(const std::string& source, const Switch& by) {
    const std::regex declared(
        R"(uniform\s+(int|uint|float|bool|[iub]?vec[234])\s+)" + std::string(by.uniform) + R"(\s*;)"
    );
    std::smatch found;
    if (!std::regex_search(source, found, declared)) return source;

    const std::string type = found[1];
    const std::string read = std::string(by.uniform) + "_read";
    const int size = std::isdigit(static_cast<unsigned char>(type.back())) ? type.back() - '0' : 1;
    std::string value;
    for (int c = 0; c < size; ++c) {
        if (c > 0) value += ", ";
        value += c == by.component ? std::to_string(by.off) : read + "[" + std::to_string(c) + "]";
    }
    const std::string declaration = "uniform " + type + " " + read + ";\n";
    const std::string macro       = "#define " + std::string(by.uniform) + " " + type + "(" + value + ")\n";
    return found.prefix().str() + declaration + macro + found.suffix().str();
}

GLuint buildHeldOff(
    const std::vector<std::pair<GLenum, std::string>>& stages,
    const Switch& by,
    const std::string& label
) {
    const GLuint program = glCreateProgram();
    std::vector<GLuint> made;
    for (const auto& [type, source] : stages) {
        const std::string held = heldOff(source, by);
        const char* text = held.c_str();
        const GLuint shader = glCreateShader(type);
        glShaderSource(shader, 1, &text, nullptr);
        glCompileShader(shader);
        glAttachShader(program, shader);
        made.push_back(shader);
        GLint compiled = GL_FALSE;
        glGetShaderiv(shader, GL_COMPILE_STATUS, &compiled);
        if (compiled == GL_TRUE) continue;
        char log[1024] = {};
        glGetShaderInfoLog(shader, sizeof(log), nullptr, log);
        std::printf("  %s with %s held off does not compile: %s\n", label.c_str(), by.uniform, log);
    }
    glLinkProgram(program);
    for (const GLuint shader : made) glDeleteShader(shader);
    GLint linked = GL_FALSE;
    glGetProgramiv(program, GL_LINK_STATUS, &linked);
    if (linked == GL_TRUE) return program;
    char log[1024] = {};
    glGetProgramInfoLog(program, sizeof(log), nullptr, log);
    std::printf("  %s with %s held off does not build: %s\n", label.c_str(), by.uniform, log);
    glDeleteProgram(program);
    return 0;
}

struct Watched {
    std::map<uint32_t, uint32_t> bound;    ///< Samplers drawn with their texture there, their switch on.
    std::map<uint32_t, uint32_t> off;      ///< Samplers drawn with their switch off, whatever is there.
    std::set<std::string>        unbound;  ///< "program: sampler on unit n", drawn with nothing there and read.
    std::set<std::string>        drawn;    ///< Every program drawn reading a watched unit.
};

Watched g_watched;

void lookAtSampler(GLuint program, const std::string& sampler, GLenum type, GLint unit) {
    const auto watched = static_cast<uint32_t>(unit);
    if (std::find(std::begin(WATCHED), std::end(WATCHED), watched) == std::end(WATCHED)) return;
    const std::string said = labelOf(program) + ": " + sampler + " on unit " + std::to_string(unit);
    g_watched.drawn.insert(labelOf(program));
    const GLenum binding = bindingOf(type);
    if (binding == 0) {
        g_watched.unbound.insert(said + ", a kind the watch does not ask after");
    } else if (switchedOff(program, sampler)) {
        ++g_watched.off[watched];
    } else if (boundOn(unit, binding)) {
        ++g_watched.bound[watched];
    } else {
        g_watched.unbound.insert(said);
    }
}

void lookAtDraw() {
    GLint current = 0;
    glGetIntegerv(GL_CURRENT_PROGRAM, &current);
    if (current <= 0) return;
    const auto program = static_cast<GLuint>(current);
    GLint count = 0;
    glGetProgramiv(program, GL_ACTIVE_UNIFORMS, &count);
    if (count <= 0) return;
    std::vector<GLuint> indices(static_cast<size_t>(count));
    std::iota(indices.begin(), indices.end(), 0u);
    std::vector<GLint> types(indices.size());
    std::vector<GLint> sizes(indices.size());
    glGetActiveUniformsiv(program, count, indices.data(), GL_UNIFORM_TYPE, types.data());
    glGetActiveUniformsiv(program, count, indices.data(), GL_UNIFORM_SIZE, sizes.data());
    for (size_t i = 0; i < indices.size(); ++i) {
        const auto type = static_cast<GLenum>(types[i]);
        if (!isSampler(type)) continue;
        char name[128] = {};
        glGetActiveUniformName(program, indices[i], sizeof(name), nullptr, name);
        const GLint location = glGetUniformLocation(program, name);
        // An array's elements each name a unit, at locations one after another.
        for (GLint element = 0; element < sizes[i]; ++element) {
            GLint unit = -1;
            glGetUniformiv(program, location + element, &unit);
            lookAtSampler(program, name, type, unit);
        }
    }
}

class DrawWatch {
    public:
        DrawWatch() { g_watched = Watched{}; }

        DrawWatch(const DrawWatch& other) = delete;
        DrawWatch& operator=(const DrawWatch& other) = delete;

        DrawWatch(DrawWatch && other) = delete;
        DrawWatch& operator=(DrawWatch && other) = delete;

    public:
        const Watched& watched() const { return g_watched; }

    private:
        DrawHook m_hook{lookAtDraw};
};

EntityId stain(Scene& scene, MaterialHandle paint, const glm::vec3& at) {
    const EntityId id = scene.createEntity();
    Transform pose;
    pose.position = at;
    pose.rotation = glm::quatLookAt(glm::vec3(0.0f, -1.0f, 0.0f), glm::vec3(0.0f, 0.0f, -1.0f));
    pose.scale    = {2.0f, 2.0f, 0.4f};
    scene.add(id, pose);
    Decal decal;
    decal.material = paint;
    scene.add(id, decal);
    return id;
}

} // namespace

TEST("every program the renderer starts with compiles on this driver, and a frame draws with no error said") {
    Screen screen;
    yard(screen.scene(), screen.resources());
    const Picture frame = screen.shot();

    const RenderReadiness ready = screen.readiness();
    CHECK(!ready.compiling());
    CHECK(ready.ready());
    CHECK(lit(frame) > 0.9f);
    CHECK(countInLog("ERROR") == 0);
    if (countInLog("ERROR") != 0) std::printf("%s", logText().c_str());
}

TEST("a shader of the engine's folder written on disk is taken up whatever the working directory: every program is built again from there") {
    // An empty working directory: a program read through it would find nothing.
    const std::filesystem::path elsewhere = scratch() / "elsewhere";
    std::filesystem::create_directories(elsewhere);
    std::filesystem::current_path(elsewhere);
    // The composite's stage gets a new write time and keeps its text, so the other tests read the same program.
    const std::filesystem::path root      = shaderPath();
    const std::filesystem::path composite = root / "post" / "composite" / "fragment.shader";
    REQUIRE(std::filesystem::is_regular_file(composite));
    using Written = std::filesystem::file_time_type::clock;

    Screen screen;
    yard(screen.scene(), screen.resources());
    // Polled every frame, as the editor's watcher polls; the first poll is where it starts from.
    uint32_t swapped = 0, again = 0;
    std::vector<Picture> frames;
    screen.play(UNDER_WAY + 3, [&](int frame) {
        const uint32_t reloaded = screen.backend().editorHooks()->reloadChangedShaders();
        const int after = frame - UNDER_WAY;
        if (after == 1) swapped = reloaded;
        if (after == 2) again = reloaded;
        if (after == 0 || after == 3) frames.push_back(screen.picture());
        if (after == 0) std::filesystem::last_write_time(composite, Written::now());
    }, 16);

    REQUIRE(frames.size() == 2u);
    CHECK(lit(frames[0]) > 0.9f);
    CHECK(swapped >= 1u);
    CHECK(again == 0u);
    CHECK(differing(frames[0], frames[1]) < 0.001f);
    CHECK(countInLog("kept their previous program") == 0);
}

TEST("no program the renderer builds reads two samplers through one texture unit") {
    // gl_bindings.h shares a unit between samplers no one program reads together; one that did would read one texture as both, or fail where a driver refuses two sampler types on a unit.
    Screen screen;
    yard(screen.scene(), screen.resources());
    screen.shot();

    const uint32_t live = Vkm::OpenGL::countShaders().live;
    const std::vector<GLuint> programs = livePrograms();
    std::vector<std::string> shared;
    for (const GLuint program : programs) {
        for (std::string& pair : unitsShared(program)) shared.push_back(std::move(pair));
    }
    for (const std::string& pair : shared) std::printf("  %s\n", pair.c_str());
    CHECK(live > 50u);
    CHECK(programs.size() == live);
    CHECK(shared.empty());
}

TEST("the most storage blocks one stage and one program the renderer builds declare are GLBackend's, what a GPU must allow to start") {
    Screen screen;
    yard(screen.scene(), screen.resources());
    screen.shot();

    // The most declared, and a program declaring it. A block counts once for each stage that declares it, as the driver's limits count it.
    struct Most {
        uint32_t    blocks = 0;
        std::string by;
    };
    Most inStage;
    Most inProgram;
    const auto keep = [](Most& most, uint32_t blocks, GLuint program) {
        if (blocks > most.blocks) most = {blocks, labelOf(program)};
    };
    for (const GLuint program : livePrograms()) {
        uint32_t declared = 0;
        for (const GLuint shader : shadersOf(program)) {
            const uint32_t blocks = storageBlocksOf(shader);
            keep(inStage, blocks, program);
            declared += blocks;
        }
        keep(inProgram, declared, program);
    }
    std::printf("  %u storage blocks in a stage of %s, %u in all of %s\n", inStage.blocks, inStage.by.c_str(), inProgram.blocks, inProgram.by.c_str());
    CHECK(inStage.blocks == GLBackend::MOST_STAGE_STORAGE_BLOCKS);
    CHECK(inProgram.blocks == GLBackend::MOST_PROGRAM_STORAGE_BLOCKS);
}

TEST("every draw reading the env cube's, the fog's or the irradiance volume's unit finds its texture there, but where the switch it reads it under is off") {
    // Narrower than a driver's debug output: a sampler is bound wherever a path its uniforms take reads it (docs/render/inside.md).
    Screen screen;
    Scene& scene = screen.scene();
    ResourceManager& r = screen.resources();
    const Shapes shapes(r);

    // Something for each program that reads a watched unit: layered land, a box, a decal and smoke under a volume, water with no shore, and fog after the first frame.
    TerrainAsset land;
    land.resolution = TerrainAsset::MIN_RESOLUTION;
    land.size       = 32.0f;
    land.heights.assign(static_cast<size_t>(land.resolution) * land.resolution, 0.0f);
    land.weights.assign(land.heights.size() * TerrainAsset::WEIGHTS_PER_VERTEX, 0);
    for (size_t v = 0; v < land.heights.size(); ++v) land.weights[v * TerrainAsset::WEIGHTS_PER_VERTEX] = 255;
    land.layers[0] = material(r, "test:grass", {0.25f, 0.45f, 0.15f}, 0.9f);
    const EntityId ground = scene.createEntity();
    scene.add(ground, Transform{});
    Terrain terrain;
    terrain.terrain = r.add(std::move(land), "test:land");
    scene.add(ground, terrain);
    place(scene, shapes.cube, material(r, "test:red", {0.8f, 0.05f, 0.05f}), {0.0f, 0.5f, 0.0f});
    stain(scene, material(r, "test:paint", {0.9f, 0.9f, 0.2f}), {2.0f, 0.0f, 0.0f});
    const EntityId smoke = scene.createEntity();
    Transform rising;
    rising.position = {-2.0f, 0.5f, 0.0f};
    scene.add(smoke, rising);
    ParticleEmitter puffs;
    puffs.blend    = ParticleBlend::Alpha;
    puffs.rate     = 20.0f;
    puffs.lifetime = {3.0f, 3.0f};
    puffs.speed    = {0.5f, 0.5f};
    scene.add(smoke, puffs);

    const EntityId volume = scene.createEntity();
    Transform over;
    over.position = {0.0f, 2.0f, 0.0f};
    scene.add(volume, over);
    IrradianceVolume grid;
    grid.halfExtents = {8.0f, 2.0f, 8.0f};
    grid.resolutionX = 2;
    grid.resolutionY = 2;
    grid.resolutionZ = 2;
    scene.add(volume, grid);

    MaterialAsset optics;
    optics.albedo    = {0.1f, 0.3f, 0.35f, 1.0f};
    optics.roughness = 0.05f;
    optics.ior       = 1.33f;
    const EntityId pond = place(
        scene,
        r.add(engineShape(EngineShapes::PLANE), "test:plane"),
        r.add(std::move(optics), "test:water"),
        {0.0f, 0.1f, -28.0f},
        {20.0f, 1.0f, 20.0f}
    );
    scene.add(pond, Water{});
    addSun(scene);
    addEye(scene, {0.0f, 3.0f, 12.0f}, {0.0f, 0.0f, -8.0f});

    const DrawWatch watch;
    screen.shots({[&scene] { scene.environment().fog.enabled = true; }});

    const Watched& seen = watch.watched();
    for (const std::string& read : seen.unbound) std::printf("  read with nothing bound: %s\n", read.c_str());
    CHECK(seen.unbound.empty());
    // The env cube with its switch off: the sky from its table, and no shore. The fog and the volume both ways: no fog, then fog; the volume baking, then baked.
    const auto both = [&seen](uint32_t unit) {
        const auto bound = seen.bound.find(unit);
        const auto off   = seen.off.find(unit);
        return bound != seen.bound.end() && off != seen.off.end();
    };
    CHECK(seen.off.count(GLBindings::IBLTextureSlots::ENV_CUBE) == 1u);
    CHECK(both(GLBindings::PostTextureSlots::FOG_VOLUME));
    CHECK(both(GLBindings::IrradianceVolumeSlots::SH0));
    CHECK(seen.drawn.count("decal") == 1u);
    CHECK(seen.drawn.count("particle") == 1u);
}

TEST("no program reads the env cube's, the fog's or the irradiance volume's unit outside the switch that turns its reads off: built again with that switch held off, it reads none there") {
    // The draw watch trusts a switch that is off not to read; this holds every program to that. A driver may count a read past a return the switch takes, so a switch guards its reads as a block.
    Screen screen;
    yard(screen.scene(), screen.resources());
    screen.shot();

    std::set<std::string>    held;
    std::vector<std::string> outside;
    uint32_t unbuilt = 0;
    for (const GLuint program : livePrograms()) {
        const std::string label = labelOf(program);
        std::map<std::string, GLuint> again;
        for (const Switch& by : SWITCHES) {
            if (!active(program, by.sampler) || !active(program, by.uniform)) continue;
            const auto [built, fresh] = again.emplace(by.uniform, 0u);
            if (fresh) built->second = buildHeldOff(stagesOf(program), by, label);
            if (built->second == 0) {
                ++unbuilt;
                continue;
            }
            held.insert(label + ": " + by.sampler);
            if (!active(built->second, by.sampler)) continue;
            outside.push_back(label + ": " + by.sampler + " outside " + by.uniform);
        }
        for (const auto& [uniform, built] : again) glDeleteProgram(built);
    }
    for (const std::string& read : outside) std::printf("  read outside its switch: %s\n", read.c_str());
    CHECK(unbuilt == 0u);
    CHECK(outside.empty());
    CHECK(held.count("particle: u_shVolume0") == 1u);
    CHECK(held.count("pbr: u_shVolume0") == 1u);
    CHECK(held.count("inject: u_shVolume0") == 1u);
    CHECK(held.count("relight: u_shVolume0") == 1u);
    CHECK(held.count("water: u_shoreMap") == 1u);
    CHECK(held.count("skybox: u_envCube") == 1u);
}

TEST("a room's bakes and frames make the driver build no program again in a clear, whatever program the draw before left in use") {
    Screen screen;
    plainRoom(screen);
    const Rebuilds rebuilds;
    bool rested = false;
    screen.play(1, [&](int) { rested = screen.gl().bakesRest(); });
    REQUIRE(rested);
    const std::vector<std::string> rebuilt = rebuilds.inClears();
    for (const std::string& label : rebuilt) std::printf("  built again in a clear: %s\n", label.c_str());
    CHECK(rebuilt.empty());
}
