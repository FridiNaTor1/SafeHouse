uniform float uTime;
uniform float uWaves;
uniform float uReflection;
uniform float uFog;
uniform float uFlash;
uniform vec3 uLightDirection;
uniform vec3 uLightColor;
uniform vec3 uHorizon;
uniform vec3 uZenith;
uniform vec3 uBeacon;
varying vec3 vSurface;

void main() {
  vec2 p = vSurface.xz;
  float a = p.x * 0.39 + p.y * 0.24 + 1.24 * uTime + 0.78 * sin(0.61 * p.y);
  float b = p.x * -0.55 + p.y * 0.33 - 0.96 * uTime + 0.83 * cos(0.73 * p.x + 0.35 * p.y);
  float c = p.x * 1.17 + p.y * 0.85 + 2.8 * uTime + 0.86 * sin(p.x * 0.91 - p.y * 0.55);
  float small = cos(p.x * 2.38 - p.y * 1.94 - uTime * 2.1 + sin(p.y));
  vec3 normal = normalize(vec3(
    -uWaves * (0.13 * cos(a) - 0.11 * cos(b) + 0.067 * cos(c) + 0.028 * small),
    1.0,
    -uWaves * (0.085 * cos(a) + 0.085 * cos(b) + 0.044 * cos(c) - 0.035 * small)
  ));
  vec3 viewDir = normalize(cameraPosition - vSurface);
  vec3 reflected = reflect(-viewDir, normal);
  float fresnel = 0.14 + 0.86 * pow(1.0 - clamp(dot(viewDir, normal), 0.0, 1.0), 4.0);
  vec3 sky = mix(uHorizon, uZenith, sqrt(max(reflected.y, 0.0)));
  vec3 deepWater = mix(vec3(0.011, 0.028, 0.054), vec3(0.015, 0.077, 0.084), 0.5 + 0.42 * sin(a + 0.4 * sin(b)));
  vec3 water = mix(deepWater, sky, fresnel * uReflection);

  // Blinn-Phong lobe, and an approximation of the beacon path in the rippling surface.
  float light = max(dot(normalize(viewDir + uLightDirection), normal), 0.0);
  water += uLightColor * (0.64 * pow(light, 110.0) + 0.10 * pow(light, 22.0)) * uReflection;
  vec3 beaconDirection = normalize(uBeacon - vSurface);
  float beacon = pow(max(dot(normal, normalize(beaconDirection + viewDir)), 0.0), 95.0);
  float range = exp(-distance(uBeacon.xz, p) * 0.053);
  water += vec3(1.0, 0.45, 0.13) * beacon * range * uReflection * (0.55 + 0.45 * sin(c));

  float ripple = smoothstep(0.42, 0.96, sin(c + 0.34 * sin(a)) * (0.72 + 0.28 * small));
  float fadeRings = exp(-distance(cameraPosition, vSurface) * 0.028);
  water += vec3(0.053, 0.15, 0.16) * ripple * fadeRings * (0.25 + 0.55 * fresnel) * uWaves;
  water += vec3(0.13, 0.16, 0.26) * uFlash;
  float fog = (1.0 - exp(-max(distance(cameraPosition, vSurface) - 24.0, 0.0) * 0.011)) * uFog;
  gl_FragColor = vec4(mix(water, uHorizon * 0.71, fog), 1.0);
  #include <tonemapping_fragment>
  #include <colorspace_fragment>
}
