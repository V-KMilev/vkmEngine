#pragma once

// A look at each draw and dispatch before GL runs it, at the programs the backend holds, and at those the driver builds again.

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "vkm_opengl/core/debug.h"
#include "vkm_opengl/core/gl.h"
#include "vkm_opengl/shader/shader_builds.h"

#include "gl_shader_constants.h"

#include "harness/check.h"

namespace Vkm::Test {

/// The label @p program was made under.
inline std::string labelOf(GLuint program) {
    char    label[256] = {};
    GLsizei length     = 0;
    glGetObjectLabel(GL_PROGRAM, program, sizeof(label), &length, label);
    return std::string(label, static_cast<size_t>(length));
}

/**
 * @brief Every program the backend holds.
 *
 * GL lists none, so names are tried with glIsProgram until as many are met as vkmOpenGL holds live.
 */
inline std::vector<GLuint> livePrograms() {
    constexpr GLuint NAMES = 1u << 16;
    const uint32_t live    = Vkm::OpenGL::countShaders().live;
    std::vector<GLuint> programs;
    for (GLuint name = 1; programs.size() < live && name < NAMES; ++name) {
        if (glIsProgram(name)) programs.push_back(name);
    }
    return programs;
}

/**
 * @brief The live programs made from a folder under @p folder, a path below the shaders' root.
 *
 * A program is known by its label up to a '+', its folder's name, unless two folders share that name. The test ends where none is known, as a count of their draws would pass or fail for nothing.
 */
inline std::set<GLuint> programsIn(const std::string& folder) {
    const std::filesystem::path root = Engine::shaderSources().root;
    // Each folder's path by its name, empty for a name two share.
    std::map<std::string, std::string> folders;
    for (const std::filesystem::directory_entry& entry : std::filesystem::recursive_directory_iterator(root)) {
        if (entry.path().extension() != ".shader") continue;
        const std::filesystem::path at = entry.path().parent_path();
        const std::string path = std::filesystem::relative(at, root).generic_string();
        const auto [known, added] = folders.emplace(at.filename().string(), path);
        if (!added && known->second != path) known->second.clear();
    }
    std::set<GLuint> programs;
    for (const GLuint program : livePrograms()) {
        const std::string label = labelOf(program);
        const auto known = folders.find(label.substr(0, label.find('+')));
        if (known != folders.end() && known->second.rfind(folder, 0) == 0) programs.insert(program);
    }
    REQUIRE(!programs.empty());
    return programs;
}

/**
 * @brief Calls a function before each draw and dispatch made while it lives, through every entry point vkmOpenGL draws with.
 *
 * Make it once GL is loaded, as a Screen's device loads it; one lives at a time.
 */
class DrawHook {
    public:
        using Look = void (*)();

    public:
        explicit DrawHook(Look look) {
            s_look                      = look;
            s_drawArrays                = std::exchange(glad_glDrawArrays, drawArrays);
            s_drawArraysInstanced       = std::exchange(glad_glDrawArraysInstanced, drawArraysInstanced);
            s_drawElementsBaseVertex    = std::exchange(glad_glDrawElementsBaseVertex, drawElementsBaseVertex);
            s_multiDrawArrays           = std::exchange(glad_glMultiDrawArrays, multiDrawArrays);
            s_multiDrawElementsIndirect = std::exchange(glad_glMultiDrawElementsIndirect, multiDrawElementsIndirect);
            s_dispatchCompute           = std::exchange(glad_glDispatchCompute, dispatchCompute);
        }

        ~DrawHook() {
            glad_glDrawArrays                = s_drawArrays;
            glad_glDrawArraysInstanced       = s_drawArraysInstanced;
            glad_glDrawElementsBaseVertex    = s_drawElementsBaseVertex;
            glad_glMultiDrawArrays           = s_multiDrawArrays;
            glad_glMultiDrawElementsIndirect = s_multiDrawElementsIndirect;
            glad_glDispatchCompute           = s_dispatchCompute;
            s_look                           = nullptr;
        }

        DrawHook(const DrawHook& other) = delete;
        DrawHook& operator=(const DrawHook& other) = delete;

        DrawHook(DrawHook && other) = delete;
        DrawHook& operator=(DrawHook && other) = delete;

    private:
        static void GLAPIENTRY drawArrays(GLenum mode, GLint first, GLsizei count) {
            s_look();
            s_drawArrays(mode, first, count);
        }

        static void GLAPIENTRY drawArraysInstanced(GLenum mode, GLint first, GLsizei count, GLsizei instances) {
            s_look();
            s_drawArraysInstanced(mode, first, count, instances);
        }

        static void GLAPIENTRY drawElementsBaseVertex(GLenum mode, GLsizei count, GLenum type, const void* indices, GLint base) {
            s_look();
            s_drawElementsBaseVertex(mode, count, type, indices, base);
        }

        static void GLAPIENTRY multiDrawArrays(GLenum mode, const GLint* first, const GLsizei* count, GLsizei draws) {
            s_look();
            s_multiDrawArrays(mode, first, count, draws);
        }

        static void GLAPIENTRY multiDrawElementsIndirect(GLenum mode, GLenum type, const void* indirect, GLsizei draws, GLsizei stride) {
            s_look();
            s_multiDrawElementsIndirect(mode, type, indirect, draws, stride);
        }

