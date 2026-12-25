#pragma once

#include <SDL_opengl.h>
#include <SDL_video.h>

#include <cstddef>
#include <cstdint>

namespace sh::pc::gl {

// Minimal zero-dependency OpenGL 3.3 Core loader via SDL_GL_GetProcAddress
using FnCreateShader             = GLuint(APIENTRY*)(GLenum type);
using FnDeleteShader             = void(APIENTRY*)(GLuint shader);
using FnShaderSource             = void(APIENTRY*)(GLuint shader, GLsizei count, const GLchar* const* string, const GLint* length);
using FnCompileShader            = void(APIENTRY*)(GLuint shader);
using FnGetShaderiv              = void(APIENTRY*)(GLuint shader, GLenum pname, GLint* params);
using FnGetShaderInfoLog         = void(APIENTRY*)(GLuint shader, GLsizei bufSize, GLsizei* length, GLchar* infoLog);
using FnCreateProgram            = GLuint(APIENTRY*)();
using FnDeleteProgram            = void(APIENTRY*)(GLuint program);
using FnAttachShader             = void(APIENTRY*)(GLuint program, GLuint shader);
using FnLinkProgram              = void(APIENTRY*)(GLuint program);
using FnGetProgramiv             = void(APIENTRY*)(GLuint program, GLenum pname, GLint* params);
using FnGetProgramInfoLog        = void(APIENTRY*)(GLuint program, GLsizei bufSize, GLsizei* length, GLchar* infoLog);
using FnUseProgram               = void(APIENTRY*)(GLuint program);
using FnGetUniformLocation       = GLint(APIENTRY*)(GLuint program, const GLchar* name);
using FnUniform1i                = void(APIENTRY*)(GLint location, GLint v0);
using FnUniform2f                = void(APIENTRY*)(GLint location, GLfloat v0, GLfloat v1);
using FnUniform4f                = void(APIENTRY*)(GLint location, GLfloat v0, GLfloat v1, GLfloat v2, GLfloat v3);
using FnGenVertexArrays          = void(APIENTRY*)(GLsizei n, GLuint* arrays);
using FnDeleteVertexArrays       = void(APIENTRY*)(GLsizei n, const GLuint* arrays);
using FnBindVertexArray          = void(APIENTRY*)(GLuint array);
using FnGenBuffers               = void(APIENTRY*)(GLsizei n, GLuint* buffers);
using FnDeleteBuffers            = void(APIENTRY*)(GLsizei n, const GLuint* buffers);
using FnBindBuffer               = void(APIENTRY*)(GLenum target, GLuint buffer);
using FnBufferData               = void(APIENTRY*)(GLenum target, ptrdiff_t size, const void* data, GLenum usage);
using FnBufferSubData            = void(APIENTRY*)(GLenum target, ptrdiff_t offset, ptrdiff_t size, const void* data);
using FnEnableVertexAttribArray  = void(APIENTRY*)(GLuint index);
using FnVertexAttribPointer      = void(APIENTRY*)(GLuint index, GLint size, GLenum type, GLboolean normalized, GLsizei stride, const void* pointer);
using FnActiveTexture            = void(APIENTRY*)(GLenum texture);

#ifndef GL_CLAMP_TO_EDGE
#define GL_CLAMP_TO_EDGE 0x812F
#endif
#ifndef GL_ARRAY_BUFFER
#define GL_ARRAY_BUFFER 0x8892
#endif
#ifndef GL_STATIC_DRAW
#define GL_STATIC_DRAW 0x88E4
#endif
#ifndef GL_DYNAMIC_DRAW
#define GL_DYNAMIC_DRAW 0x88E8
#endif
#ifndef GL_FRAGMENT_SHADER
#define GL_FRAGMENT_SHADER 0x8B30
#endif
#ifndef GL_VERTEX_SHADER
#define GL_VERTEX_SHADER 0x8B31
#endif
#ifndef GL_COMPILE_STATUS
#define GL_COMPILE_STATUS 0x8B81
#endif
#ifndef GL_LINK_STATUS
#define GL_LINK_STATUS 0x8B82
#endif
#ifndef GL_TEXTURE0
#define GL_TEXTURE0 0x84C0
#endif

struct Procs {
    FnCreateShader            createShader = nullptr;
    FnDeleteShader            deleteShader = nullptr;
    FnShaderSource            shaderSource = nullptr;
    FnCompileShader           compileShader = nullptr;
    FnGetShaderiv             getShaderiv = nullptr;
    FnGetShaderInfoLog        getShaderInfoLog = nullptr;
    FnCreateProgram           createProgram = nullptr;
    FnDeleteProgram           deleteProgram = nullptr;
    FnAttachShader            attachShader = nullptr;
    FnLinkProgram             linkProgram = nullptr;
    FnGetProgramiv            getProgramiv = nullptr;
    FnGetProgramInfoLog       getProgramInfoLog = nullptr;
    FnUseProgram              useProgram = nullptr;
    FnGetUniformLocation      getUniformLocation = nullptr;
    FnUniform1i               uniform1i = nullptr;
    FnUniform2f               uniform2f = nullptr;
    FnUniform4f               uniform4f = nullptr;
    FnGenVertexArrays         genVertexArrays = nullptr;
    FnDeleteVertexArrays      deleteVertexArrays = nullptr;
    FnBindVertexArray         bindVertexArray = nullptr;
    FnGenBuffers              genBuffers = nullptr;
    FnDeleteBuffers           deleteBuffers = nullptr;
    FnBindBuffer              bindBuffer = nullptr;
    FnBufferData              bufferData = nullptr;
    FnBufferSubData           bufferSubData = nullptr;
    FnEnableVertexAttribArray enableVertexAttribArray = nullptr;
    FnVertexAttribPointer     vertexAttribPointer = nullptr;
    FnActiveTexture           activeTexture = nullptr;

