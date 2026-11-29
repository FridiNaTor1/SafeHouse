#version 430 core
// The post chain's full-screen triangle (Bentley-Release/agl/agl_frame.cpp; the original's PostProc_*_V programs
// draw a screen quad the same way).
layout(location = 0) out vec2 vUv;
void main()
{
    vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));
    vUv = p;
    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}
