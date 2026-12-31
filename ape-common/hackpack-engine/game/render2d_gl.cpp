// render2d on OpenGL 3.3 core (render2d.h): the boot's minimum (clear, 2D textured quads, present). Only in the build
// without the render layer: with agl (BENTLEY_AGL) the shared render2d.cpp draws the same through agl (Vulkan or OpenGL).
#include "../../agl/render2d.h"
#if !BENTLEY_AGL

#include <glad/glad.h>
#include <GLFW/glfw3.h>

#include <cstdio>
#include <vector>

namespace r2d {

namespace {
GLFWwindow* g_window = nullptr;
GLuint g_program = 0, g_vao = 0, g_vbo = 0, g_white = 0;
GLint g_uRect = -1, g_uColour = -1;
GLuint g_triProgram = 0, g_triVao = 0, g_triVbo = 0;
int g_fbw = 1280, g_fbh = 720;

GLuint compile(GLenum type, const char* src) {
    const GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[512];
        glGetShaderInfoLog(s, sizeof log, nullptr, log);
        std::fprintf(stderr, "render2d: shader: %s\n", log);
    }
    return s;
}

// the 1280x720 space letterboxed into the framebuffer
void viewport() {
    glfwGetFramebufferSize(g_window, &g_fbw, &g_fbh);
    int w = g_fbw, h = g_fbw * 9 / 16;
    if (h > g_fbh) h = g_fbh, w = g_fbh * 16 / 9;
    glViewport((g_fbw - w) / 2, (g_fbh - h) / 2, w, h);
}
} // namespace

bool Init(const Config& cfg) {
    g_window = cfg.window;
    glfwMakeContextCurrent(g_window);
    if (!gladLoadGLLoader(reinterpret_cast<GLADloadproc>(glfwGetProcAddress))) return false;
    glfwSwapInterval(cfg.vsync ? 1 : 0);
    const char* vs = R"(#version 330 core
        uniform vec4 uRect;   // centre x, y, half w, h in 1280x720 pixels
        out vec2 vUv;
        void main() {
            vec2 c = vec2(float(gl_VertexID & 1), float((gl_VertexID >> 1) & 1));
            vUv = c;
            vec2 p = uRect.xy + (c * 2.0 - 1.0) * uRect.zw;
            gl_Position = vec4(p.x / 640.0 - 1.0, 1.0 - p.y / 360.0, 0.0, 1.0);
        })";
    const char* fs = R"(#version 330 core
        uniform sampler2D uTex;
        uniform vec4 uColour;
        in vec2 vUv;
        out vec4 oColour;
        void main() { oColour = texture(uTex, vUv) * uColour; })";
    g_program = glCreateProgram();
    glAttachShader(g_program, compile(GL_VERTEX_SHADER, vs));
    glAttachShader(g_program, compile(GL_FRAGMENT_SHADER, fs));
    glLinkProgram(g_program);
    g_uRect = glGetUniformLocation(g_program, "uRect");
    g_uColour = glGetUniformLocation(g_program, "uColour");
    glGenVertexArrays(1, &g_vao);
    // the GUI pass's triangle lists: position in 1280x720 pixels, UV, a colour per vertex
    const char* tvs = R"(#version 330 core
        layout(location = 0) in vec2 aPos;
        layout(location = 1) in vec2 aUv;
        layout(location = 2) in vec4 aColour;
        out vec2 vUv;
        out vec4 vColour;
        void main() {
            vUv = aUv;
            vColour = aColour;
            gl_Position = vec4(aPos.x / 640.0 - 1.0, 1.0 - aPos.y / 360.0, 0.0, 1.0);
        })";
    const char* tfs = R"(#version 330 core
        uniform sampler2D uTex;
        in vec2 vUv;
        in vec4 vColour;
        out vec4 oColour;
        void main() { oColour = texture(uTex, vUv) * vColour; })";
    g_triProgram = glCreateProgram();
    glAttachShader(g_triProgram, compile(GL_VERTEX_SHADER, tvs));
    glAttachShader(g_triProgram, compile(GL_FRAGMENT_SHADER, tfs));
    glLinkProgram(g_triProgram);
    glGenVertexArrays(1, &g_triVao);
    glGenBuffers(1, &g_triVbo);
    glBindVertexArray(g_triVao);
    glBindBuffer(GL_ARRAY_BUFFER, g_triVbo);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(Vert), reinterpret_cast<void*>(0));
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(Vert), reinterpret_cast<void*>(8));
    glVertexAttribPointer(2, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(Vert), reinterpret_cast<void*>(16));
    glEnableVertexAttribArray(0), glEnableVertexAttribArray(1), glEnableVertexAttribArray(2);
    glBindVertexArray(0);
    const uint8_t white[4] = {255, 255, 255, 255};
    g_white = CreateTexture(1, 1, white);
    return true;
}

