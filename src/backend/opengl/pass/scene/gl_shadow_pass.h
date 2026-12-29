#pragma once

#include <cstdint>
#include <vector>

#include <glm/glm.hpp>

#include "pass/gl_pass.h"

#include "frame/draw/gl_draw_list.h"
#include "frame/light/gl_shadow_plan.h"

namespace Vkm::Engine {

class GLMaterial;
class GLAssetMirror;
class GLShadowPrograms;

/**
 * @brief Draws the frame's shadow maps as GLShadowPlan planned them, before the forward pass: the movers' tiles and spots into the 2D atlas, point lights into cubes, and the fixed casters into the sun's layers.
 */
class GLShadowPass : public GLPass {
    public:
        /**
         * @brief Draw the casters with @p programs.
         *
         * @param programs The backend's depth programs, outliving this pass.
         */
        explicit GLShadowPass(GLShadowPrograms& programs);
        ~GLShadowPass() override;

        GLShadowPass(const GLShadowPass& other) = delete;
        GLShadowPass& operator=(const GLShadowPass& other) = delete;

        GLShadowPass(GLShadowPass && other) = delete;
        GLShadowPass& operator=(GLShadowPass && other) = delete;

    public:
        void execute(GLFrameContext& ctx) override;

    private:
        /// Where one tile's or face's draws sit in m_draws; `first` is REUSED for one not drawn.
        struct TileDraws {
            uint32_t first = 0;
            uint32_t end   = 0;
        };

        /// One multi-draw of a tile: runs sharing a program, a cut material and a page of the mesh pool.
        struct ShadowDraw {
            const GLMesh*     mesh     = nullptr;  ///< The first run's mesh; every run's shares its page of the pool.
            const GLMaterial* material = nullptr;  ///< The material every run is cut by (GLMaterial::cutsItsShadow); null for solid casters.
            bool              posed    = false;    ///< Posed by the frame's palette: drawn with the skinned program.
            uint32_t          first    = 0;        ///< First command in m_list.
            uint32_t          count    = 0;
        };

    private:
        /**
         * @brief Fill the 2D depth atlas: what moves under the sun, and spots.
         *
         * @param ctx For the shadow plan, its batches and the atlas.
         */
        void render2D(GLFrameContext& ctx);

        /**
         * @brief Draw the rectangles of the sun's layers the plan asks for, depth clamped.
         *
         * @param ctx For the shadow plan, its batches and the atlas.
         */
        void renderSunLayers(GLFrameContext& ctx);

        /**
         * @brief Fill each point light's depth cube.
         *
         * @param ctx For the shadow plan, its batches and the atlas.
         */
        void renderCube(GLFrameContext& ctx);

        /**
         * @brief Start drawing a tile or face against @p lightVP.
         *
         * @param lightVP     World to the light's clip space for this tile or face.
         * @param ditherShift From the tile's texels to the light's fixed grid, which a cut caster's dither is keyed to (Shadow2DJob::ditherOrigin); zero for a face.
         */
        void beginTile(const glm::mat4& lightVP, const glm::vec2& ditherShift);

        /**
         * @brief Write and upload the drawn tiles' commands, and bind the objects they index.
         *
         * @param ctx For the plan and the caster list.
         * @return False when every tile and face is reused.
         */
        bool uploadCasters(GLFrameContext& ctx);

        /// What the copy of the heights shows once the plan's movers are drawn over it (GLShadowAtlas::beginMovers()); 0 where none are near.
        uint64_t signMovers(const GLShadowPlan& plan);

        /**
         * @brief Turn one tile's or face's pre-culled casters into commands and draws.
         *
         * @param ctx   For the asset mirror, the frame's draws and the skin palette.
         * @param batch The surviving caster indices, grouped.
         * @param first Where the batch's indices start in the instance list.
         * @return Where the tile's draws sit in m_draws.
         */
        TileDraws addCasters(const GLFrameContext& ctx, const ShadowCasterBatch& batch, uint32_t first);

        /**
         * @brief Submit one tile's or face's draws against the matrix beginTile() recorded.
         *
         * @param mirror For a cut material's maps.
         * @param tile   Where its draws sit in m_draws.
         */
        void drawTile(const GLAssetMirror& mirror, const TileDraws& tile);

        /**
         * @brief Make the program @p draw draws with current, with this tile's matrix, and a cutting one the dither's shift.
         *
         * @param draw The draw whose program: cut by its material or not, posed or not.
         */
        void useProgram(const ShadowDraw& draw) const;

    private:
        GLShadowPrograms& m_programs;

        glm::mat4 m_lightVP{1.0f};      ///< The matrix of the tile being drawn.
        glm::vec2 m_ditherShift{0.0f};  ///< Its beginTile() dither shift.
        uint32_t  m_tilesDrawn = 0;     ///< Tiles and faces drawn this frame; the rest were reused.

        uint64_t m_heightsDrawn = 0;  ///< How often OPEN_SKY_LAYER was drawn into, all in all.
        uint64_t m_moversSigned = 0;  ///< This frame's signMovers().

        GLDrawList              m_list;        ///< The drawn tiles' and faces' caster lists, end to end, and a command per run.
        std::vector<ShadowDraw> m_draws;       ///< Every drawn tile's draws, tile after tile.
        std::vector<TileDraws>  m_tiles2D;     ///< Each 2D job's draws.
        std::vector<TileDraws>  m_tilesCube;   ///< Each cube face's draws, six per job.
        std::vector<TileDraws>  m_layerRects;  ///< Each sun layer job's draws.
};

} // namespace Vkm::Engine
