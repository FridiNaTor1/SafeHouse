uniform float uTime;
uniform float uCloud;
uniform float uNight;
uniform float uFlash;
uniform vec3 uHorizon;
uniform vec3 uZenith;
uniform vec3 uLightDirection;
uniform vec3 uLightColor;
varying vec3 vView;

float hash2(vec2 cell) {
  return fract(sin(dot(cell, vec2(127.1, 311.7))) * 43758.5453);
}

float smoothNoise(vec2 point) {
  vec2 tile = floor(point);
  vec2 fraction = fract(point);
  vec2 fade = fraction * fraction * (3.0 - 2.0 * fraction);
  return mix(mix(hash2(tile), hash2(tile + vec2(1.0, 0.0)), fade.x),
    mix(hash2(tile + vec2(0.0, 1.0)), hash2(tile + 1.0), fade.x), fade.y);
}

void main() {
  vec3 direction = normalize(vView);
  float elevation = max(direction.y, 0.0);
  vec3 atmosphere = mix(uHorizon, uZenith, pow(smoothstep(0.0, 0.66, elevation), 0.55));
  float angle = clamp(dot(direction, uLightDirection), 0.0, 1.0);
  float halo = pow(angle, 44.0);
  float disc = smoothstep(0.9991, 0.99942, angle);
  atmosphere += uLightColor * (0.29 * halo + 1.15 * disc);

  vec2 flatSky = direction.xz / (0.25 + 2.6 * elevation);
  vec2 shifted = flatSky * vec2(5.0, 14.0) + vec2(uTime * 0.012, 0.0);
  float vapour = smoothNoise(shifted) * 0.62 + smoothNoise(shifted * 2.49) * 0.28 + smoothNoise(shifted * 5.3) * 0.10;
  float opacity = smoothstep(0.47, 0.65, vapour) * uCloud * smoothstep(0.015, 0.19, elevation);
  vec3 clouds = mix(uZenith * 0.57, uHorizon * 0.74 + uLightColor * 0.095, halo);
  atmosphere = mix(atmosphere, clouds, opacity * 0.9);

  vec2 starGrid = flatSky * 104.0;
  float star = step(0.989, hash2(floor(starGrid))) * (1.0 - smoothstep(0.04, 0.17, length(fract(starGrid) - 0.5)));
  atmosphere += vec3(0.58, 0.77, 1.0) * star * uNight * (1.0 - opacity) * smoothstep(0.06, 0.27, elevation);
  atmosphere += vec3(0.43, 0.50, 0.84) * uFlash * (0.48 + 0.4 * opacity);
  gl_FragColor = vec4(atmosphere, 1.0);
  #include <tonemapping_fragment>
  #include <colorspace_fragment>
}
