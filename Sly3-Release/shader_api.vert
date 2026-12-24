#version 430 core
// The resolved game scene and the window both use bottom-up GL coordinates.
out vec2 uv;
void main()
{
    uv = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));
    gl_Position = vec4(uv * 2.0 - 1.0, 0.0, 1.0);
}
