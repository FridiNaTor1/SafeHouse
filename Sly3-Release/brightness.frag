#version 430 core
// The picture's gamma (Settings.ini [Graphics] Brightness, gl.cpp FDrawBrightness; shader_api.vert's triangle)
uniform sampler2D tex;
uniform float invGamma;
in vec2 uv;
out vec4 FragColor;
void main() { FragColor = vec4(pow(texture(tex, uv).rgb, vec3(invGamma)), 1.0); }
