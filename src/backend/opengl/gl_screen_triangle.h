#pragma once

#include <cstdint>

#include "vkm_opengl/core/gl.h"
#include "vkm_opengl/vertex/vertex_array.h"

namespace Vkm::Engine {

/**
 * @brief Attribute-less full-screen triangle: the vertex shader makes its positions and UVs from gl_VertexID.
 *
 * One shared instance serves every pass. Its empty array serves any other attribute-less draw, as the core profile needs one bound.
 */
class GLScreenTriangle {
    public:
        GLScreenTriangle()  = default;
        ~GLScreenTriangle() = default;

        GLScreenTriangle(const GLScreenTriangle& other) = delete;
        GLScreenTriangle& operator=(const GLScreenTriangle& other) = delete;

        GLScreenTriangle(GLScreenTriangle && other) = delete;
        GLScreenTriangle& operator=(GLScreenTriangle && other) = delete;

    public:
        /// The empty array, for another attribute-less draw.
        const Vkm::OpenGL::VertexArray& array() const { return m_vao; }

        /// The 3-vertex fullscreen draw.
        void draw() const { m_vao.drawArrays(GL_TRIANGLES, 0, 3); }

    private:
        Vkm::OpenGL::VertexArray m_vao{"screen_triangle.vao"};
};

/**
 * @brief The attribute-less [-0.5, 0.5] unit cube, for a box about a point, the sky round the eye, a decal's volume or a cube's faces in a bake.
 *
 * The vertex stage makes each corner from gl_VertexID (shaders/opengl/include/unit_cube.glsl). Counter-clockwise seen from outside.
 */
class GLUnitCube {
    public:
        static constexpr int VERTICES = 36;  ///< Two triangles a face, unindexed (UNIT_CUBE_CORNERS).

        GLUnitCube()  = default;
        ~GLUnitCube() = default;

        GLUnitCube(const GLUnitCube& other) = delete;
        GLUnitCube& operator=(const GLUnitCube& other) = delete;

        GLUnitCube(GLUnitCube && other) = delete;
        GLUnitCube& operator=(GLUnitCube && other) = delete;

    public:
        /// The cube's twelve triangles.
        void draw() const { m_vao.drawArrays(GL_TRIANGLES, 0, VERTICES); }

        /// @p count cubes in one draw, told apart by gl_InstanceID.
        void drawInstances(uint32_t count) const { m_vao.drawArraysInstanced(GL_TRIANGLES, 0, VERTICES, count); }

    private:
        Vkm::OpenGL::VertexArray m_vao{"unit_cube.vao"};  ///< Empty: core profile needs one bound.
};

} // namespace Vkm::Engine
