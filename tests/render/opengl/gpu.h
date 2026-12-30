#pragma once

// The GPU tests' world: a headless engine drawing through the editor's backend into an off-screen surface, its frames read back, and the reference pictures they are compared with.

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <glm/glm.hpp>

#include "core/frame/arrival/render_readiness.h"
#include "core/frame_job.h"
#include "core/graphics.h"
#include "core/host_chrome.h"
#include "core/system.h"
#include "ecs/scene.h"
#include "resource/resource_manager.h"
#include "system/render/render_backend.h"

#include "egl_context.h"
#include "harness/game.h"

namespace Vkm::Engine {
class GLBackend;
}

namespace Vkm::OpenGL {
class ComputeShader;
class Texture;
}

namespace Vkm::Test {

inline constexpr uint32_t WIDTH  = 384;  ///< The size every GPU test draws at, 16:9 as a screen is.
inline constexpr uint32_t HEIGHT = 216;

/**
 * @brief A rect of a frame's pixels, x1 and y1 exclusive; the whole frame by default.
 */
struct Rect {
    uint32_t x0 = 0;
    uint32_t y0 = 0;
    uint32_t x1 = WIDTH;
    uint32_t y1 = HEIGHT;

    /// The square of half side @p radius about @p center, kept in the frame.
    static Rect around(const glm::vec2& center, int radius);
};

/**
 * @brief A frame as read back: 8-bit RGB, top row first.
 */
struct Picture {
    uint32_t             width  = 0;
    uint32_t             height = 0;
    std::vector<uint8_t> rgb;

    /// The pixel at @p x, @p y, each channel 0..255.
    glm::vec3 at(uint32_t x, uint32_t y) const;

    /// The mean color of @p rect.
    glm::vec3 mean(const Rect& rect = {}) const;
};

/// A color's brightness as the eye weighs it, in the channels' own scale.
inline float luminance(const glm::vec3& color) {
    return glm::dot(color, glm::vec3(0.2126f, 0.7152f, 0.0722f));
}

inline constexpr int   SAME_LEVELS = 8;       ///< A pixel of two pictures agrees while no channel is further apart.
inline constexpr float SAME_SHARE  = 0.001f;  ///< Two pictures are one while no larger share of their pixels differs.

/**
 * @brief The share of @p rect's pixels of which a channel is more than @p levels apart.
 *
 * @param a      One frame.
 * @param b      Another, the same size.
 * @param levels Levels a channel may be off by and the pixel still agree.
 * @param rect   Where.
 * @return 0 to 1; 1 for frames of different sizes.
 */
float differing(const Picture& a, const Picture& b, int levels = SAME_LEVELS, const Rect& rect = {});

/// The mean difference of every channel over @p rect, in levels; 255 for frames of different sizes.
float meanApart(const Picture& a, const Picture& b, const Rect& rect = {});

/// The share of pixels with a channel past SAME_LEVELS: those not black.
float lit(const Picture& picture);

/**
 * @brief One layer of one level of @p texture, read back as floats; blocks until read.
 *
 * @param texture  The texture.
 * @param level    The mip level.
 * @param layer    As ReadbackBuffer::capture counts layers: a cube's face.
 * @param channels Floats a texel: 4 reads RGBA, 1 red alone.
 * @return Rows bottom first, tightly packed.
 */
std::vector<float> readTexels(
    const Vkm::OpenGL::Texture& texture,
    uint32_t level,
    uint32_t layer,
    uint32_t channels
);

/**
 * @brief The GPU with an off-screen surface WIDTH x HEIGHT, current on this thread.
 *
 * With none the test is skipped, or fails when VKM_GPU_REQUIRED=1.
 */
class Device {
    public:
        Device();
        ~Device() = default;

        Device(const Device& other) = delete;
        Device& operator=(const Device& other) = delete;

        Device(Device && other) = delete;
        Device& operator=(Device && other) = delete;

    public:
        /// GL_RENDERER: which GPU draws.
        const std::string& renderer() const { return m_context.renderer(); }

    private:
        GLContext m_context;
};

/**
 * @brief Runs the probes of tests/render/opengl/probes: compute shaders that work out on the GPU what C++ works out on the CPU.
 */
class Probes {
    public:
        Probes();
        ~Probes();

