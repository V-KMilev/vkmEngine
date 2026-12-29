#include "frame/draw/gl_lit_draw.h"

#include <algorithm>
#include <array>
#include <cstddef>

#include "vkm_opengl/core/context.h"
#include "vkm_opengl/core/gl.h"
#include "vkm_opengl/shader/shader.h"

#include "gl_forward_programs.h"
#include "asset/gl_asset_mirror.h"
#include "asset/gl_material.h"
#include "convention/gl_bindings.h"
#include "frame/draw/gl_instance_batcher.h"
#include "frame/draw/gl_occlusion_cull.h"
#include "frame/snow/gl_snow.h"
#include "frame/water/gl_water.h"
#include "storage/gl_decal_bins.h"
#include "storage/light/gl_irradiance_volume.h"

namespace Vkm::Engine {

namespace {

void setInputs(Vkm::OpenGL::Shader& program, const LitInputs& inputs) {
    inputs.ambient.set(program);
    inputs.fog.set(program);
    program.setUniform1i("u_hasAO", inputs.ao ? 1 : 0);
    program.setUniform1i("u_useClusters", inputs.clusters ? 1 : 0);
    // The baked programs alone read the lightmaps; the plain and layered ones are built without transmission.
    if (program.hasUniform("u_lightmapLayers")) {
        program.setUniform1i("u_lightmapLayers", static_cast<int32_t>(inputs.lightmapLayers));
    }
    if (program.hasUniform("u_hasSceneColor")) {
        program.setUniform1i("u_hasSceneColor", inputs.sceneColor ? 1 : 0);
    }
    // The water program lays no decal.
    if (program.hasUniform("u_decalLayers")) {
        program.setUniform1i("u_decalLayers", inputs.decalLayers ? 1 : 0);
    }
    if (inputs.decalCells) inputs.decalCells->bindGrid(program);
    program.setUniform1i("u_renderMode", static_cast<int32_t>(inputs.mode));
    program.setUniform1i("u_wirePass", inputs.wire ? 1 : 0);
    program.setUniform1i("u_alphaToCoverage", inputs.alphaToCoverage ? 1 : 0);
}

} // namespace

void FogInputs::set(Vkm::OpenGL::ShaderBase& program) const {
    program.setUniform1i("u_hasFog", fog ? 1 : 0);
    if (!program.hasUniform("u_hasAir")) return;
    program.setUniform1i("u_hasAir", air ? 1 : 0);
    if (air) program.setUniform1f("u_airDepth", *air);
}

void AmbientInputs::set(Vkm::OpenGL::ShaderBase& program) const {
    program.setUniform1i("u_hasIBL", ibl ? 1 : 0);
    program.setUniform1f("u_iblIntensity", iblIntensity);
    if (volume) {
        volume->bindForShading(program, volumeBox);
    } else {
        program.setUniform1i("u_hasIrradianceVolume", 0);
    }
}

void drawLit(
    const LitDrawing& drawing,
    const GLInstanceBatcher& batch,
    const LitInputs& inputs,
    const LitRuns& runs
) {
    GLForwardPrograms& programs = drawing.programs;
    const GLAssetMirror& mirror = drawing.mirror;

    const auto submit = [&](const InstanceDraw& draw) {
        if (runs.shown) {
            runs.shown->draw(draw, GLOcclusionCull::Set::Shown);
        } else {
            batch.draw(draw);
        }
    };

    // The material's state is the context's, so it outlasts a program switch.
    std::array<const Vkm::OpenGL::Shader*, GLForwardPrograms::COUNT> told{};
    size_t toldCount = 0;
    const Vkm::OpenGL::Shader* boundProgram = nullptr;
    const GLMaterial* boundMaterial = nullptr;
    const auto use = [&](Vkm::OpenGL::Shader& program, const GLMaterial* material) {
        if (&program != boundProgram) {
            program.bind();
            const auto toldEnd = told.begin() + static_cast<std::ptrdiff_t>(toldCount);
            if (std::find(told.begin(), toldEnd, &program) == toldEnd) {
                setInputs(program, inputs);
                if (&program == &programs.water() && runs.water) runs.water->bind(program);
                told[toldCount++] = &program;
            }
            boundProgram = &program;
        }
        if (material && material != boundMaterial) {
            material->bind(GLBindings::UBOBindingPoints::MATERIAL);
            material->bindTextures(mirror);
            Vkm::OpenGL::setFaceCulling(runs.culled && (runs.blended || !material->doubleSided()));
            boundMaterial = material;
        }
    };
    for (const InstanceDraw& draw : batch.draws()) {
        const GLMaterial*    material = mirror.getMaterial(draw.material);
        Vkm::OpenGL::Shader& program  = runs.water && draw.water
            ? programs.water()
            : programs.programFor(material, draw.skinned, runs.baked, inputs.decalCells != nullptr);
        use(program, material);
        // Blending does not depth-sort a mesh's own faces: the far side first, then the near.
        if (runs.blended && material && material->doubleSided()) {
            Vkm::OpenGL::setCullFace(GL_FRONT);
            submit(draw);
            Vkm::OpenGL::setCullFace(GL_BACK);
        }
        submit(draw);
    }
    if (runs.grids && runs.water) {
        for (const WaterGrid& grid : runs.water->grids()) {
            use(programs.water(), mirror.getMaterial(grid.material));
            runs.water->drawGrid(grid, programs.water());
        }
    }
    if (runs.snow) {
        use(programs.snow(), nullptr);
        runs.snow->draw(programs.snow());
    }
    Vkm::OpenGL::setFaceCulling(true);
}

} // namespace Vkm::Engine
