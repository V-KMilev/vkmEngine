#include "render/opengl/gpu.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <limits>
#include <memory>
#include <optional>
#include <system_error>
#include <utility>

#include "stb_image.h"

#include "vkm_opengl/buffer/buffer.h"
#include "vkm_opengl/buffer/readback_buffer.h"
#include "vkm_opengl/core/context.h"
#include "vkm_opengl/core/debug.h"
#include "vkm_opengl/core/gl.h"
#include "vkm_opengl/shader/compute_shader.h"
#include "vkm_opengl/shader/shader_sources.h"
#include "vkm_opengl/texture/texture.h"

#include "gl_shader_constants.h"
#include "editor/gl_editor_backend.h"
#include "frame/gl_frame_reader.h"
#include "core/clock.h"
#include "core/frame/arrival/asset_loads.h"
#include "core/frame_context.h"
#include "core/frame_work.h"
#include "vkm_platform/process/child_process.h"
#include "vkm_platform/time/frame_pacer.h"
#include "system/async_loader/async_loader_system.h"
#include "system/render/render_system.h"
#include "system/render/render_view.h"
#include "system/render/screenshot.h"

#include "harness/check.h"
#include "harness/projects.h"
#include "harness/scratch.h"
#include "harness/watch.h"

using namespace Vkm::Engine;

namespace Vkm::Test {

// A host with no window reports a 0 x 0 surface.
class OffscreenBackend : public RenderBackend {
    public:
        OffscreenBackend() = default;
        ~OffscreenBackend() override = default;

        OffscreenBackend(const OffscreenBackend& other) = delete;
        OffscreenBackend& operator=(const OffscreenBackend& other) = delete;

        OffscreenBackend(OffscreenBackend && other) = delete;
        OffscreenBackend& operator=(OffscreenBackend && other) = delete;

    public:
        bool init(Platform::Window* window) override {
            const bool ready = m_gl.init(window);
            setInfo(m_gl.info());
            return ready;
        }

        void render(const RenderView& view, const ResourceManager& resources) override {
            // Drawn from a copy that is then poisoned, so a backend reading the objects after render returns faults.
            m_objects             = *view.objects;
            m_sized               = view;
            m_sized.objects       = &m_objects;
            m_sized.surfaceWidth  = WIDTH;
            m_sized.surfaceHeight = HEIGHT;
            if (view.work) giveTime(*view.work);
            m_gl.render(m_sized, resources);
            std::fill(m_objects.scene.begin(), m_objects.scene.end(), PAST_EVERY_OBJECT);
            std::fill(m_objects.visible.begin(), m_objects.visible.end(), PAST_EVERY_OBJECT);
        }

        bool readFrame(const RenderView& view) override {
            m_sized               = view;
            m_sized.surfaceWidth  = WIDTH;
            m_sized.surfaceHeight = HEIGHT;
            return m_gl.readFrame(m_sized);
        }
        bool collectFrame(FramePixels& frame, bool wait) override { return m_gl.collectFrame(frame, wait); }

        uint32_t maxAnisotropy() const override { return m_gl.maxAnisotropy(); }
        bool isUploaded(const TextureHandle& texture, uint64_t version) const override {
            return m_gl.isUploaded(texture, version);
        }
        bool isUploaded(const MeshHandle& mesh, uint64_t version) const override {
            return m_gl.isUploaded(mesh, version);
        }
        EditorRenderHooks* editorHooks() override { return m_gl.editorHooks(); }
        RenderReadiness readiness() const override { return m_gl.readiness(); }
        std::optional<double> gpuSeconds() const override { return m_gl.gpuSeconds(); }
        std::optional<double> latency() const override { return m_gl.latency(); }
        void drawn() override { m_gl.drawn(); }
        void presented(std::chrono::steady_clock::time_point began, bool vsync, double refresh) override { m_gl.presented(began, vsync, refresh); }

        const GLBackend& gl() const { return m_gl; }
        GLBackend&       gl()       { return m_gl; }

        void hurry(bool hurries, float least) {
            m_hurries = hurries;
            m_least   = least;
        }

        // A reader of its own, so a screenshot's read in flight stays the screenshot's.
        Picture last() {
            Picture     picture;
            FramePixels frame;
            if (m_pictures.read(m_sized, m_window) && m_pictures.collect(frame, true)) {
                picture.width  = frame.width;
                picture.height = frame.height;
                picture.rgb    = std::move(frame.rgb);
            }
            return picture;
        }

