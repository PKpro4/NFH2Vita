/*
 * Copyright (C) 2021      Andy Nguyen
 * Copyright (C) 2021      Rinnegatamante
 * Copyright (C) 2022-2023 Volodymyr Atamanenko
 *
 * This software may be modified and distributed under the terms
 * of the MIT license. See the LICENSE file for details.
 */

/**
 * @file  glutil.h
 * @brief OpenGL API initializer, related functions.
 */

#ifndef SOLOADER_GLUTIL_H
#define SOLOADER_GLUTIL_H

#include <vitaGL.h>

#ifdef __cplusplus
extern "C" {
#endif

void gl_init();

void gl_preload();

void gl_swap();

void glCompileShader_soloader(GLuint shader);

GLint glGetUniformLocation_soloader(GLuint program, const GLchar *name);
void glShaderSource_soloader(GLuint shader, GLsizei count,
                             const GLchar **string, const GLint *_length);

/* Wraps glTexImage2D so textures larger than the Vita GPU limit (4096) are
 * reported in the log before being handed to vitaGL. */
void glTexImage2D_soloader(GLenum target, GLint level, GLint internalFormat,
                           GLsizei width, GLsizei height, GLint border,
                           GLenum format, GLenum type, const GLvoid *data);

/* GL error tracer for the texture path (see glutil.c). */
void gltrace_pre(const char *fn);
void gltrace_post(const char *fn, const char *fmt, ...);
void glTexParameteri_soloader(GLenum target, GLenum pname, GLint param);
void glPixelStorei_soloader(GLenum pname, GLint param);
void glTexSubImage2D_soloader(GLenum target, GLint level, GLint xoff, GLint yoff, GLsizei w, GLsizei h,
                              GLenum format, GLenum type, const GLvoid *data);
void glCompressedTexImage2D_soloader(GLenum target, GLint level, GLenum ifmt, GLsizei w, GLsizei h,
                                     GLint border, GLsizei size, const GLvoid *data);
void glGenerateMipmap_soloader(GLenum target);

/* Per-frame draw statistics (see glutil.c). */
void glDrawArrays_soloader(GLenum mode, GLint first, GLsizei count);
void glDrawElements_soloader(GLenum mode, GLsizei count, GLenum type, const void *indices);
void glClear_soloader(GLbitfield mask);
void glClearColor_soloader(GLfloat r, GLfloat g, GLfloat b, GLfloat a);
void glViewport_soloader(GLint x, GLint y, GLsizei w, GLsizei h);
void glBindFramebuffer_soloader(GLenum target, GLuint fb);
void glUseProgram_soloader(GLuint prog);
void glLinkProgram_soloader(GLuint prog);
void gl_trace_steps(int on);

#ifdef __cplusplus
};
#endif

#endif // SOLOADER_GLUTIL_H
