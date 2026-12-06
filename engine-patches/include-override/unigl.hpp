#ifndef UNIGL_H
#define UNIGL_H
#include <_types.h>

// Map OpenGL 1.x calls to gl4es_gl* so they never collide with Emscripten's WebGL/GLES2 symbols.
#define MANGLE(x) gl4es_gl##x
#include <GL/gl_mangle.h>
#include <GL/gl.h>
#include <GL/glext.h>

// gl4es VBO & state functions used by MCPE 0.8.1 (declare explicitly with mangled names)
#ifdef __cplusplus
extern "C" {
#endif
void gl4es_glGenBuffers(GLsizei n, GLuint* buffers);
void gl4es_glBindBuffer(GLenum target, GLuint buffer);
void gl4es_glBufferData(GLenum target, GLsizeiptr size, const GLvoid* data, GLenum usage);
void gl4es_glDeleteBuffers(GLsizei n, const GLuint* buffers);
#ifdef __cplusplus
}
#endif

#ifndef glDepthRangef
#define glDepthRangef glDepthRange
#endif

void initGlFuncs();
void gluPerspective(GLfloat fovy, GLfloat aspect, GLfloat znear, GLfloat zfar);
int glhUnProjectf(float winx, float winy, float winz, float* modelview, float* projection, int* viewport, float* objectCoordinate);

#endif
