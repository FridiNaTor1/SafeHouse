#pragma once

namespace slyforge::packs {
// The Metal and deko3d programs are prepared offline. A successful program
// creation there does not imply support for glob.frag's four-quadrant sampler.
// Leave the HD replacement bound until their shaders implement that layout.
#if defined(__APPLE__) || defined(__SWITCH__)
inline constexpr bool materialAtlasShader = false;
#else
inline constexpr bool materialAtlasShader = true;
#endif
} // namespace slyforge::packs
