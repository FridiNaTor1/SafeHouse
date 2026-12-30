# Harbor Observatory

Open the built `SlyForge-Environment-Lab.html` in a browser with WebGL 2. It works offline and requires no SafeHouse installation.

- Use **Golden hour**, **Twilight** or **Storm front** to change the lighting and atmosphere. Customize waves, reflections, time of day, clouds and fog at the right.
- Drag to orbit, scroll to zoom, and use **Reset view** to return to the default camera.
- **Simulate lightning** triggers a single flash. **Lightning flashes** enables occasional strikes while the animation is running.
- Open **Shader source** to inspect and copy the water or sky GLSL. The code uses Three.js shader chunks for color management.

This original showcase demonstrates authoring and rendering in standalone WebGL. Its GLSL shaders use the sample's own uniforms and renderer. Sly 3 in SafeHouse uses game-specific water, sky, lights and shaders, and the sample does not register GLSL in that renderer. The separate [SafeHouse overlay samples](../README.md) include a game-loaded texture replacement and a locally built map patch.

## Build from source

Install Node.js and add `three@0.181.2` and `esbuild@0.28.2` to a local working directory. Run this from the sample source directory. Use the existing SDK development checkout as the second argument if it already contains those dependencies.

```powershell
node .\build.mjs .\environment-output C:\Path\To\SdkDevelopmentCheckout
```

The output embeds the original procedural scene, three shader sources and the required Three.js runtime under its MIT license. No third-party art or retail game files are required.
