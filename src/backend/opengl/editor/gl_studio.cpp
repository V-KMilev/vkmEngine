#include "editor/gl_studio.h"

#include <chrono>
#include <utility>

#include "vkm_opengl/core/context.h"
#include "vkm_opengl/core/gl.h"
#include "vkm_platform/threading/thread_pool.h"

#include "asset/gl_asset_texture.h"
#include "asset/gl_texture_pages.h"
#include "convention/gl_bindings.h"
#include "core/frame_work.h"
#include "io/asset/engine_assets.h"
#include "storage/light/gl_ibl.h"
#include "resource/asset/texture_params.h"

namespace Vkm::Engine {

namespace {

class RoomTarget final : public GLCubeConvolver::Target {
    public:
        RoomTarget(
            Vkm::OpenGL::FrameBuffer& fbo,
            Vkm::OpenGL::Texture& env,
            const Vkm::OpenGL::Texture& irradiance,
            const Vkm::OpenGL::Texture& prefilter,
            int irradianceSize,
            int prefilterSize
        )
            : m_fbo(fbo)
            , m_env(env)
            , m_irradiance(irradiance)
            , m_prefilter(prefilter)
            , m_irradianceSize(irradianceSize)
            , m_prefilterSize(prefilterSize)
        {}
        ~RoomTarget() override = default;

        RoomTarget(const RoomTarget& other) = delete;
        RoomTarget& operator=(const RoomTarget& other) = delete;

        RoomTarget(RoomTarget && other) = delete;
        RoomTarget& operator=(RoomTarget && other) = delete;

    public:
        // The room's cube is the size of its roughness chain's mirror level.
        void attachSourceFace(int face) override {
            m_fbo.attachLayer(GL_COLOR_ATTACHMENT0, m_env, 0, face);
            Vkm::OpenGL::setViewport(0, 0, m_prefilterSize, m_prefilterSize);
        }
        void makeSourceMips() override { m_env.generateMipmaps(); }
        void bindSource() override { m_env.bindSlot(GLBindings::BakeTextureSlots::SOURCE); }

        void attachIrradiance(int face) override {
            m_fbo.attachLayer(GL_COLOR_ATTACHMENT0, m_irradiance, 0, face);
            Vkm::OpenGL::setViewport(0, 0, m_irradianceSize, m_irradianceSize);
        }

        void attachPrefilter(int face, int mip) override {
            m_fbo.attachLayer(GL_COLOR_ATTACHMENT0, m_prefilter, mip, face);
            Vkm::OpenGL::setViewport(0, 0, m_prefilterSize >> mip, m_prefilterSize >> mip);
        }

    private:
        Vkm::OpenGL::FrameBuffer&   m_fbo;
        Vkm::OpenGL::Texture&       m_env;
        const Vkm::OpenGL::Texture& m_irradiance;
        const Vkm::OpenGL::Texture& m_prefilter;
        int                         m_irradianceSize;
        int                         m_prefilterSize;
};

} // namespace

GLStudio::GLStudio()
    // As many levels as the sky's chain: the forward programs pick a level by roughness over that count (MAX_REFLECTION_LOD).
    : m_steps(GLCubeConvolver::slices(ENV_SIZE, GLIBL::PREFILTER_MIPS))
{
    m_lane.add({*this, &GLStudio::next, &GLStudio::run}, 0, "Editor/Studio");
}

GLStudio::~GLStudio() = default;

void GLStudio::paint(GLCubeConvolver& convolver, GLTexturePages& pages, const TextureAsset& room) {
    // RGBA16F, as the sky's cubes: rendered into, and half floats hold the lights' range.
    m_env        = Vkm::OpenGL::Texture(
        "studio_env",
        {GL_TEXTURE_CUBE_MAP, GL_RGBA16F, ENV_SIZE, ENV_SIZE, 1, mipChainLength(ENV_SIZE, ENV_SIZE)},
        GLIBL::cubeSampling(mipChainLength(ENV_SIZE, ENV_SIZE))
    );
    m_irradiance = Vkm::OpenGL::Texture(
        "studio_irradiance",
        {GL_TEXTURE_CUBE_MAP, GL_RGBA16F, IRRADIANCE_SIZE, IRRADIANCE_SIZE, 1, 1},
        GLIBL::cubeSampling(1)
    );
    m_prefilter  = Vkm::OpenGL::Texture(
        "studio_prefilter",
        {GL_TEXTURE_CUBE_MAP, GL_RGBA16F, ENV_SIZE, ENV_SIZE, 1, GLIBL::PREFILTER_MIPS},
        GLIBL::cubeSampling(GLIBL::PREFILTER_MIPS)
    );

    // Read by nothing after the faces, so its layer goes back with this call; one the engine's folder did not serve paints black. Its upload draws, so the bake's state is set after it.
    const GLAssetTexture image(pages, room);
    bindTarget();
    RoomTarget target(m_fbo, m_env, m_irradiance, m_prefilter, IRRADIANCE_SIZE, ENV_SIZE);
    convolver.paint(image.place(), target);
}

void GLStudio::bindTarget() {
    // Whatever drew last left its state; a bake states what it relies on.
    Vkm::OpenGL::setDepthTest(false);
    Vkm::OpenGL::setFaceCulling(false);
    Vkm::OpenGL::setBlending(false);
    m_fbo.bind();
    m_fbo.setDrawBuffer(GL_COLOR_ATTACHMENT0);
}

bool GLStudio::bake(const GLBackend::PreviewParts& parts) {
    if (m_next >= m_steps.size()) return true;
    m_parts = &parts;
    parts.work.run(m_lane);
    m_parts = nullptr;
    parts.window.bind();
    return m_next >= m_steps.size();
}

std::optional<FrameJob::Piece> GLStudio::next() {
    if (m_next >= m_steps.size()) return std::nullopt;
    if (m_painted) return GLCubeConvolver::pieceOf(m_steps[m_next]);
    if (!m_reading.valid()) {
        std::packaged_task<TextureAsset()> reading([] { return readEngineImage(EngineImages::STUDIO); });
        m_reading = reading.get_future();
        Platform::addTask(std::move(reading));
    }
    if (m_reading.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return std::nullopt;
    return FrameJob::Piece{PAINT_METER, 1, true};
}

uint64_t GLStudio::run(uint64_t) {
    if (!m_painted) {
        paint(m_parts->convolver, m_parts->mirror.texturePages(), m_reading.get());
        m_painted = true;
        return 1;
    }
    const GLCubeConvolver::Step& step = m_steps[m_next];
    bindTarget();
    RoomTarget target(m_fbo, m_env, m_irradiance, m_prefilter, IRRADIANCE_SIZE, ENV_SIZE);
    m_parts->convolver.run(step, target);
    ++m_next;
    // Convolved, the room as painted is read by nothing.
    if (m_next >= m_steps.size()) m_env = Vkm::OpenGL::Texture{};
    return GLCubeConvolver::pieceOf(step).least;
}

void GLStudio::bind() const {
    m_irradiance.bindSlot(GLBindings::IBLTextureSlots::IRRADIANCE);
    m_prefilter.bindSlot(GLBindings::IBLTextureSlots::PREFILTER);
    // The chain's first level is the room as painted.
    m_prefilter.bindSlot(GLBindings::IBLTextureSlots::ENV_CUBE);
}

} // namespace Vkm::Engine