    bool load() {
        auto get = [](const char* name) -> void* {
            return SDL_GL_GetProcAddress(name);
        };
        createShader            = reinterpret_cast<FnCreateShader>(get("glCreateShader"));
        deleteShader            = reinterpret_cast<FnDeleteShader>(get("glDeleteShader"));
        shaderSource            = reinterpret_cast<FnShaderSource>(get("glShaderSource"));
        compileShader           = reinterpret_cast<FnCompileShader>(get("glCompileShader"));
        getShaderiv             = reinterpret_cast<FnGetShaderiv>(get("glGetShaderiv"));
        getShaderInfoLog        = reinterpret_cast<FnGetShaderInfoLog>(get("glGetShaderInfoLog"));
        createProgram           = reinterpret_cast<FnCreateProgram>(get("glCreateProgram"));
        deleteProgram           = reinterpret_cast<FnDeleteProgram>(get("glDeleteProgram"));
        attachShader            = reinterpret_cast<FnAttachShader>(get("glAttachShader"));
        linkProgram             = reinterpret_cast<FnLinkProgram>(get("glLinkProgram"));
        getProgramiv            = reinterpret_cast<FnGetProgramiv>(get("glGetProgramiv"));
        getProgramInfoLog       = reinterpret_cast<FnGetProgramInfoLog>(get("glGetProgramInfoLog"));
        useProgram              = reinterpret_cast<FnUseProgram>(get("glUseProgram"));
        getUniformLocation      = reinterpret_cast<FnGetUniformLocation>(get("glGetUniformLocation"));
        uniform1i               = reinterpret_cast<FnUniform1i>(get("glUniform1i"));
        uniform2f               = reinterpret_cast<FnUniform2f>(get("glUniform2f"));
        uniform4f               = reinterpret_cast<FnUniform4f>(get("glUniform4f"));
        genVertexArrays         = reinterpret_cast<FnGenVertexArrays>(get("glGenVertexArrays"));
        deleteVertexArrays      = reinterpret_cast<FnDeleteVertexArrays>(get("glDeleteVertexArrays"));
        bindVertexArray         = reinterpret_cast<FnBindVertexArray>(get("glBindVertexArray"));
        genBuffers              = reinterpret_cast<FnGenBuffers>(get("glGenBuffers"));
        deleteBuffers           = reinterpret_cast<FnDeleteBuffers>(get("glDeleteBuffers"));
        bindBuffer              = reinterpret_cast<FnBindBuffer>(get("glBindBuffer"));
        bufferData              = reinterpret_cast<FnBufferData>(get("glBufferData"));
        bufferSubData           = reinterpret_cast<FnBufferSubData>(get("glBufferSubData"));
        enableVertexAttribArray = reinterpret_cast<FnEnableVertexAttribArray>(get("glEnableVertexAttribArray"));
        vertexAttribPointer     = reinterpret_cast<FnVertexAttribPointer>(get("glVertexAttribPointer"));
        activeTexture           = reinterpret_cast<FnActiveTexture>(get("glActiveTexture"));

        return createShader && deleteShader && shaderSource && compileShader &&
               getShaderiv && getShaderInfoLog && createProgram && deleteProgram &&
               attachShader && linkProgram && getProgramiv && getProgramInfoLog &&
               useProgram && getUniformLocation && uniform1i && uniform2f && uniform4f &&
               genVertexArrays && deleteVertexArrays && bindVertexArray &&
               genBuffers && deleteBuffers && bindBuffer && bufferData && bufferSubData &&
               enableVertexAttribArray && vertexAttribPointer && activeTexture;
    }
};

} // namespace sh::pc::gl