    private:
        // Lets the work ahead of need take half of what the last frame took, on the CPU and on the GPU each. The engine's share of a frame at 60 Hz is hardly one piece on a driver that draws on the CPU, and the world would be drawn once more for each.
        void giveTime(FrameWork& work) {
            const auto now   = std::chrono::steady_clock::now();
            const float half = std::chrono::duration<float>(now - std::exchange(m_began, now)).count() / 2.0f;
            const float time = std::max(half, m_least);
            if (!m_hurries || work.covered() || !work.rests() || time <= static_cast<float>(work.share())) return;
            work.beginFrame(now, time / FrameWork::PLAY_SHARE, false);
        }

    private:
        static constexpr uint32_t PAST_EVERY_OBJECT = std::numeric_limits<uint32_t>::max();

        GLEditorBackend          m_gl;
        GLFrameReader            m_pictures;
        Vkm::OpenGL::FrameBuffer m_window;  ///< The surface's framebuffer, which the pictures are read from.
        RenderView               m_sized;
        RenderObjects            m_objects;
        bool                     m_hurries = false;
        float                    m_least   = 0.0f;

        std::chrono::steady_clock::time_point m_began = std::chrono::steady_clock::now();  ///< When the last frame began to be drawn.
};

namespace {

constexpr int SETTLE_FRAMES = 4;  ///< Frames the renderer stays ready before a test's frames begin: a bake that ends starts no other, and a splash's clock runs.

constexpr int READY_LIMIT = 100000;  ///< The most frames a renderer may take to become ready; it only stops a hang.

bool asked(const char* variable) {
    const char* value = std::getenv(variable);
    return value && std::string(value) == "1";
}

std::filesystem::path picturesDir() { return engineDir() / "tests" / "render" / "opengl" / "pictures"; }

std::string picturesRenderer() {
    std::string made = readText(picturesDir() / "renderer.txt");
    while (!made.empty() && (made.back() == '\n' || made.back() == '\r')) made.pop_back();
    return made;
}

void skipUnlessMadeOn(const Device& device) {
    const std::string made = picturesRenderer();
    if (made != device.renderer()) {
        skip("the reference pictures were made on " + made + ", this GPU is " + device.renderer());
    }
}

} // namespace

Rect Rect::around(const glm::vec2& center, int radius) {
    const auto clampTo = [](float v, uint32_t most) {
        return static_cast<uint32_t>(std::clamp(v, 0.0f, static_cast<float>(most)));
    };
    const float r = static_cast<float>(radius);
    return {clampTo(center.x - r, WIDTH), clampTo(center.y - r, HEIGHT), clampTo(center.x + r + 1.0f, WIDTH),
            clampTo(center.y + r + 1.0f, HEIGHT)};
}

glm::vec3 Picture::at(uint32_t x, uint32_t y) const {
    const size_t i = (static_cast<size_t>(y) * width + x) * 3;
    return {rgb[i], rgb[i + 1], rgb[i + 2]};
}

glm::vec3 Picture::mean(const Rect& rect) const {
    glm::dvec3 sum(0.0);
    size_t count = 0;
    for (uint32_t y = rect.y0; y < std::min(rect.y1, height); ++y) {
        for (uint32_t x = rect.x0; x < std::min(rect.x1, width); ++x) {
            sum += glm::dvec3(at(x, y));
            ++count;
        }
    }
    return count > 0 ? glm::vec3(sum / static_cast<double>(count)) : glm::vec3(0.0f);
}

float differing(const Picture& a, const Picture& b, int levels, const Rect& rect) {
    if (a.width != b.width || a.height != b.height || a.rgb.size() != b.rgb.size()) return 1.0f;
    size_t apart = 0;
    size_t count = 0;
    for (uint32_t y = rect.y0; y < std::min(rect.y1, a.height); ++y) {
        for (uint32_t x = rect.x0; x < std::min(rect.x1, a.width); ++x) {
            const glm::vec3 d = glm::abs(a.at(x, y) - b.at(x, y));
            apart += std::max({d.x, d.y, d.z}) > static_cast<float>(levels);
            ++count;
        }
    }
    return count > 0 ? static_cast<float>(apart) / static_cast<float>(count) : 0.0f;
}

float meanApart(const Picture& a, const Picture& b, const Rect& rect) {
    if (a.width != b.width || a.height != b.height) return 255.0f;
    double sum   = 0.0;
    size_t count = 0;
    for (uint32_t y = rect.y0; y < std::min(rect.y1, a.height); ++y) {
        for (uint32_t x = rect.x0; x < std::min(rect.x1, a.width); ++x) {
            const glm::vec3 d = glm::abs(a.at(x, y) - b.at(x, y));
            sum += (d.x + d.y + d.z) / 3.0;
            ++count;
        }
    }
    return count > 0 ? static_cast<float>(sum / static_cast<double>(count)) : 0.0f;
}

float lit(const Picture& picture) {
    size_t shown = 0;
    for (size_t i = 0; i < picture.rgb.size(); i += 3) {
        shown += std::max({picture.rgb[i], picture.rgb[i + 1], picture.rgb[i + 2]}) > SAME_LEVELS;
    }
    if (picture.rgb.empty()) return 0.0f;
    return static_cast<float>(shown) / static_cast<float>(picture.rgb.size() / 3);
}

std::vector<float> readTexels(
    const Vkm::OpenGL::Texture& texture,
    uint32_t level,
    uint32_t layer,
    uint32_t channels
) {
    REQUIRE((channels == 1 || channels == 4));
    std::vector<float> held(static_cast<size_t>(texture.width(level)) * texture.height(level) * channels);
    const auto bytes = static_cast<uint32_t>(held.size() * sizeof(float));
    Vkm::OpenGL::ReadbackBuffer read("held", bytes);
    read.capture(texture, level, layer, channels == 4 ? GL_RGBA : GL_RED, GL_FLOAT);
    read.wait();
    std::memcpy(held.data(), read.data(), bytes);
    return held;
}

Device::Device() {
    const bool surface = m_context.available() && m_context.attachSurface(WIDTH, HEIGHT);
    if (surface) {
        Vkm::OpenGL::enableGLDebugLogging();
        return;
    }
    const std::string why = m_context.available()
        ? "the GPU offers no off-screen surface"
        : m_context.reason();
    missingDevice("VKM_GPU_REQUIRED", why);
}

Probes::Probes() {
    // The prelude GLBackend sets before it builds a program.
    Vkm::OpenGL::setShaderSources(shaderSources());
}

Probes::~Probes() = default;

std::vector<glm::vec4> Probes::run(
    const std::string& name,
    const std::vector<glm::vec4>& rows,
    const std::function<void(Vkm::OpenGL::ComputeShader&)>& set
) const {
    constexpr size_t GROUP = 64;
    REQUIRE(!rows.empty());
    REQUIRE(rows.size() % GROUP == 0u);
    // A full path, outside the shader root, is read as given.
    const std::filesystem::path folder = engineDir() / "tests" / "render" / "opengl" / "probes" / name;
    Vkm::OpenGL::ComputeShader probe(folder.string());
    const auto bytes = static_cast<uint32_t>(rows.size() * sizeof(glm::vec4));
    const Vkm::OpenGL::Buffer buffer("rows", bytes, rows.data());
    Vkm::OpenGL::bindRange(GL_SHADER_STORAGE_BUFFER, 0, buffer.span());
    if (set) set(probe);
    probe.dispatch(static_cast<uint32_t>(rows.size() / GROUP));
    Vkm::OpenGL::memoryBarrier(GL_BUFFER_UPDATE_BARRIER_BIT);
    std::vector<glm::vec4> read(rows.size());
    buffer.read(0, bytes, read.data());
    return read;
}

Screen::Screen(uint32_t tickRate)
    : m_game(tickRate)
{
    auto backend = std::make_unique<OffscreenBackend>();
    m_backend = backend.get();
    m_backend->gl().standIns().setDrawn(!asked("VKM_NO_STAND_INS"));
    m_game.systems().render.setBackend(std::move(backend), m_game.engine().window());
    // The window has no size, so the scene's rect is set as a host's chrome sets it.
    chrome().viewport = {0, 0, WIDTH, HEIGHT};
    // The smallest probes, as the reference pictures hold them.
    RenderSettings look = graphics().project();
    look.probeResolution = RenderSettings::PROBE_RESOLUTIONS[0];
    graphics().setProject(look);
}

Screen::~Screen() {
    // Each driver finds other faults in a shader, and says them nowhere else.
    CHECK(countInLog("[DRIVER] [ERROR]") == 0);
}

RenderBackend& Screen::backend() { return *m_backend; }

const GLBackend& Screen::gl() const { return m_backend->gl(); }

void Screen::drawAt(GraphicsPreset tier) {
    GraphicsChoices chosen;
    chosen.setQuality(tier);
    graphics().set(chosen.over(graphics().settings()));
}

void Screen::drawStandIns() { m_backend->gl().standIns().setDrawn(true); }

RenderReadiness Screen::readiness() const { return m_backend->readiness(); }

Picture Screen::picture() const {
    // Into the test's directory, which a failure keeps.
    Picture taken = m_backend->last();
    writeScreenshotFile(
        (scratch() / ("frame_" + std::to_string(++m_taken) + ".png")).string(),
        taken.width,
        taken.height,
        taken.rgb
    );
    return taken;
}

void Screen::play(int frames, const std::function<void(int frame)>& each, int steps) {
    int ready  = 0;
    int played = 0;
    m_game.run(READY_LIMIT + frames, [&](int) {
        Clock& clock = m_game.clock();
        if (ready < SETTLE_FRAMES) {
            // What a change asked to load lands here; this thread helps while the workers are busy.
            if (m_frozen) awaitAsyncLoads(resources());
            const RenderReadiness now = m_backend->readiness();
            const bool lit = !m_frozen || now.rests;
            ready = now.ready() && lit && !now.splashPending && !now.loadingPending ? ready + 1 : 0;
            if (ready == SETTLE_FRAMES) {
                m_frozen = false;
                clock.requestStep(steps);
            }
            m_backend->hurry(m_hurries || ready < SETTLE_FRAMES, m_least);
            return;
        }
        ++played;
        if (each) each(played);
        m_backend->hurry(m_hurries, m_least);
        if (m_finished || played >= frames) m_game.engine().quit();
        else if (m_frozen) ready = 0;
        else clock.requestStep(steps);
    }, 0);
    REQUIRE((m_finished || played == frames));
}

Picture Screen::shot(const std::function<void(int frame)>& before) {
    Picture last;
    play(UNDER_WAY, [&](int frame) {
        if (frame < UNDER_WAY && before) before(frame);
        if (frame == UNDER_WAY) last = picture();
    }, 16);
    return last;
}

void Screen::drawWhole() {
    const Watch& seen = watch(m_game);
    bool drawn = false;
    m_game.run(READY_LIMIT, [&](int) {
        const RenderReadiness& now = seen.frame().readiness;
        if (now.compiling() || now.uploads > 0 || now.making > 0 || assetsLoading(resources()) > 0) return;
        drawn = true;
        m_game.engine().quit();
    }, 0);
    REQUIRE(drawn);
}

std::vector<Picture> Screen::shots(const std::vector<std::function<void()>>& changes, int settle, int first) {
    std::vector<Picture> taken;
    const int frames = first + static_cast<int>(changes.size()) * settle;
    play(frames, [&](int frame) {
        const int after = frame - first;
        if (after < 0 || after % settle != 0) return;
        taken.push_back(picture());
        const size_t next = static_cast<size_t>(after / settle);
        if (next == changes.size()) return;
        changes[next]();
        freezeUntilReady();
    }, 16);
    return taken;
}

void SlowWork::update(FrameContext& ctx) {
    if (!m_slow || !ctx.work.covered()) return;
    m_frame = &ctx;
    ctx.work.run(m_lane);
}

std::optional<FrameJob::Piece> SlowWork::next() {
    if (!m_frame) return std::nullopt;
    return FrameJob::Piece{};
}

uint64_t SlowWork::rest(uint64_t) {
    FrameContext& ctx = *std::exchange(m_frame, nullptr);
    const float refresh = ctx.refresh > 0.0f ? ctx.refresh : FrameWork::DEFAULT_REFRESH;
    const auto play = std::chrono::duration_cast<std::chrono::steady_clock::duration>(std::chrono::duration<float>(FrameWork::PLAY_SHARE * refresh));
    ctx.pacer.sleepUntil(std::max(ctx.work.until(), std::chrono::steady_clock::now() + play));
    return 1;
}

bool isFreshStart() {
    const char* again = std::getenv("VKM_TEST_AGAIN");
    return again && std::string(again) == "fresh";
}

void keepFreshStart(const Picture& frame) {
    const char* path = std::getenv("VKM_FRESH_PICTURE");
    REQUIRE(path != nullptr);
    REQUIRE(writeScreenshotFile(path, frame.width, frame.height, frame.rgb));
}

Picture freshStart(const std::string& test) {
    const std::filesystem::path kept = scratch() / "fresh.rgb";
    std::error_code ec;
    const std::filesystem::path self = std::filesystem::read_symlink("/proc/self/exe", ec);
    REQUIRE(!ec);
    setenv("VKM_TEST_AGAIN", "fresh", 1);
    setenv("VKM_FRESH_PICTURE", kept.c_str(), 1);
    Platform::ChildProcess run;
    const bool started = run.start(self, {"render: " + test}, std::filesystem::current_path(ec));
    unsetenv("VKM_TEST_AGAIN");
    unsetenv("VKM_FRESH_PICTURE");
    REQUIRE(started);
    std::string said;
    const auto ended = [&] {
        said += run.takeOutput();
        return !run.running();
    };
    WAIT_FOR(ended());
    said += run.takeOutput();

    Picture frame;
    const std::string rgb = readText(kept);
    if (run.exitCode() != 0 || rgb.size() != static_cast<size_t>(WIDTH) * HEIGHT * 3) {
        fail(__FILE__, __LINE__, "the fresh start kept no frame; it said:\n" + said);
        return frame;
    }
    frame.width  = WIDTH;
    frame.height = HEIGHT;
    frame.rgb.assign(rgb.begin(), rgb.end());
    return frame;
}

void matchesReference(const Picture& seen, const std::string& name, const Device& device) {
    REQUIRE(seen.width == WIDTH);
    std::error_code ec;
    const std::filesystem::path pictures = picturesDir();
    const std::filesystem::path file     = pictures / (name + ".png");
    if (asked("VKM_UPDATE_PICTURES")) {
        std::filesystem::create_directories(pictures, ec);
        CHECK(writeScreenshotFile(file.string(), seen.width, seen.height, seen.rgb));
        writeText(pictures / "renderer.txt", device.renderer() + "\n");
        return;
    }

    skipUnlessMadeOn(device);

    int width = 0, height = 0, channels = 0;
    // Top row first, as written: a cook or an import on this thread may have turned reads bottom up (decodeImagesBottomUp).
    stbi_set_flip_vertically_on_load_thread(0);
    stbi_uc* pixels = stbi_load(file.string().c_str(), &width, &height, &channels, 3);
    REQUIRE(pixels != nullptr);
    REQUIRE(width == static_cast<int>(WIDTH));
    REQUIRE(height == static_cast<int>(HEIGHT));
    Picture reference;
    reference.width  = static_cast<uint32_t>(width);
    reference.height = static_cast<uint32_t>(height);
    reference.rgb.assign(pixels, pixels + static_cast<size_t>(width) * height * 3);
    stbi_image_free(pixels);

    const float apart = differing(seen, reference);
    CHECK(apart <= SAME_SHARE);
    if (apart <= SAME_SHARE) return;

    // What it drew, and where it differs: white where a channel is past the tolerance.
    const std::filesystem::path out = buildDir() / "test_pictures";
    std::filesystem::create_directories(out, ec);
    Picture where = seen;
    for (size_t i = 0; i < where.rgb.size(); i += 3) {
        bool off = false;
        for (size_t c = 0; c < 3; ++c) {
            off = off || std::abs(int(seen.rgb[i + c]) - int(reference.rgb[i + c])) > SAME_LEVELS;
        }
        for (size_t c = 0; c < 3; ++c) where.rgb[i + c] = off ? 255 : seen.rgb[i + c] / 4;
    }
    writeScreenshotFile((out / (name + ".png")).string(), seen.width, seen.height, seen.rgb);
    writeScreenshotFile((out / (name + "_diff.png")).string(), seen.width, seen.height, where.rgb);
}

void matchesReference(Screen& screen, const std::string& name, const std::function<void(int frame)>& before) {
    const Device& device = screen.device();
    if (asked("VKM_UPDATE_PICTURES") || picturesRenderer() == device.renderer()) {
        matchesReference(screen.shot(before), name, device);
        return;
    }
    screen.drawWhole();
    skipUnlessMadeOn(device);
}

} // namespace Vkm::Test