        Probes(const Probes& other) = delete;
        Probes& operator=(const Probes& other) = delete;

        Probes(Probes && other) = delete;
        Probes& operator=(Probes && other) = delete;

    public:
        /**
         * @brief Run probe @p name over @p rows and read them back.
         *
         * A thread takes a row of the storage buffer at binding 0, 64 threads a group.
         *
         * @param name Its folder in tests/render/opengl/probes.
         * @param rows A multiple of 64.
         * @param set  Sets its uniforms; may be empty.
         * @return The rows as it left them.
         */
        std::vector<glm::vec4> run(
            const std::string& name,
            const std::vector<glm::vec4>& rows,
            const std::function<void(Vkm::OpenGL::ComputeShader&)>& set = {}
        ) const;

    private:
        Device m_device;
};

class OffscreenBackend;  ///< The editor's backend, drawing into the off-screen surface.

inline constexpr int UNDER_WAY = 44;  ///< Frames of 16 ticks a world plays before its picture is taken; the reference pictures hold it there.

/**
 * @brief A headless game drawn on the GPU through the editor's backend, at the off-screen surface's size.
 *
 * It has no splash unless a test adds SplashSystem, and draws no stand-ins with VKM_NO_STAND_INS=1. A test in which the driver logged an error fails as it ends.
 */
class Screen {
    public:
        /// @param tickRate Ticks a second.
        explicit Screen(uint32_t tickRate = 60);
        ~Screen();

        Screen(const Screen& other) = delete;
        Screen& operator=(const Screen& other) = delete;

        Screen(Screen && other) = delete;
        Screen& operator=(Screen && other) = delete;

    public:
        /**
         * @brief Run the world frozen until the renderer is ready, then @p frames frames of @p steps ticks each.
         *
         * Ready is RenderReadiness::ready() with no splash image or loading picture owed, for SETTLE_FRAMES frames in a row. A Game runs only once, so a test makes one call of this, shot(), shots() or drawWhole().
         *
         * @param frames Frames after it is ready.
         * @param each   Called after each of them is drawn, with its number from 1.
         * @param steps  Ticks a frame.
         */
        void play(int frames, const std::function<void(int frame)>& each = {}, int steps = 1);

        /// Ends play after the frame just drawn; call it from `each`.
        void finish() { m_finished = true; }

        /**
         * @brief Run the world frozen until a frame draws all of it: programs compiled, terrains made, assets up.
         *
         * Bakes are not waited for.
         */
        void drawWhole();

        /**
         * @brief Play until the world is under way (UNDER_WAY) and take the frame.
         *
         * @param before Called after each frame, with its number from 1, before the last.
         * @return The last frame.
         */
        Picture shot(const std::function<void(int frame)>& before = {});

        /**
         * @brief Take a frame once the world has played @p first of them, then for each of @p changes make it, freezeUntilReady(), play @p settle frames and take another.
         *
         * @param changes What to change before each frame after the first.
         * @param settle  Frames played after a change is ready, before its frame.
         * @param first   Frames played before the first is taken.
         * @return The frames, the first before any change.
         */
        std::vector<Picture> shots(
            const std::vector<std::function<void()>>& changes,
            int settle = 4,
            int first = UNDER_WAY
        );

        /**
         * @brief Have the game's look be what @p tier draws.
         *
         * The test may change it on, which it could not over a player's choice of the tier.
         */
        void drawAt(Engine::GraphicsPreset tier);

        /**
         * @brief From play's next frame, freeze the world until what it loads has landed, and the renderer is ready again and has no light left to bake.
         *
         * Call it from `each` after a change that loads or bakes.
         */
        void freezeUntilReady() { m_frozen = true; }

        /**
         * @brief From play's next frame, give the work ahead of need more of each frame, for a test that waits until the renderer rests.
         *
         * @param hurries Whether it does; false gives the work the engine's share again.
         * @param least   Seconds: what a frame gives it at the least, for a test of bakes that end in one frame.
         */
        void hurry(bool hurries, float least = 0.0f) {
            m_hurries = hurries;
            m_least   = least;
        }

