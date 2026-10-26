// gl_api.h - the OpenGL entry points and constants the port's Direct3D 9 device uses.
//
// Self-contained (no system GL headers: the PS5 payload SDK and vitasdk ship none that match), loaded
// at run time through the platform's GetProcAddress (SDL_GL_GetProcAddress, OSMesaGetProcAddress).
// The subset is OpenGL 2.1 + framebuffer objects, which is also OpenGL ES 2.0's feature set.
#pragma once
#include <stddef.h>

typedef unsigned int GLenum;
typedef unsigned int GLuint;
typedef int GLint;
typedef int GLsizei;
typedef unsigned char GLboolean;
typedef float GLfloat;
typedef double GLdouble;
typedef unsigned int GLbitfield;
typedef unsigned char GLubyte;
typedef char GLchar;
typedef ptrdiff_t GLsizeiptr;
typedef ptrdiff_t GLintptr;

#define GL_FALSE 0
#define GL_TRUE 1
#define GL_NO_ERROR 0
#define GL_ZERO 0
#define GL_ONE 1
#define GL_POINTS 0x0000
#define GL_LINES 0x0001
#define GL_LINE_STRIP 0x0003
#define GL_TRIANGLES 0x0004
#define GL_TRIANGLE_STRIP 0x0005
#define GL_TRIANGLE_FAN 0x0006
#define GL_NEVER 0x0200
#define GL_LESS 0x0201
#define GL_EQUAL 0x0202
#define GL_LEQUAL 0x0203
#define GL_GREATER 0x0204
#define GL_NOTEQUAL 0x0205
#define GL_GEQUAL 0x0206
#define GL_ALWAYS 0x0207
#define GL_SRC_COLOR 0x0300
#define GL_ONE_MINUS_SRC_COLOR 0x0301
#define GL_SRC_ALPHA 0x0302
#define GL_ONE_MINUS_SRC_ALPHA 0x0303
#define GL_DST_ALPHA 0x0304
#define GL_ONE_MINUS_DST_ALPHA 0x0305
#define GL_DST_COLOR 0x0306
#define GL_ONE_MINUS_DST_COLOR 0x0307
#define GL_SRC_ALPHA_SATURATE 0x0308
#define GL_CONSTANT_COLOR 0x8001
#define GL_ONE_MINUS_CONSTANT_COLOR 0x8002
#define GL_FUNC_ADD 0x8006
#define GL_MIN 0x8007
#define GL_MAX 0x8008
#define GL_FUNC_SUBTRACT 0x800A
#define GL_FUNC_REVERSE_SUBTRACT 0x800B
#define GL_FRONT 0x0404
#define GL_BACK 0x0405
#define GL_CW 0x0900
#define GL_CCW 0x0901
#define GL_CULL_FACE 0x0B44
#define GL_DEPTH_TEST 0x0B71
#define GL_STENCIL_TEST 0x0B90
#define GL_KEEP 0x1E00
#define GL_REPLACE 0x1E01
#define GL_INCR 0x1E02
#define GL_DECR 0x1E03
#define GL_INVERT 0x150A
#define GL_INCR_WRAP 0x8507
#define GL_DECR_WRAP 0x8508
#define GL_BLEND 0x0BE2
#define GL_SCISSOR_TEST 0x0C11
#define GL_DITHER 0x0BD0
#define GL_POLYGON_OFFSET_FILL 0x8037
#define GL_UNPACK_ALIGNMENT 0x0CF5
#define GL_PACK_ALIGNMENT 0x0D05
#define GL_MAX_TEXTURE_SIZE 0x0D33
#define GL_TEXTURE_2D 0x0DE1
#define GL_DEPTH_BUFFER_BIT 0x00000100
#define GL_STENCIL_BUFFER_BIT 0x00000400
#define GL_COLOR_BUFFER_BIT 0x00004000
#define GL_UNSIGNED_BYTE 0x1401
#define GL_SHORT 0x1402
#define GL_UNSIGNED_SHORT 0x1403
#define GL_UNSIGNED_INT 0x1405
#define GL_FLOAT 0x1406
#define GL_DEPTH_COMPONENT 0x1902
#define GL_RGB 0x1907
#define GL_RGBA 0x1908
#define GL_VENDOR 0x1F00
#define GL_RENDERER 0x1F01
#define GL_VERSION 0x1F02
#define GL_EXTENSIONS 0x1F03
#define GL_NEAREST 0x2600
#define GL_LINEAR 0x2601
#define GL_NEAREST_MIPMAP_NEAREST 0x2700
#define GL_LINEAR_MIPMAP_NEAREST 0x2701
#define GL_NEAREST_MIPMAP_LINEAR 0x2702
#define GL_LINEAR_MIPMAP_LINEAR 0x2703
#define GL_TEXTURE_MAG_FILTER 0x2800
#define GL_TEXTURE_MIN_FILTER 0x2801
#define GL_TEXTURE_WRAP_S 0x2802
#define GL_TEXTURE_WRAP_T 0x2803
#define GL_REPEAT 0x2901
#define GL_CLAMP_TO_EDGE 0x812F
#define GL_CLAMP_TO_BORDER 0x812D
#define GL_MIRRORED_REPEAT 0x8370
#define GL_TEXTURE_BORDER_COLOR 0x1004
#define GL_TEXTURE_MAX_LEVEL 0x813D
#define GL_TEXTURE_MAX_ANISOTROPY_EXT 0x84FE
#define GL_UNSIGNED_SHORT_5_6_5 0x8363
#define GL_TEXTURE0 0x84C0
#define GL_TEXTURE_CUBE_MAP 0x8513
#define GL_TEXTURE_CUBE_MAP_POSITIVE_X 0x8515
#define GL_ARRAY_BUFFER 0x8892
#define GL_ELEMENT_ARRAY_BUFFER 0x8893
#define GL_STREAM_DRAW 0x88E0
#define GL_STATIC_DRAW 0x88E4
#define GL_DYNAMIC_DRAW 0x88E8
#define GL_FRAGMENT_SHADER 0x8B30
#define GL_VERTEX_SHADER 0x8B31
#define GL_COMPILE_STATUS 0x8B81
#define GL_LINK_STATUS 0x8B82
#define GL_INFO_LOG_LENGTH 0x8B84
#define GL_SHADING_LANGUAGE_VERSION 0x8B8C
#define GL_VERTEX_PROGRAM_POINT_SIZE 0x8642
#define GL_POINT_SPRITE 0x8861
#define GL_CONTEXT_PROFILE_MASK 0x9126
#define GL_CONTEXT_CORE_PROFILE_BIT 0x00000001
#define GL_FRAMEBUFFER 0x8D40
#define GL_RENDERBUFFER 0x8D41
#define GL_COLOR_ATTACHMENT0 0x8CE0
#define GL_DEPTH_ATTACHMENT 0x8D00
#define GL_STENCIL_ATTACHMENT 0x8D20
#define GL_DEPTH_STENCIL_ATTACHMENT 0x821A
#define GL_FRAMEBUFFER_COMPLETE 0x8CD5
#define GL_DEPTH_COMPONENT16 0x81A5
#define GL_DEPTH_COMPONENT24 0x81A6
#define GL_DEPTH24_STENCIL8 0x88F0
#define GL_RGBA8 0x8058
#define GL_RGB565 0x8D62