        static void GLAPIENTRY dispatchCompute(GLuint x, GLuint y, GLuint z) {
            s_look();
            s_dispatchCompute(x, y, z);
        }

    private:
        static inline Look                               s_look                      = nullptr;
        static inline PFNGLDRAWARRAYSPROC                s_drawArrays                = nullptr;
        static inline PFNGLDRAWARRAYSINSTANCEDPROC       s_drawArraysInstanced       = nullptr;
        static inline PFNGLDRAWELEMENTSBASEVERTEXPROC    s_drawElementsBaseVertex    = nullptr;
        static inline PFNGLMULTIDRAWARRAYSPROC           s_multiDrawArrays           = nullptr;
        static inline PFNGLMULTIDRAWELEMENTSINDIRECTPROC s_multiDrawElementsIndirect = nullptr;
        static inline PFNGLDISPATCHCOMPUTEPROC           s_dispatchCompute           = nullptr;
};

/**
 * @brief The programs the driver builds again for the state it meets while it lives, and which of them it builds in a framebuffer clear.
 *
 * Synchronous debug output is on while it lives, so a note comes in the call that caused it; the log has the driver's notes back after. Make it once GL is loaded, as a Screen's device loads it; one lives at a time.
 */
class Rebuilds {
    public:
        Rebuilds()
            : m_output(glIsEnabled(GL_DEBUG_OUTPUT) == GL_TRUE)
            , m_synchronous(glIsEnabled(GL_DEBUG_OUTPUT_SYNCHRONOUS) == GL_TRUE) {
            s_all.clear();
            s_inClears.clear();
            glEnable(GL_DEBUG_OUTPUT);
            glEnable(GL_DEBUG_OUTPUT_SYNCHRONOUS);
            glDebugMessageCallback(note, nullptr);
            s_clearFloats   = std::exchange(glad_glClearNamedFramebufferfv, clearFloats);
            s_clearUnsigned = std::exchange(glad_glClearNamedFramebufferuiv, clearUnsigned);
        }

        ~Rebuilds() {
            glad_glClearNamedFramebufferfv  = s_clearFloats;
            glad_glClearNamedFramebufferuiv = s_clearUnsigned;
            Vkm::OpenGL::enableGLDebugLogging();
            if (!m_output) glDisable(GL_DEBUG_OUTPUT);
            if (!m_synchronous) glDisable(GL_DEBUG_OUTPUT_SYNCHRONOUS);
        }

        Rebuilds(const Rebuilds& other) = delete;
        Rebuilds& operator=(const Rebuilds& other) = delete;

        Rebuilds(Rebuilds && other) = delete;
        Rebuilds& operator=(Rebuilds && other) = delete;

    public:
        /// The label of each program built again, in the order the driver said so; a note that names none, as it reads.
        std::vector<std::string> all() const { return labeled(s_all); }

        /// Those of all() built in a framebuffer clear.
        std::vector<std::string> inClears() const { return labeled(s_inClears); }

    private:
        // A callback makes no GL call, so the notes are kept as they read and labeled after.
        static void GLAPIENTRY note(
            GLenum,
            GLenum,
            GLuint id,
            GLenum,
            GLsizei,
            const GLchar* text,
            const void*
        ) {
            if (id != REBUILT) return;
            s_all.emplace_back(text);
            if (s_clearing) s_inClears.emplace_back(text);
        }

        static std::vector<std::string> labeled(const std::vector<std::string>& notes) {
            std::vector<std::string> labels;
            for (const std::string& text : notes) {
                // A note reads "... in program <name> is being recompiled ...".
                const char* at = std::strstr(text.c_str(), "in program ");
                GLuint program = 0;
                if (at) std::sscanf(at, "in program %u", &program);
                labels.push_back(program != 0 ? labelOf(program) : text);
            }
            return labels;
        }

        static void GLAPIENTRY clearFloats(
            GLuint framebuffer,
            GLenum buffer,
            GLint drawBuffer,
            const GLfloat* value
        ) {
            s_clearing = true;
            s_clearFloats(framebuffer, buffer, drawBuffer, value);
            s_clearing = false;
        }

        static void GLAPIENTRY clearUnsigned(
            GLuint framebuffer,
            GLenum buffer,
            GLint drawBuffer,
            const GLuint* value
        ) {
            s_clearing = true;
            s_clearUnsigned(framebuffer, buffer, drawBuffer, value);
            s_clearing = false;
        }

    private:
        static constexpr GLuint REBUILT = 131218;  ///< The note a driver gives as it builds a program again.

        const bool m_output;       ///< Whether debug output was on before it.
        const bool m_synchronous;  ///< Whether it was synchronous.

        static inline std::vector<std::string>          s_all;
        static inline std::vector<std::string>          s_inClears;
        static inline bool                              s_clearing      = false;
        static inline PFNGLCLEARNAMEDFRAMEBUFFERFVPROC  s_clearFloats   = nullptr;
        static inline PFNGLCLEARNAMEDFRAMEBUFFERUIVPROC s_clearUnsigned = nullptr;
};

} // namespace Vkm::Test
