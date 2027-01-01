#ifndef CANE_PLATFORM_MESA_GL_VERSION_H_
#define CANE_PLATFORM_MESA_GL_VERSION_H_
// Linux: Mesa drivers that stop at OpenGL 4.0 - 4.2 for lack of something the games never use, yet have all they do use
// of 4.3 as extensions (Intel Ivy Bridge: no stencil texturing). Mesa gives such a driver a 4.3 context when
// MESA_GL_VERSION_OVERRIDE asks for one; it reads that once in a process, so the game starts itself again with it.
#include <GLFW/glfw3.h>

#include "gl_context.h"

#if defined(__linux__) && !defined(__ANDROID__)
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace cane::gl {

// After no OpenGL 4.3 window could be made: does not return when the driver is such a one. Otherwise nothing has changed.
// (SAFEHOUSE_MESA_VERSION=0: never; =test: also over an override that is set, which plays a driver of that version.)
inline void RestartWithMesaGl43() {
  const char* choice = std::getenv("SAFEHOUSE_MESA_VERSION");
  const bool test = choice && !std::strcmp(choice, "test");
  if ((choice && !std::strcmp(choice, "0")) || (std::getenv("MESA_GL_VERSION_OVERRIDE") && !test)) return;
  glfwDefaultWindowHints();
  ApplyNativeWindowHints(3, 3);
  glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
  GLFWwindow* probe = glfwCreateWindow(64, 64, "probe", nullptr, nullptr);
  glfwDefaultWindowHints();
  if (!probe) return;
  glfwMakeContextCurrent(probe);
  using GetString = const unsigned char* (*)(unsigned int);
  const auto get = reinterpret_cast<GetString>(glfwGetProcAddress("glGetString"));
  const unsigned char* const text = get ? get(0x1F02) : nullptr;   // (GL_VERSION)
  const std::string version = text ? reinterpret_cast<const char*>(text) : "";
  bool fits = version.size() > 3 && version[0] == '4' && version[1] == '.' && version[2] < '3' && version.find("Mesa") != std::string::npos;
  for (const char* name : {"GL_ARB_shader_storage_buffer_object", "GL_ARB_multi_draw_indirect", "GL_ARB_copy_image", "GL_ARB_clip_control"})
    if (fits && !glfwExtensionSupported(name)) {
      std::printf("OpenGL: %s, without %s\n", version.c_str(), name);
      fits = false;
    }
  glfwMakeContextCurrent(nullptr);
  glfwDestroyWindow(probe);
  if (!fits) return;
  std::ifstream file("/proc/self/cmdline", std::ios::binary);
  const std::string line((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
  std::vector<char*> arguments;
  for (size_t at = 0; at < line.size(); at += std::strlen(line.c_str() + at) + 1) arguments.push_back(const_cast<char*>(line.c_str() + at));
  if (arguments.empty()) return;
  arguments.push_back(nullptr);
  std::printf("OpenGL: %s has what the game uses of 4.3: starting again with MESA_GL_VERSION_OVERRIDE=4.3\n", version.c_str());
  std::fflush(nullptr);
  setenv("MESA_GL_VERSION_OVERRIDE", "4.3", 1);
  setenv("MESA_GLSL_VERSION_OVERRIDE", "430", 1);
  if (test) setenv("SAFEHOUSE_MESA_VERSION", "0", 1);
  execv("/proc/self/exe", arguments.data());
  std::printf("OpenGL: the new start failed\n");
}

}  // namespace cane::gl
#else
namespace cane::gl {
inline void RestartWithMesaGl43() {}
}  // namespace cane::gl
#endif
#endif  // CANE_PLATFORM_MESA_GL_VERSION_H_