#if defined(_WIN32)
	#define GLAPI_CALL __stdcall
#else
	#define GLAPI_CALL
#endif

// X(return type, name, parameters); OPT entries may be missing (the device checks).
#define GL_API_FUNCS( X, OPT ) \
	X( const GLubyte *, glGetString, ( GLenum ) ) \
	X( void, glGetIntegerv, ( GLenum, GLint * ) ) \
	X( GLenum, glGetError, ( void ) ) \
	X( void, glEnable, ( GLenum ) ) \
	X( void, glDisable, ( GLenum ) ) \
	X( void, glBlendFunc, ( GLenum, GLenum ) ) \
	X( void, glBlendFuncSeparate, ( GLenum, GLenum, GLenum, GLenum ) ) \
	X( void, glBlendEquation, ( GLenum ) ) \
	OPT( void, glBlendColor, ( GLfloat, GLfloat, GLfloat, GLfloat ) ) \
	X( void, glDepthFunc, ( GLenum ) ) \
	X( void, glDepthMask, ( GLboolean ) ) \
	OPT( void, glDepthRange, ( GLdouble, GLdouble ) ) \
	OPT( void, glDepthRangef, ( GLfloat, GLfloat ) ) \
	X( void, glColorMask, ( GLboolean, GLboolean, GLboolean, GLboolean ) ) \
	X( void, glCullFace, ( GLenum ) ) \
	X( void, glFrontFace, ( GLenum ) ) \
	X( void, glPolygonOffset, ( GLfloat, GLfloat ) ) \
	X( void, glViewport, ( GLint, GLint, GLsizei, GLsizei ) ) \
	X( void, glScissor, ( GLint, GLint, GLsizei, GLsizei ) ) \
	X( void, glClear, ( GLbitfield ) ) \
	X( void, glClearColor, ( GLfloat, GLfloat, GLfloat, GLfloat ) ) \
	OPT( void, glClearDepth, ( GLdouble ) ) \
	OPT( void, glClearDepthf, ( GLfloat ) ) \
	X( void, glClearStencil, ( GLint ) ) \
	X( void, glStencilFunc, ( GLenum, GLint, GLuint ) ) \
	X( void, glStencilOp, ( GLenum, GLenum, GLenum ) ) \
	X( void, glStencilMask, ( GLuint ) ) \
	X( void, glPixelStorei, ( GLenum, GLint ) ) \
	X( void, glReadPixels, ( GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, void * ) ) \
	X( void, glFinish, ( void ) ) \
	X( void, glFlush, ( void ) ) \
	X( void, glGenTextures, ( GLsizei, GLuint * ) ) \
	X( void, glDeleteTextures, ( GLsizei, const GLuint * ) ) \
	X( void, glBindTexture, ( GLenum, GLuint ) ) \
	X( void, glActiveTexture, ( GLenum ) ) \
	X( void, glTexImage2D, ( GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum, const void * ) ) \
	X( void, glTexSubImage2D, ( GLenum, GLint, GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, const void * ) ) \
	X( void, glTexParameteri, ( GLenum, GLenum, GLint ) ) \
	X( void, glTexParameterf, ( GLenum, GLenum, GLfloat ) ) \
	OPT( void, glTexParameterfv, ( GLenum, GLenum, const GLfloat * ) ) \
	OPT( void, glGenerateMipmap, ( GLenum ) ) \
	X( void, glCopyTexSubImage2D, ( GLenum, GLint, GLint, GLint, GLint, GLint, GLsizei, GLsizei ) ) \
	X( void, glGenBuffers, ( GLsizei, GLuint * ) ) \
	X( void, glDeleteBuffers, ( GLsizei, const GLuint * ) ) \
	X( void, glBindBuffer, ( GLenum, GLuint ) ) \
	X( void, glBufferData, ( GLenum, GLsizeiptr, const void *, GLenum ) ) \
	X( void, glBufferSubData, ( GLenum, GLintptr, GLsizeiptr, const void * ) ) \
	X( GLuint, glCreateShader, ( GLenum ) ) \
	X( void, glShaderSource, ( GLuint, GLsizei, const GLchar *const *, const GLint * ) ) \
	X( void, glCompileShader, ( GLuint ) ) \
	X( void, glGetShaderiv, ( GLuint, GLenum, GLint * ) ) \
	X( void, glGetShaderInfoLog, ( GLuint, GLsizei, GLsizei *, GLchar * ) ) \
	X( void, glDeleteShader, ( GLuint ) ) \
	X( GLuint, glCreateProgram, ( void ) ) \
	X( void, glAttachShader, ( GLuint, GLuint ) ) \
	X( void, glBindAttribLocation, ( GLuint, GLuint, const GLchar * ) ) \
	X( void, glLinkProgram, ( GLuint ) ) \
	X( void, glGetProgramiv, ( GLuint, GLenum, GLint * ) ) \
	X( void, glGetProgramInfoLog, ( GLuint, GLsizei, GLsizei *, GLchar * ) ) \
	X( void, glUseProgram, ( GLuint ) ) \
	X( void, glDeleteProgram, ( GLuint ) ) \
	X( GLint, glGetUniformLocation, ( GLuint, const GLchar * ) ) \
	X( void, glUniform1i, ( GLint, GLint ) ) \
	X( void, glUniform1f, ( GLint, GLfloat ) ) \
	X( void, glUniform4fv, ( GLint, GLsizei, const GLfloat * ) ) \
	X( void, glUniformMatrix4fv, ( GLint, GLsizei, GLboolean, const GLfloat * ) ) \
	X( void, glEnableVertexAttribArray, ( GLuint ) ) \
	X( void, glDisableVertexAttribArray, ( GLuint ) ) \
	X( void, glVertexAttribPointer, ( GLuint, GLint, GLenum, GLboolean, GLsizei, const void * ) ) \
	X( void, glVertexAttrib4f, ( GLuint, GLfloat, GLfloat, GLfloat, GLfloat ) ) \
	X( void, glDrawArrays, ( GLenum, GLint, GLsizei ) ) \
	X( void, glDrawElements, ( GLenum, GLsizei, GLenum, const void * ) ) \
	X( void, glGenFramebuffers, ( GLsizei, GLuint * ) ) \
	X( void, glDeleteFramebuffers, ( GLsizei, const GLuint * ) ) \
	X( void, glBindFramebuffer, ( GLenum, GLuint ) ) \
	X( void, glFramebufferTexture2D, ( GLenum, GLenum, GLenum, GLuint, GLint ) ) \
	X( void, glFramebufferRenderbuffer, ( GLenum, GLenum, GLenum, GLuint ) ) \
	X( GLenum, glCheckFramebufferStatus, ( GLenum ) ) \
	X( void, glGenRenderbuffers, ( GLsizei, GLuint * ) ) \
	X( void, glDeleteRenderbuffers, ( GLsizei, const GLuint * ) ) \
	X( void, glBindRenderbuffer, ( GLenum, GLuint ) ) \
	X( void, glRenderbufferStorage, ( GLenum, GLenum, GLsizei, GLsizei ) ) \
	OPT( void, glGenVertexArrays, ( GLsizei, GLuint * ) ) \
	OPT( void, glBindVertexArray, ( GLuint ) )

#define GL_API_DECLARE( ret, name, args ) typedef ret ( GLAPI_CALL *PFN_##name ) args; extern PFN_##name name##_;
GL_API_FUNCS( GL_API_DECLARE, GL_API_DECLARE )
#undef GL_API_DECLARE

// Loads every entry point; returns false (and names the first missing one) if a required one is absent.
bool glapi_Load( void *(*pfnGetProc)( const char *pszName ), const char **ppszMissing );
