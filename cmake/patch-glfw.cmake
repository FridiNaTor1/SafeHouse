# GLFW 3.4 on Wayland asks for a key's name without looking whether there is a keyboard at all: with none (a handheld, a
# television PC with only a controller) the program crashes as soon as a menu shows a key. Run in GLFW's source folder by
# FetchContent's PATCH_COMMAND; does nothing when it has been done.
file(READ src/wl_window.c text)
if(NOT text MATCHES "no keyboard: no key names")
 set(before "const char* _glfwGetScancodeNameWayland(int scancode)\n{\n")
 string(FIND "${text}" "${before}" at)
 if(at EQUAL -1)
  message(FATAL_ERROR "patch-glfw.cmake: GLFW's _glfwGetScancodeNameWayland has changed")
 endif()
 string(REPLACE "${before}" "${before}    if (!_glfw.wl.xkb.state || !_glfw.wl.xkb.keymap)\n        return NULL;   // (no keyboard: no key names)\n\n" text "${text}")
 file(WRITE src/wl_window.c "${text}")
endif()
