// KHR_debug hook: makes the driver name the exact GL call that raises an error.
// Linked into osgVerse_Tidewater; call twInstallGLDebug() with a current context.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <GL/gl.h>
#include <cstdio>

#ifndef GL_DEBUG_OUTPUT
#define GL_DEBUG_OUTPUT 0x92E0
#endif
#ifndef GL_DEBUG_OUTPUT_SYNCHRONOUS
#define GL_DEBUG_OUTPUT_SYNCHRONOUS 0x8242
#endif
#ifndef GL_DEBUG_SOURCE_API
#define GL_DEBUG_SOURCE_API 0x8246
#endif
#ifndef GL_SHADING_LANGUAGE_VERSION
#define GL_SHADING_LANGUAGE_VERSION 0x8B8C
#endif

typedef void (APIENTRY* PFN_glDebugMessageCallback)(void* callback, const void* userParam);
typedef void (APIENTRY* PFN_glEnable_t)(GLenum);
typedef void (APIENTRY* PFN_glDebugMessageControl)(GLenum, GLenum, GLenum, GLsizei, const GLuint*, GLboolean);

static int g_count = 0;
static void APIENTRY twDebugCallback(GLenum source, GLenum type, GLuint id, GLenum severity,
                                     GLsizei length, const char* message, const void* userParam)
{
    (void)source; (void)type; (void)id; (void)length; (void)userParam;
    if (severity == 0x826B /*GL_DEBUG_SEVERITY_NOTIFICATION*/) return;
    if (g_count++ > 40) return;
    std::printf("[GLDEBUG sev=0x%04x] %s\n", severity, message);
    std::fflush(stdout);
}

extern "C" void twInstallGLDebug()
{
#if !defined(VERSE_NO_NATIVE_WINDOW)
    const char* ver = (const char*)glGetString(GL_VERSION);
    const char* sl = (const char*)glGetString(GL_SHADING_LANGUAGE_VERSION);
    const char* ren = (const char*)glGetString(GL_RENDERER);
    std::printf("[GLINFO] version=%s | glsl=%s | renderer=%s\n", ver ? ver : "?", sl ? sl : "?", ren ? ren : "?");
    std::fflush(stdout);
    PFN_glDebugMessageCallback cb = (PFN_glDebugMessageCallback)wglGetProcAddress("glDebugMessageCallback");
    PFN_glDebugMessageCallback cbKhr = (PFN_glDebugMessageCallback)wglGetProcAddress("glDebugMessageCallbackKHR");
    PFN_glDebugMessageControl control =
        (PFN_glDebugMessageControl)wglGetProcAddress("glDebugMessageControl");
    if (!cb) cb = cbKhr;
    if (!cb) { std::printf("[GLDEBUG] glDebugMessageCallback not available\n"); return; }
    if (control) control(GL_DONT_CARE, GL_DONT_CARE, GL_DONT_CARE, 0, 0, GL_TRUE);
    cb((void*)twDebugCallback, 0);
    glEnable(GL_DEBUG_OUTPUT);
    glEnable(GL_DEBUG_OUTPUT_SYNCHRONOUS);
    std::printf("[GLDEBUG] installed\n");
    std::fflush(stdout);
#endif
}