        /**
         * @brief The frame just drawn, read back as a screenshot is.
         *
         * Also written to the test's directory as frame_<n>.png.
         */
        Picture picture() const;

        /// Has the stand-ins drawn where VKM_NO_STAND_INS=1 leaves them out: for a test about them, before its world runs.
        void drawStandIns();

        /// The renderer's readiness, as its last frame left it.
        Engine::RenderReadiness readiness() const;

        Game&                    game()         { return m_game; }
        const Device&            device() const { return m_device; }
        Engine::Scene&           scene()        { return m_game.scene(); }
        Engine::ResourceManager& resources()    { return m_game.resources(); }
        Engine::Graphics&        graphics()     { return m_game.engine().graphics(); }
        Engine::HostChrome&      chrome()       { return m_game.engine().chrome(); }
        Engine::RenderBackend&   backend();

        /// The OpenGL backend behind backend(), for what it shows only to tests.
        const Engine::GLBackend& gl() const;

    private:
        Device            m_device;            ///< First: the game's backend draws on it, so it outlives the game.
        Game              m_game;
        OffscreenBackend* m_backend  = nullptr;
        mutable int       m_taken    = 0;      ///< Frames picture() has kept.
        bool              m_frozen   = false;  ///< Asked by freezeUntilReady; play clears it once ready.
        bool              m_hurries  = false;
        float             m_least    = 0.0f;
        bool              m_finished = false;
};

/**
 * @brief Spends a covered frame's work budget before the renderer runs, as a large terrain being made does, so each of the backend's jobs takes its smallest piece once every FrameWork::PROGRESS_FRAMES + 1 frames on any machine.
 *
 * Register it at SystemStage::Transform. Frames in play are left alone.
 */
class SlowWork : public Engine::System {
    public:
        SlowWork() { m_lane.add({*this, &SlowWork::next, &SlowWork::rest}, 0, "Test/SlowWork"); }
        ~SlowWork() override = default;

        SlowWork(const SlowWork& other) = delete;
        SlowWork& operator=(const SlowWork& other) = delete;

        SlowWork(SlowWork && other) = delete;
        SlowWork& operator=(SlowWork && other) = delete;

    public:
        void update(Engine::FrameContext& ctx) override;

        /// Whether covered frames from the next on are spent; true at first.
        void setSlow(bool slow) { m_slow = slow; }

    private:
        std::optional<Engine::FrameJob::Piece> next();
        uint64_t rest(uint64_t most);

    private:
        bool                  m_slow  = true;
        Engine::FrameContext* m_frame = nullptr;  ///< The frame still to rest in, or null.
        Engine::FrameLane     m_lane;
};

/// Whether this process is a fresh start that freshStart() launched; it then keeps its frame with keepFreshStart.
bool isFreshStart();

/// In a fresh start, keep @p frame for the run that asked for it.
void keepFreshStart(const Picture& frame);

/**
 * @brief Run @p test again in a process of its own, as a fresh start, and take the frame it kept: the scene drawn with nothing carried over.
 *
 * @param test The test's name, without its area.
 * @return The frame; empty, with a failure, when the run kept none.
 */
Picture freshStart(const std::string& test);

/**
 * @brief Compare @p seen with tests/render/opengl/pictures/<name>.png, by SAME_LEVELS and SAME_SHARE.
 *
 * VKM_UPDATE_PICTURES=1 writes the picture instead. On a GPU other than the one pictures/renderer.txt names, the test is skipped. A failure writes the frame and its differences to test_pictures/ in the build tree.
 *
 * @param seen   The frame.
 * @param name   The reference's name.
 * @param device The GPU it was drawn on.
 */
void matchesReference(const Picture& seen, const std::string& name, const Device& device);

/**
 * @brief Compare @p screen's world, under way, with the reference picture @p name.
 *
 * On another GPU the world is still drawn whole once, so a drawing error fails there too, and then the test is skipped.
 *
 * @param screen The screen, its world set up.
 * @param name   The reference's name.
 * @param before As Screen::shot's.
 */
void matchesReference(Screen& screen, const std::string& name, const std::function<void(int frame)>& before = {});

} // namespace Vkm::Test
