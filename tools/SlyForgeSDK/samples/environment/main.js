import {
  ACESFilmicToneMapping, Color, DirectionalLight, FogExp2, HemisphereLight, Mesh, PerspectiveCamera,
  PlaneGeometry, Scene, ShaderMaterial, SphereGeometry, Spherical, SRGBColorSpace, Vector3, WebGLRenderer, BackSide
} from "three";
import { makeHarbor, makeLightning } from "./scene.js";
import waterVertex from "./water.vert.glsl";
import waterFragment from "./water.frag.glsl";
import skyFragment from "./sky.frag.glsl";

const byId = id => document.getElementById(id);
const canvasHost = byId("canvasHost");
const status = byId("state");
const sliders = ["wind", "glint", "night", "cloud", "light"];
const presets = {
  golden: { wind: .34, glint: .76, night: .31, cloud: .36, light: .89, fog: true, storm: false },
  twilight: { wind: .51, glint: .87, night: .61, cloud: .62, light: .74, fog: true, storm: false },
  storm: { wind: .90, glint: .63, night: .82, cloud: .98, light: .42, fog: true, storm: true }
};
const labels = {
  water: ["Water · fragment shader", "Surface normals, Fresnel sky reflections, highlights and distance fog.", waterFragment],
  waves: ["Water · vertex shader", "Two moving waves displace the water plane along its vertical axis.", waterVertex],
  sky: ["Sky · fragment shader", "Atmosphere gradient, a directional light halo, procedural clouds and stars.", skyFragment]
};
const settings = { ...presets.twilight };
const themeByHour = [
  { horizon: "#abd7ec", zenith: "#3673b6", light: "#ffedd0", scene: "#b8d8ff" },
  { horizon: "#ec9a82", zenith: "#5951ab", light: "#ffd798", scene: "#a9aff2" },
  { horizon: "#756d9e", zenith: "#151d43", light: "#f5d2b7", scene: "#a7b6ff" },
  { horizon: "#393e67", zenith: "#101324", light: "#b1bcf4", scene: "#7a9cd8" }
];
let reloadColors = () => {};
let strike = () => {};
let resetCamera = () => {};
let paused = false;
let codeOpen = false;

function refreshInputs() {
  for (const id of sliders) {
    byId(id).value = settings[id];
    byId(id + "Value").value = id === "night"
      ? ["Day", "Dusk", "Twilight", "Night"][Math.min(3, Math.floor(settings.night * 4))]
      : Math.round(settings[id] * 100) + "%";
  }
  for (const id of ["fog", "storm"]) byId(id).checked = settings[id];
  reloadColors();
}

function selectPreset(name) {
  for (const button of document.querySelectorAll("[data-preset]")) {
    const active = name === button.dataset.preset;
    button.classList.toggle("selected", active);
    button.setAttribute("aria-pressed", active);
  }
  if (name) {
    Object.assign(settings, presets[name]);
    refreshInputs();
  }
}

for (const button of document.querySelectorAll("[data-preset]")) {
  button.addEventListener("click", () => selectPreset(button.dataset.preset));
}
for (const id of sliders) {
  byId(id).addEventListener("input", () => {
    settings[id] = Number(byId(id).value);
    selectPreset(null);
    refreshInputs();
  });
}
for (const id of ["fog", "storm"]) {
  byId(id).addEventListener("change", () => {
    settings[id] = byId(id).checked;
    selectPreset(null);
    refreshInputs();
  });
}
byId("strike").addEventListener("click", () => strike());
byId("resetView").addEventListener("click", () => resetCamera());
byId("pause").addEventListener("click", () => {
  paused = !paused;
  byId("pause").setAttribute("aria-pressed", paused);
  byId("pause").textContent = paused ? "Resume" : "Pause";
  status.textContent = paused ? "Animation paused" : "Interactive environment";
});
byId("fullscreen").addEventListener("click", async () => {
  try {
    if (document.fullscreenElement) await document.exitFullscreen();
    else await byId("viewport").requestFullscreen();
  } catch {
    status.textContent = "Full screen is unavailable";
  }
});
function changeWorkspace(code) {
  codeOpen = code;
  byId("viewport").hidden = code;
  byId("codeView").hidden = !code;
  for (const [tab, active] of [["sceneTab", !code], ["codeTab", code]]) {
    byId(tab).classList.toggle("selected", active);
    byId(tab).setAttribute("aria-pressed", active);
  }
}
byId("sceneTab").addEventListener("click", () => changeWorkspace(false));
byId("codeTab").addEventListener("click", () => changeWorkspace(true));
function showShader() {
  const [name, explanation, source] = labels[byId("shaderFile").value];
  byId("shaderDetail").textContent = name + " · " + explanation;
  byId("shaderCode").textContent = source;
}
byId("shaderFile").addEventListener("change", showShader);
byId("copy").addEventListener("click", async () => {
  const source = byId("shaderCode");
  try {
    await navigator.clipboard.writeText(source.textContent);
    status.textContent = "Shader source copied";
  } catch {
    const range = document.createRange();
    range.selectNodeContents(source);
    window.getSelection().removeAllRanges();
    window.getSelection().addRange(range);
    status.textContent = "Shader source selected. Press Ctrl+C to copy.";
  }
});