void Shutdown() {
    if (g_program) glDeleteProgram(g_program);
    if (g_vao) glDeleteVertexArrays(1, &g_vao);
    if (g_triProgram) glDeleteProgram(g_triProgram);
    if (g_triVao) glDeleteVertexArrays(1, &g_triVao);
    if (g_triVbo) glDeleteBuffers(1, &g_triVbo);
    g_program = g_vao = g_triProgram = g_triVao = g_triVbo = 0;
    (void)g_vbo;
}

void MakeCurrent(bool current) { glfwMakeContextCurrent(current ? g_window : nullptr); }

TextureId CreateTexture(int width, int height, const uint8_t* rgba) {
    GLuint t = 0;
    glGenTextures(1, &t);
    glBindTexture(GL_TEXTURE_2D, t);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    return t;
}
void DestroyTexture(TextureId t) {
    if (t) glDeleteTextures(1, &t);
}

void SetSpaceScale(float, float) {}   // (letterboxed: the build without the render layer has no 3D HUD)
void BeginFrame(int, int) { viewport(); }

void Clear(const uint8_t c[4]) {
    glDisable(GL_SCISSOR_TEST);
    glViewport(0, 0, g_fbw, g_fbh);
    glClearColor(0, 0, 0, 1);   // (the letterbox)
    glClear(GL_COLOR_BUFFER_BIT);
    viewport();
    int vp[4];
    glGetIntegerv(GL_VIEWPORT, vp);
    glEnable(GL_SCISSOR_TEST);
    glScissor(vp[0], vp[1], vp[2], vp[3]);
    glClearColor(c[0] / 255.f, c[1] / 255.f, c[2] / 255.f, c[3] / 255.f);
    glClear(GL_COLOR_BUFFER_BIT);
    glDisable(GL_SCISSOR_TEST);
}

void DrawQuad(TextureId t, float cx, float cy, float w, float h, const uint8_t c[4]) {
    glUseProgram(g_program);
    glBindVertexArray(g_vao);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, t ? t : g_white);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glUniform4f(g_uRect, cx, cy, w * 0.5f, h * 0.5f);
    glUniform4f(g_uColour, c[0] / 255.f, c[1] / 255.f, c[2] / 255.f, c[3] / 255.f);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}

void DrawTriangles(TextureId t, const Vert* v, int count, int blend) {
    if (count <= 0) return;
    glUseProgram(g_triProgram);
    glBindVertexArray(g_triVao);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, t ? t : g_white);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, blend == 1 ? GL_ONE : GL_ONE_MINUS_SRC_ALPHA);
    glBindBuffer(GL_ARRAY_BUFFER, g_triVbo);
    glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(sizeof(Vert) * size_t(count)), v, GL_STREAM_DRAW);
    glDrawArrays(GL_TRIANGLES, 0, count);
    glBindVertexArray(0);
}

void FrameSync(int) {}

void Present() { glfwSwapBuffers(g_window); }

bool ReadPixels(int* width, int* height, std::string* rgb) {
    glfwGetFramebufferSize(g_window, width, height);
    rgb->resize(size_t(*width) * size_t(*height) * 3);
    std::vector<uint8_t> tmp(rgb->size());
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadBuffer(GL_BACK);
    glReadPixels(0, 0, *width, *height, GL_RGB, GL_UNSIGNED_BYTE, tmp.data());
    const size_t row = size_t(*width) * 3;
    for (int y = 0; y < *height; ++y)
        std::copy(tmp.begin() + ptrdiff_t(row * size_t(*height - 1 - y)), tmp.begin() + ptrdiff_t(row * size_t(*height - y)),
                  rgb->begin() + ptrdiff_t(row * size_t(y)));
    return true;
}

} // namespace r2d
#endif  // !BENTLEY_AGL
