#pragma once

#include <cstdint>
#include <optional>
#include <string>

#include "core/frame/arrival/render_readiness.h"
#include "core/frame_job.h"
#include "offline/gl_air_baker.h"
#include "offline/gl_clouds.h"
#include "offline/gl_ibl_baker.h"
#include "storage/light/gl_atmosphere.h"

namespace Vkm::Engine {

struct Environment;
class GLCubeConvolver;
class GLIBL;
class GLSpentTextures;
struct Clouds;

/// The GPU copy of the image a sky names, as the asset mirror has it this frame.
struct SkyImage {
    GLTexturePlace place;           ///< Its page and layer; no page while there is none.
    uint64_t       upload = 0;      ///< Which upload it is (GLAssetTexture::uploadId), so one made again is baked again.
    bool           coming = false;  ///< None is up yet, as the image still decodes or waits to go up. One that cannot be read never comes.
};

/**
 * @brief The sky's one owner beside its baked light (GLIBL): the air's tables, the procedural sky or the HDR image a scene names, and the bake that keeps the IBL showing it.
 *
 * follow() runs once a frame before anything reads the sky, and decides what is baked; the bake's steps are the pieces of a job (next()). A procedural sky is baked again as the sun or the moon crosses a step (sunStep), or as its clouds light the world otherwise. The light then fades to the new bake as the new clouds fade in, and is shown whole at once after any other change. A bake that has painted its sky runs to its end, so a sky that changes every frame is followed, never started over. An image (RenderView::skyImage) is baked from its GPU copy once that is up, and again whenever the copy is made again. Owns GL programs, so construct it where a context is current.
 */
class GLSky {
    public:
        /**
         * @brief Bakes through @p convolver into @p ibl.
         *
         * @param convolver The backend's cube convolver, outliving this.
         * @param ibl       The light baked from the sky, outliving this.
         * @param spent     Where the cubes the light lets go of go, freed once no frame in flight reads them; outliving this.
         */
        GLSky(GLCubeConvolver& convolver, GLIBL& ibl, GLSpentTextures& spent);
        ~GLSky();

        GLSky(const GLSky& other) = delete;
        GLSky& operator=(const GLSky& other) = delete;

        GLSky(GLSky && other) = delete;
        GLSky& operator=(GLSky && other) = delete;

    public:
        /**
         * @brief Keeps the light showing the sky @p env names, beginning the bake it owes.
         *
         * A sky that names nothing drops the light, without an error. An image not up yet, or unreadable, leaves the light as it was; a bake from an image whose copy went before it was painted ends.
         *
         * @param env   The scene's environment.
         * @param image The GPU copy of the image the sky names this frame, and which upload it is.
         */
        void follow(const Environment& env, const SkyImage& image);

        /**
         * @brief Keeps the clouds over the procedural sky as they are now, and the light that follows them, before follow().
         *
         * @param env     The scene's environment.
         * @param clouds  The weather's.
         * @param eye     Where the sky is seen from.
         * @param height  The picture's, in pixels.
         * @param seconds Since the last frame.
         */
        void followClouds(const Environment& env, const Clouds& clouds, const glm::vec3& eye, uint32_t height, float seconds);

        /**
         * @brief The procedural sky @p env names, with the air's tables drawn for its air.
         *
         * Whatever draws under a sky asks for it first, as the tables hold one air.
         *
         * @param env The environment drawn under: the scene's, or the stand-ins' (GLStandIns).
         * @return None for a sky of an image, or none.
         */
        std::optional<SkyParams> procedural(const Environment& env);

        /// Runs every program of a sky's bake once on the stand-ins' sky (GLStandIns::SKY), whatever sky the scene names (GLIBLBaker::warm()).
        void warm();

        /// The next step of the sky's bake under way; none while none is.
        std::optional<FrameJob::Piece> next();

        /// Takes that step, all of it; after the bake's last, the light shows it or begins to fade to it.
        uint64_t run(uint64_t most);

        /// Takes another world's arrival: a bake under way of the last world's sky ends, and the first of its own is awaited().
        void arrive();

        /**
         * @brief The number of the bake that makes the light show the sky as the last follow() saw it: the one under way if it is of that sky, else the next.
         *
         * @return Its number; 0 when the light shows that sky already, or no light can be baked from it (it names nothing, or an image not up).
         */
        uint64_t due() const { return m_due; }

        /**
         * @brief The steps left until bake @p bake has ended, and the one before it if that is still under way.
         *
         * @param bake What due() answered.
         * @return 0 once it ended, or once the light shows the sky as asked now; so a sky that changes every frame is done after two bakes at most.
         */
        uint32_t left(uint64_t bake) const;

        /**
         * @brief Whether the first light of the world's sky is still to come, its bake under way or its image on its way: a capture made now would have to be made again.
         *
         * A sun that never stops is awaited once.
         */
        bool awaited() const { return !m_lit && (baking() || m_coming || m_clouds.awaited()); }

        /// Whether a bake is under way or the light still fades to one: the light shown is about to change.
        bool baking() const { return m_baker.baking() || m_fadeLeft > 0.0f; }

        /**
         * @brief How far the bake under way has come, for RenderReadiness.
         *
         * @return The steps of the bake under way, or of a world's first while it waits for its clouds; none for a procedural sky's later bakes, as under a moving sun one is always under way.
         */
        RenderReadiness progress() const;

        /// The procedural sky's tables, which the passes read.
        const GLAtmosphere& atmosphere() const { return m_atmosphere; }
        GLAtmosphere&       atmosphere()       { return m_atmosphere; }

        /// The clouds over the procedural sky, whose job the backend runs beside this one's.
        const GLClouds& clouds() const { return m_clouds; }
        GLClouds&       clouds()       { return m_clouds; }

    private:
        /// Draws the air's tables for @p air, unless they already are.
        void drawAir(const Atmosphere::Coefficients& air);

        /// Begins a bake of @p image, the GPU copy of the sky's image @p name, unless its upload is baked or baking.
        void followImage(const SkyImage& image, const std::string& name);

        /// Drops the image asked for, baking or not, for a sky that names none.
        void forgetImage();

        /// Begins a bake of @p sky when the light shown is of another.
        void followProcedural(const SkyParams& sky);

        /// Makes the light show the bake that ended.
        void show();

    private:
        GLIBLBaker       m_baker;       ///< The light, baked from the sky a step at a time.
        GLAirBaker       m_airBaker;    ///< What draws the air's tables.
        GLAtmosphere     m_atmosphere;  ///< The procedural sky's tables.
        GLClouds         m_clouds;
        GLIBL&           m_ibl;         ///< The light baked from the sky.
        GLSpentTextures& m_spent;       ///< Where the light's cubes go once out of use.

        std::optional<Atmosphere::Coefficients> m_bakedAir;  ///< The air the tables are drawn for; none before the first.

        uint64_t m_imageUpload = 0;  ///< The upload of the sky's image the light shows or bakes; 0 while it shows none.

        std::optional<SkyParams> m_shown;  ///< The procedural sky the IBL shows; none while it shows an HDR or nothing.

        uint64_t m_begun    = 0;      ///< The bakes begun; the last of them is the one under way, while one is.
        uint64_t m_due      = 0;      ///< See due().
        float    m_fadeLeft = 0.0f;   ///< The seconds until the light shows the bake that ended; 0 while it does.
        bool     m_lit      = false;  ///< The light shown is of a sky the current world asked for.
        bool     m_coming   = false;  ///< The sky is of an image still to come (SkyImage::coming).
};

} // namespace Vkm::Engine
