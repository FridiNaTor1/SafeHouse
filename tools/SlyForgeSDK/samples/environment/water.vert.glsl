uniform float uTime;
uniform float uWaves;
varying vec3 vSurface;

void main() {
  vec4 world = modelMatrix * vec4(position, 1.0);
  vec2 p = world.xz;
  float swells = sin(p.x * 0.39 + p.y * 0.24 + 1.24 * uTime)
    + 0.65 * sin(p.x * -0.55 + p.y * 0.33 - 0.96 * uTime);
  world.y += 0.087 * uWaves * swells;
  vSurface = world.xyz;
  gl_Position = projectionMatrix * viewMatrix * world;
}
