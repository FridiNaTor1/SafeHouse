#version 430 core
uniform sampler2D tex;
uniform vec4 rowR;
uniform vec4 rowG;
uniform vec4 rowB;
in vec2 uv;
out vec4 FragColor;
void main()
{
    vec4 sampleColor = vec4(texture(tex, uv).rgb, 1.0);
    vec3 rgb = vec3(dot(rowR, sampleColor), dot(rowG, sampleColor), dot(rowB, sampleColor));
    FragColor = vec4(clamp(rgb, 0.0, 1.0), 1.0);
}