function start() {
  const renderer = new WebGLRenderer({ antialias: true, powerPreference: "high-performance" });
  renderer.setPixelRatio(Math.min(window.devicePixelRatio || 1, 1.5));
  renderer.toneMapping = ACESFilmicToneMapping;
  renderer.toneMappingExposure = 1.08;
  renderer.outputColorSpace = SRGBColorSpace;
  renderer.domElement.setAttribute("aria-label", "Harbor scene. Drag to orbit and scroll to zoom.");
  canvasHost.prepend(renderer.domElement);
  const scene = new Scene();
  scene.fog = new FogExp2("#6a6d9d", .023);
  const camera = new PerspectiveCamera(43, 1, .2, 1700);
  const target = new Vector3(.35, 1.85, -8.0);
  const origin = new Vector3(14.55, 8.15, 21.3);
  const pivot = new Spherical().setFromVector3(origin.clone().sub(target));
  const lights = new DirectionalLight("#f4bc9e", 2);
  const ambient = new HemisphereLight("#a2bfff", "#352a46", 2.0);
  scene.add(lights, ambient);
  const beacon = makeHarbor(scene);
  const lightning = makeLightning(scene);

  const shared = {
    uTime: { value: 0 },
    uFlash: { value: 0 },
    uHorizon: { value: new Color() },
    uZenith: { value: new Color() },
    uLightDirection: { value: new Vector3() },
    uLightColor: { value: new Color() }
  };
  const water = new ShaderMaterial({
    uniforms: {
      ...shared, uWaves: { value: .51 }, uReflection: { value: .87 }, uFog: { value: .58 }, uBeacon: { value: beacon }
    },
    vertexShader: waterVertex, fragmentShader: waterFragment
  });
  const ocean = new Mesh(new PlaneGeometry(820, 820, 180, 180), water);
  ocean.position.set(0, -.09, -155);
  ocean.rotation.x = -Math.PI / 2;
  scene.add(ocean);

  const sky = new ShaderMaterial({
    uniforms: { ...shared, uCloud: { value: .62 }, uNight: { value: .61 } },
    vertexShader: "varying vec3 vView; void main() { vView = position; gl_Position = projectionMatrix * modelViewMatrix * vec4(position, 1.0); }",
    fragmentShader: skyFragment, side: BackSide, depthWrite: false
  });
  const atmosphere = new Mesh(new SphereGeometry(730, 40, 24), sky);
  atmosphere.renderOrder = -10;
  scene.add(atmosphere);

  const colorEnd = new Color();
  function themeColor(color, key, start, end, fraction) {
    color.set(start[key]).lerp(colorEnd.set(end[key]), fraction);
  }
  reloadColors = () => {
    const hour = settings.night * 3;
    const index = Math.min(themeByHour.length - 2, Math.floor(hour));
    const start = themeByHour[index], end = themeByHour[index + 1], fraction = hour - index;
    themeColor(shared.uHorizon.value, "horizon", start, end, fraction);
    themeColor(shared.uZenith.value, "zenith", start, end, fraction);
    themeColor(shared.uLightColor.value, "light", start, end, fraction);
    themeColor(ambient.color, "scene", start, end, fraction);
    lights.color.copy(shared.uLightColor.value);
    const altitude = .045 + Math.pow(1.0 - settings.night, 2.3) * .49;
    shared.uLightDirection.value.set(-.47 + settings.night * .38, altitude, -1.0).normalize();
    lights.position.copy(shared.uLightDirection.value).multiplyScalar(15);
    scene.fog.density = settings.fog ? .006 + .009 * settings.cloud : 0;
    scene.fog.color.copy(shared.uHorizon.value).lerp(shared.uZenith.value, .33);
    water.uniforms.uWaves.value = settings.wind;
    water.uniforms.uReflection.value = settings.glint;
    water.uniforms.uFog.value = settings.fog ? .35 : 0;
    sky.uniforms.uCloud.value = settings.cloud;
    sky.uniforms.uNight.value = Math.max(0, settings.night * 1.7 - .46);
  };

  function positionCamera() {
    camera.position.setFromSpherical(pivot).add(target);
    camera.lookAt(target);
    atmosphere.position.copy(camera.position);
  }
  resetCamera = () => {
    pivot.setFromVector3(origin.clone().sub(target));
    positionCamera();
  };
  resetCamera();
  const screen = renderer.domElement;
  let drag;
  screen.addEventListener("pointerdown", event => {
    if (event.button !== 0) return;
    screen.setPointerCapture(event.pointerId);
    drag = { id: event.pointerId, x: event.clientX, y: event.clientY };
  });
  screen.addEventListener("pointermove", event => {
    if (!drag || drag.id !== event.pointerId) return;
    pivot.theta -= (event.clientX - drag.x) * .0060;
    pivot.phi = Math.min(1.50, Math.max(.87, pivot.phi - (event.clientY - drag.y) * .0050));
    drag.x = event.clientX;
    drag.y = event.clientY;
    positionCamera();
  });
  const endDrag = () => { drag = null; };
  screen.addEventListener("pointerup", endDrag);
  screen.addEventListener("lostpointercapture", endDrag);
  screen.addEventListener("wheel", event => {
    event.preventDefault();
    pivot.radius = Math.max(12, Math.min(66, pivot.radius * Math.exp(event.deltaY * .0009)));
    positionCamera();
  }, { passive: false });
  const measure = () => {
    const { clientWidth: width, clientHeight: height } = canvasHost;
    if (!width || !height) return;
    renderer.setSize(width, height, false);
    camera.aspect = width / height;
    camera.updateProjectionMatrix();
  };
  new ResizeObserver(measure).observe(canvasHost);
  measure();

  let lastFrame = 0, strikeTime = -Infinity, nextStrike = performance.now() + 7200;
  strike = () => {
    strikeTime = performance.now();
    nextStrike = strikeTime + 8500;
    if (codeOpen) changeWorkspace(false);
    status.textContent = "Lightning strike";
  };
  function render(frame) {
    requestAnimationFrame(render);
    const step = Math.min(.05, (frame - lastFrame) / 1000);
    lastFrame = frame;
    if (!paused) {
      shared.uTime.value += step;
      if (settings.storm && frame >= nextStrike) strike();
    }
    const elapsed = frame - strikeTime;
    const flash = elapsed >= 0 && elapsed < 1250 ? Math.pow(1 - elapsed / 1250, 2.2) : 0;
    if (shared.uFlash.value > 0 && flash === 0) status.textContent = paused ? "Animation paused" : "Interactive environment";
    shared.uFlash.value = flash;
    lightning.group.visible = flash > .025;
    lightning.material.opacity = Math.min(1, flash * 1.3);
    lights.intensity = .18 + 2.45 * settings.light + flash * 6;
    ambient.intensity = .85 + 1.8 * settings.light + flash * 1.7;
    if (!codeOpen) renderer.render(scene, camera);
  }
  selectPreset("twilight");
  status.textContent = "Interactive environment";
  requestAnimationFrame(render);
}

try {
  start();
} catch (error) {
  byId("fallback").hidden = false;
  status.textContent = "WebGL renderer unavailable";
  console.error(error);
  selectPreset("twilight");
}
showShader();
