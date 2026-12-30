// WebGL 1 fragment preview, with the preview host supplying vUV and uTime.
precision mediump float;
varying vec2 vUV;
uniform float uTime;

void main() {
    float crest = sin(vUV.y * 42.0 + sin(vUV.x * 17.0) - uTime * 2.5);
    float light = smoothstep(0.6, 1.0, crest);
    vec3 channel = mix(vec3(0.035, 0.095, 0.18), vec3(0.27, 0.77, 0.82), light);
    gl_FragColor = vec4(channel, 1.0);
}
