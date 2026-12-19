/* OpenGL 3.3 core functions, from the context through SDL_GL_GetProcAddress (gl_load.c): no OpenGL library is linked, so
 * the program starts where there is none. Types and constants come from SDL's headers. Include this, not SDL_opengl.h. */
#ifndef PWR_GL_LOAD_H
#define PWR_GL_LOAD_H
#include <SDL_opengl.h>

/* X(return type, name, (parameters)) */
#define LM_GL_FUNCS(X) \
    X(const GLubyte *, glGetString, (GLenum name)) \
    X(const GLubyte *, glGetStringi, (GLenum name, GLuint index)) \
    X(void, glGetIntegerv, (GLenum pname, GLint *data)) \
    X(GLenum, glGetError, (void)) \
    X(void, glViewport, (GLint x, GLint y, GLsizei w, GLsizei h)) \
    X(void, glDepthRange, (GLdouble n, GLdouble f)) \
    X(void, glScissor, (GLint x, GLint y, GLsizei w, GLsizei h)) \
    X(void, glEnable, (GLenum cap)) \
    X(void, glDisable, (GLenum cap)) \
    X(void, glBlendFunc, (GLenum s, GLenum d)) \
    X(void, glBlendFuncSeparate, (GLenum sc, GLenum dc, GLenum sa, GLenum da)) \
    X(void, glBlendEquationSeparate, (GLenum c, GLenum a)) \
    X(void, glBlendColor, (GLfloat r, GLfloat g, GLfloat b, GLfloat a)) \
    X(void, glColorMask, (GLboolean r, GLboolean g, GLboolean b, GLboolean a)) \
    X(void, glDepthMask, (GLboolean flag)) \
    X(void, glDepthFunc, (GLenum func)) \
    X(void, glStencilFunc, (GLenum func, GLint ref, GLuint mask)) \
    X(void, glStencilOp, (GLenum sfail, GLenum dpfail, GLenum dppass)) \
    X(void, glStencilMask, (GLuint mask)) \
    X(void, glCullFace, (GLenum mode)) \
    X(void, glFrontFace, (GLenum mode)) \
    X(void, glClearColor, (GLfloat r, GLfloat g, GLfloat b, GLfloat a)) \
    X(void, glClearDepth, (GLdouble d)) \
    X(void, glClearStencil, (GLint s)) \
    X(void, glClear, (GLbitfield mask)) \
    X(void, glClearBufferfv, (GLenum buffer, GLint drawbuffer, const GLfloat *value)) \
    X(void, glClearBufferfi, (GLenum buffer, GLint drawbuffer, GLfloat depth, GLint stencil)) \
    X(void, glFinish, (void)) \
    X(void, glFlush, (void)) \
    X(void, glPixelStorei, (GLenum pname, GLint param)) \
    X(void, glReadPixels, (GLint x, GLint y, GLsizei w, GLsizei h, GLenum format, GLenum type, void *pixels)) \
    X(void, glReadBuffer, (GLenum src)) \
    X(void, glDrawBuffer, (GLenum buf)) \
    X(void, glDrawArrays, (GLenum mode, GLint first, GLsizei count)) \
    X(void, glDrawElements, (GLenum mode, GLsizei count, GLenum type, const void *indices)) \
    X(void, glDrawElementsBaseVertex, (GLenum mode, GLsizei count, GLenum type, const void *indices, GLint basevertex)) \
    /* textures */ \
    X(void, glGenTextures, (GLsizei n, GLuint *textures)) \
    X(void, glDeleteTextures, (GLsizei n, const GLuint *textures)) \
    X(void, glBindTexture, (GLenum target, GLuint texture)) \
    X(void, glActiveTexture, (GLenum texture)) \
    X(void, glTexImage2D, (GLenum target, GLint level, GLint internalformat, GLsizei w, GLsizei h, GLint border, GLenum format, GLenum type, const void *pixels)) \
    X(void, glTexSubImage2D, (GLenum target, GLint level, GLint x, GLint y, GLsizei w, GLsizei h, GLenum format, GLenum type, const void *pixels)) \
    X(void, glTexParameteri, (GLenum target, GLenum pname, GLint param)) \
    X(void, glTexParameterf, (GLenum target, GLenum pname, GLfloat param)) \
    X(void, glTexParameterfv, (GLenum target, GLenum pname, const GLfloat *params)) \
    X(void, glTexBuffer, (GLenum target, GLenum internalformat, GLuint buffer)) \
    X(void, glGenerateMipmap, (GLenum target)) \
    X(void, glCopyTexSubImage2D, (GLenum target, GLint level, GLint x, GLint y, GLint sx, GLint sy, GLsizei w, GLsizei h)) \
    X(void, glGenSamplers, (GLsizei n, GLuint *samplers)) \
    X(void, glDeleteSamplers, (GLsizei n, const GLuint *samplers)) \
    X(void, glBindSampler, (GLuint unit, GLuint sampler)) \
    X(void, glSamplerParameteri, (GLuint sampler, GLenum pname, GLint param)) \
    X(void, glSamplerParameterf, (GLuint sampler, GLenum pname, GLfloat param)) \
    /* framebuffers */ \
    X(void, glGenFramebuffers, (GLsizei n, GLuint *framebuffers)) \
    X(void, glDeleteFramebuffers, (GLsizei n, const GLuint *framebuffers)) \
    X(void, glBindFramebuffer, (GLenum target, GLuint framebuffer)) \
    X(void, glFramebufferTexture2D, (GLenum target, GLenum attachment, GLenum textarget, GLuint texture, GLint level)) \
    X(GLenum, glCheckFramebufferStatus, (GLenum target)) \
    X(void, glBlitFramebuffer, (GLint sx0, GLint sy0, GLint sx1, GLint sy1, GLint dx0, GLint dy0, GLint dx1, GLint dy1, GLbitfield mask, GLenum filter)) \
    X(void, glDrawBuffers, (GLsizei n, const GLenum *bufs)) \
    /* buffers, vertex arrays */ \
    X(void, glGenBuffers, (GLsizei n, GLuint *buffers)) \
    X(void, glDeleteBuffers, (GLsizei n, const GLuint *buffers)) \
    X(void, glBindBuffer, (GLenum target, GLuint buffer)) \
    X(void, glBindBufferBase, (GLenum target, GLuint index, GLuint buffer)) \
    X(void, glBindBufferRange, (GLenum target, GLuint index, GLuint buffer, GLintptr offset, GLsizeiptr size)) \
    X(void, glBufferData, (GLenum target, GLsizeiptr size, const void *data, GLenum usage)) \
    X(void, glBufferSubData, (GLenum target, GLintptr offset, GLsizeiptr size, const void *data)) \
    X(void *, glMapBufferRange, (GLenum target, GLintptr offset, GLsizeiptr length, GLbitfield access)) \
    X(GLboolean, glUnmapBuffer, (GLenum target)) \
    X(void, glGenVertexArrays, (GLsizei n, GLuint *arrays)) \
    X(void, glDeleteVertexArrays, (GLsizei n, const GLuint *arrays)) \
    X(void, glBindVertexArray, (GLuint array)) \
    X(void, glEnableVertexAttribArray, (GLuint index)) \
    X(void, glDisableVertexAttribArray, (GLuint index)) \
    X(void, glVertexAttribPointer, (GLuint index, GLint size, GLenum type, GLboolean normalized, GLsizei stride, const void *pointer)) \
    X(void, glVertexAttribIPointer, (GLuint index, GLint size, GLenum type, GLsizei stride, const void *pointer)) \
    /* shaders */ \
    X(GLuint, glCreateShader, (GLenum type)) \
    X(void, glShaderSource, (GLuint shader, GLsizei count, const GLchar *const *string, const GLint *length)) \
    X(void, glCompileShader, (GLuint shader)) \
    X(void, glGetShaderiv, (GLuint shader, GLenum pname, GLint *params)) \
    X(void, glGetShaderInfoLog, (GLuint shader, GLsizei size, GLsizei *length, GLchar *log)) \
    X(void, glDeleteShader, (GLuint shader)) \
    X(GLuint, glCreateProgram, (void)) \
    X(void, glAttachShader, (GLuint program, GLuint shader)) \
    X(void, glBindAttribLocation, (GLuint program, GLuint index, const GLchar *name)) \
    X(void, glLinkProgram, (GLuint program)) \
    X(void, glGetProgramiv, (GLuint program, GLenum pname, GLint *params)) \
    X(void, glGetProgramInfoLog, (GLuint program, GLsizei size, GLsizei *length, GLchar *log)) \
    X(void, glDeleteProgram, (GLuint program)) \
    X(void, glUseProgram, (GLuint program)) \
    X(GLint, glGetUniformLocation, (GLuint program, const GLchar *name)) \
    X(GLuint, glGetUniformBlockIndex, (GLuint program, const GLchar *name)) \
    X(void, glUniformBlockBinding, (GLuint program, GLuint index, GLuint binding)) \
    X(void, glUniform1i, (GLint location, GLint v)) \
    X(void, glUniform4fv, (GLint location, GLsizei count, const GLfloat *v)) \
    /* sync */ \
    X(GLsync, glFenceSync, (GLenum condition, GLbitfield flags)) \
    X(GLenum, glClientWaitSync, (GLsync sync, GLbitfield flags, GLuint64 timeout)) \
    X(void, glWaitSync, (GLsync sync, GLbitfield flags, GLuint64 timeout)) \
    X(void, glDeleteSync, (GLsync sync)) \
    /* timer queries (core 3.3) */ \
    X(void, glGenQueries, (GLsizei n, GLuint *ids)) \
    X(void, glDeleteQueries, (GLsizei n, const GLuint *ids)) \
    X(void, glBeginQuery, (GLenum target, GLuint id)) \
    X(void, glEndQuery, (GLenum target)) \
    X(void, glGetQueryObjectiv, (GLuint id, GLenum pname, GLint *params)) \
    X(void, glGetQueryObjectui64v, (GLuint id, GLenum pname, GLuint64 *params))

