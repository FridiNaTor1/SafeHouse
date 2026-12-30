// gx2gl's CafeGLSL source rewrites (shader_compat.cpp, MIT License, Copyright (c) 2026 Josiah Walker).
#pragma once
#include <glad/glad.h>
#include <stdint.h>

#ifndef GL33_MAX_COMBINED_TEXTURE_IMAGE_UNITS
#define GL33_MAX_COMBINED_TEXTURE_IMAGE_UNITS 16
#endif

#ifdef __cplusplus
extern "C" {
#endif
char *gx2gl_prepare_shader_source_for_cafeglsl(const char *source, GLenum shader_type);
char *gx2gl_prepare_shader_source_for_cafeglsl_ex(const char *source, GLenum shader_type, char *info_log_out,
                                                  int info_log_max_length);
GLint gx2gl_explicit_vertex_input_location(const char *source, const char *name);
bool gx2gl_find_shader_output_info(const char *source, const char *name, GLenum *type_out, GLint *size_out,
                                   uint32_t *component_count_out);
bool gx2gl_validate_program_shader_interfaces(const char *vertex_source, const char *fragment_source,
                                              char *info_log_out, int info_log_max_length);
#ifdef __cplusplus
}
#endif
