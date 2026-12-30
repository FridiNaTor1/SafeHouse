#pragma once

#include "shader_api.h"
#include "../gl.h"

namespace slyforge::dev::shaderRender {
// One fixed program per context. GLSHADER links embedded GLSL on desktop GL
// and selects offline SPIR-V on Vulkan. The graph supplies only 12 floats.
inline GLSHADER program;
inline GLuint vao{}, sampler{};
inline GLint textureUnit{}, rows[3]{};

inline void release() {
    setShaderRenderer(ShaderBackend::Unavailable, nullptr);
    if (program.ID) program.Delete();
    GlDeleteVertexArray(vao);
    if (sampler) glDeleteSamplers(1, &sampler);
    vao = sampler = 0;
}

inline bool prepare() {
    if (program.ID) return true;
    if (!program.FInit("shader_api.vert", "shader_api.frag", "")) return false;
    textureUnit = program.Loc("tex");
    rows[0] = program.Loc("rowR");
    rows[1] = program.Loc("rowG");
    rows[2] = program.Loc("rowB");
    vao = GlNewVertexArray();
    glGenSamplers(1, &sampler);
    if (!vao || !sampler || textureUnit < 0 || rows[0] < 0 || rows[1] < 0 || rows[2] < 0) {
        release();
        return false;
    }
    glSamplerParameteri(sampler, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glSamplerParameteri(sampler, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glSamplerParameteri(sampler, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glSamplerParameteri(sampler, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    return true;
}

// Present already resolved MSAA, bound the window for drawing, cleared the
// letterbox and disabled scissoring. Restore all state changed by this draw.
inline bool draw(GLuint input, int x, int y, int width, int height) {
    const auto* transform = activeShaderPass();
    if (!transform || !program.ID || !input || width <= 0 || height <= 0) return false;
    GLint oldProgram{}, oldVao{}, oldUnit{}, oldTexture{}, oldSampler{}, viewport[4]{}, polygon[2]{};
    glGetIntegerv(GL_CURRENT_PROGRAM, &oldProgram);
    glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &oldVao);
    glGetIntegerv(GL_VIEWPORT, viewport);
    glGetIntegerv(GL_POLYGON_MODE, polygon);
    glGetIntegerv(GL_ACTIVE_TEXTURE, &oldUnit);
    glActiveTexture(GL_TEXTURE0);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &oldTexture);
    glGetIntegerv(GL_SAMPLER_BINDING, &oldSampler);
    constexpr GLenum flags[] = {GL_BLEND, GL_DEPTH_TEST, GL_STENCIL_TEST, GL_CULL_FACE};
    bool enabled[4]{};
    for (int i = 0; i < 4; ++i) {
        enabled[i] = glIsEnabled(flags[i]);
        if (enabled[i]) glDisable(flags[i]);
    }
    if (polygon[0] != GL_FILL) glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
    glViewport(x, y, width, height);
    glBindTexture(GL_TEXTURE_2D, input);
    glBindSampler(0, sampler);
    glBindVertexArray(vao);
    program.Use();
    glUniform1i(textureUnit, 0);
    for (int i = 0; i < 3; ++i) glUniform4fv(rows[i], 1, (*transform)[i].data());
    glDrawArrays(GL_TRIANGLES, 0, 3);

    glUseProgram(oldProgram);
    glBindVertexArray(oldVao);
    glBindSampler(0, oldSampler);
    glBindTexture(GL_TEXTURE_2D, oldTexture);
    glActiveTexture(oldUnit);
    glViewport(viewport[0], viewport[1], viewport[2], viewport[3]);
    if (polygon[0] != GL_FILL) glPolygonMode(GL_FRONT_AND_BACK, polygon[0]);
    for (int i = 0; i < 4; ++i) if (enabled[i]) glEnable(flags[i]);
    return true;
}

// Screenshots run before Present, including in an offscreen Test World. Draw
// the same pass to a separate scene-sized target, never back into its source.
inline bool capture(GLuint input, int width, int height, void* pixels) {
    GLint oldTexture{};
    GLboolean mask[4]{};
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &oldTexture);
    glGetBooleanv(GL_COLOR_WRITEMASK, mask);
    const bool scissor = glIsEnabled(GL_SCISSOR_TEST);
    const GLuint texture = GlNewTexture(width, height, GL_NEAREST, true);
    glBindTexture(GL_TEXTURE_2D, oldTexture);
    const GLuint fbo = texture ? GlNewFramebuffer(texture, 0) : 0;
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glDisable(GL_SCISSOR_TEST);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    const bool ok = fbo && glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE &&
                    draw(input, 0, 0, width, height);
    if (ok) {
        glPixelStorei(GL_PACK_ALIGNMENT, 1);
        glReadPixels(0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
    }
    glColorMask(mask[0], mask[1], mask[2], mask[3]);
    if (scissor) glEnable(GL_SCISSOR_TEST);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    if (fbo) GlDeleteFramebuffers(1, &fbo);
    GlDeleteTexture(texture);
    return ok;
}
} // namespace slyforge::dev::shaderRender