#define X(ret, name, args) typedef ret (APIENTRY *lm_pfn_##name) args; extern lm_pfn_##name lm_##name;
LM_GL_FUNCS(X)
#undef X
/* the calls below go through the table */
#define glGetString lm_glGetString
#define glGetStringi lm_glGetStringi
#define glGetIntegerv lm_glGetIntegerv
#define glGetError lm_glGetError
#define glViewport lm_glViewport
#define glDepthRange lm_glDepthRange
#define glScissor lm_glScissor
#define glEnable lm_glEnable
#define glDisable lm_glDisable
#define glBlendFunc lm_glBlendFunc
#define glBlendFuncSeparate lm_glBlendFuncSeparate
#define glBlendEquationSeparate lm_glBlendEquationSeparate
#define glBlendColor lm_glBlendColor
#define glColorMask lm_glColorMask
#define glDepthMask lm_glDepthMask
#define glDepthFunc lm_glDepthFunc
#define glStencilFunc lm_glStencilFunc
#define glStencilOp lm_glStencilOp
#define glStencilMask lm_glStencilMask
#define glCullFace lm_glCullFace
#define glFrontFace lm_glFrontFace
#define glClearColor lm_glClearColor
#define glClearDepth lm_glClearDepth
#define glClearStencil lm_glClearStencil
#define glClear lm_glClear
#define glClearBufferfv lm_glClearBufferfv
#define glClearBufferfi lm_glClearBufferfi
#define glFinish lm_glFinish
#define glFlush lm_glFlush
#define glPixelStorei lm_glPixelStorei
#define glReadPixels lm_glReadPixels
#define glReadBuffer lm_glReadBuffer
#define glDrawBuffer lm_glDrawBuffer
#define glDrawArrays lm_glDrawArrays
#define glDrawElements lm_glDrawElements
#define glDrawElementsBaseVertex lm_glDrawElementsBaseVertex
#define glGenTextures lm_glGenTextures
#define glDeleteTextures lm_glDeleteTextures
#define glBindTexture lm_glBindTexture
#define glActiveTexture lm_glActiveTexture
#define glTexImage2D lm_glTexImage2D
#define glTexSubImage2D lm_glTexSubImage2D
#define glTexParameteri lm_glTexParameteri
#define glTexParameterf lm_glTexParameterf
#define glTexParameterfv lm_glTexParameterfv
#define glTexBuffer lm_glTexBuffer
#define glGenerateMipmap lm_glGenerateMipmap
#define glCopyTexSubImage2D lm_glCopyTexSubImage2D
#define glGenSamplers lm_glGenSamplers
#define glDeleteSamplers lm_glDeleteSamplers
#define glBindSampler lm_glBindSampler
#define glSamplerParameteri lm_glSamplerParameteri
#define glSamplerParameterf lm_glSamplerParameterf
#define glGenFramebuffers lm_glGenFramebuffers
#define glDeleteFramebuffers lm_glDeleteFramebuffers
#define glBindFramebuffer lm_glBindFramebuffer
#define glFramebufferTexture2D lm_glFramebufferTexture2D
#define glCheckFramebufferStatus lm_glCheckFramebufferStatus
#define glBlitFramebuffer lm_glBlitFramebuffer
#define glDrawBuffers lm_glDrawBuffers
#define glGenBuffers lm_glGenBuffers
#define glDeleteBuffers lm_glDeleteBuffers
#define glBindBuffer lm_glBindBuffer
#define glBindBufferBase lm_glBindBufferBase
#define glBindBufferRange lm_glBindBufferRange
#define glBufferData lm_glBufferData
#define glBufferSubData lm_glBufferSubData
#define glMapBufferRange lm_glMapBufferRange
#define glUnmapBuffer lm_glUnmapBuffer
#define glGenVertexArrays lm_glGenVertexArrays
#define glDeleteVertexArrays lm_glDeleteVertexArrays
#define glBindVertexArray lm_glBindVertexArray
#define glEnableVertexAttribArray lm_glEnableVertexAttribArray
#define glDisableVertexAttribArray lm_glDisableVertexAttribArray
#define glVertexAttribPointer lm_glVertexAttribPointer
#define glVertexAttribIPointer lm_glVertexAttribIPointer
#define glCreateShader lm_glCreateShader
#define glShaderSource lm_glShaderSource
#define glCompileShader lm_glCompileShader
#define glGetShaderiv lm_glGetShaderiv
#define glGetShaderInfoLog lm_glGetShaderInfoLog
#define glDeleteShader lm_glDeleteShader
#define glCreateProgram lm_glCreateProgram
#define glAttachShader lm_glAttachShader
#define glBindAttribLocation lm_glBindAttribLocation
#define glLinkProgram lm_glLinkProgram
#define glGetProgramiv lm_glGetProgramiv
#define glGetProgramInfoLog lm_glGetProgramInfoLog
#define glDeleteProgram lm_glDeleteProgram
#define glUseProgram lm_glUseProgram
#define glGetUniformLocation lm_glGetUniformLocation
#define glGetUniformBlockIndex lm_glGetUniformBlockIndex
#define glUniformBlockBinding lm_glUniformBlockBinding
#define glUniform1i lm_glUniform1i
#define glUniform4fv lm_glUniform4fv
#define glFenceSync lm_glFenceSync
#define glClientWaitSync lm_glClientWaitSync
#define glWaitSync lm_glWaitSync
#define glDeleteSync lm_glDeleteSync
#define glGenQueries lm_glGenQueries
#define glDeleteQueries lm_glDeleteQueries
#define glBeginQuery lm_glBeginQuery
#define glEndQuery lm_glEndQuery
#define glGetQueryObjectiv lm_glGetQueryObjectiv
#define glGetQueryObjectui64v lm_glGetQueryObjectui64v

/* every function from the current context; 0 when one is missing (its name in *missing) */
int lm_gl_load(const char **missing);
/* the context's version (e.g. 33, 46) and whether it has an extension */
int lm_gl_version(void);
int lm_gl_has(const char *ext);
/* a program from vertex and fragment GLSL written for Vulkan (shaders/): their #version line is replaced by `header`
   (e.g. "#version 330 core"), VARYING(n) is defined empty (GLSL 3.30 matches varyings by name) and gl_VertexIndex is
   gl_VertexID. 0 on failure, logged with `name`. */
GLuint lm_gl_program(const char *name, const char *header, const char *vs, const char *fs);
/* the same in steps: one shader (header NULL: src as it is, its own #version line kept), and a program of two */
GLuint lm_gl_shader(const char *name, GLenum type, const char *header, const char *src);
GLuint lm_gl_link(const char *name, GLuint vs, GLuint fs);
#ifdef __SWITCH__
#include "lm_gl_lock.h"   /* its driver takes one thread at a time: each call under a lock */
#endif
#endif
