#include "GpuDriven.h"
#include <osg/Version>
#include <osg/DisplaySettings>
#include <osg/Notify>
#include <fstream>
#include <sstream>

// GLES/WebGL builds have no desktop OpenGL 4.3 compute/SSBO/indirect path
#if defined(OSG_GLES2_AVAILABLE) || defined(OSG_GLES3_AVAILABLE) || \
    defined(VERSE_EMBEDDED_GLES2) || defined(VERSE_EMBEDDED_GLES3)
#  define VERSE_GPU_DRIVEN_SUPPORTED 0
#else
#  define VERSE_GPU_DRIVEN_SUPPORTED 1
#endif

namespace osgVerse
{
namespace GpuDriven
{

#if OSG_VERSION_GREATER_THAN(3, 3, 2)
bool isSupported(osg::GLExtensions* ext)
{
#if OSG_VERSION_GREATER_THAN(3, 5, 9)
    return ext && ext->glCreateShader && ext->glShaderSource && ext->glCompileShader &&
           ext->glGetShaderiv && ext->glGetShaderInfoLog && ext->glDeleteShader &&
           ext->glCreateProgram && ext->glAttachShader && ext->glLinkProgram &&
           ext->glGetProgramiv && ext->glGetProgramInfoLog && ext->glUseProgram &&
           ext->glGetUniformLocation && ext->glUniform1i && ext->glUniform1f &&
           ext->glUniform3fv && ext->glUniform4fv && ext->glUniform1fv &&
           ext->glUniformMatrix4fv && ext->glGenBuffers && ext->glBindBuffer &&
           ext->glBufferData && ext->glBufferSubData && ext->glBindBufferBase &&
           ext->glDispatchCompute && ext->glMemoryBarrier && ext->glMultiDrawElementsIndirect &&
           ext->glGenVertexArrays && ext->glBindVertexArray && ext->glEnableVertexAttribArray &&
           ext->glVertexAttribPointer && ext->glMapBufferRange && ext->glUnmapBuffer &&
           ext->glFenceSync && ext->glClientWaitSync && ext->glDeleteSync;
#else
    // osg::GLExtensions does not expose the GL 4.3 multi-draw indirect entry point before 3.6.0.
    (void)ext;
    OSG_WARN << "[GpuDriven] GPU-driven rendering requires OpenSceneGraph 3.6.0 or later; "
             << "current version is " << OPENSCENEGRAPH_MAJOR_VERSION << "."
             << OPENSCENEGRAPH_MINOR_VERSION << "." << OPENSCENEGRAPH_PATCH_VERSION << std::endl;
    return false;
#endif
}
#endif

void requestContext(const char* version)
{
#if VERSE_GPU_DRIVEN_SUPPORTED
    osg::DisplaySettings* ds = osg::DisplaySettings::instance();
    if (ds != NULL)
    {
        ds->setGLContextVersion(version != NULL ? version : "4.3");
#if !defined(OSG_GL3_AVAILABLE)
        // GL2-only OSG builds still use fixed-function states in their pipelines, so a
        // compatibility profile is required; it still exposes OpenGL 4.3 compute/SSBO
        // on desktop drivers (same approach as the NIS compute upscaler).
        ds->setGLContextProfileMask(0x00000002);
#endif
    }
#else
    (void)version;
#endif
}

std::string joinPath(const std::string& dir, const std::string& name)
{
    if (dir.empty()) return name;
    if (dir[dir.size() - 1] == '/') return dir + name;
    return dir + "/" + name;
}

bool readShaderFile(const std::string& path, std::string& out)
{
    std::ifstream file(path.c_str(), std::ios::in | std::ios::binary);
    if (!file.is_open()) return false;
    std::ostringstream ss; ss << file.rdbuf();
    out = ss.str();
    return !out.empty();
}

#if OSG_VERSION_GREATER_THAN(3, 3, 2)
GLuint compileShader(osg::GLExtensions* ext, GLenum type,
                     const std::string& source, const std::string& name)
{
    GLuint shader = ext->glCreateShader(type);
    if (shader == 0) return 0;
    const GLchar* src = source.c_str();
    ext->glShaderSource(shader, 1, &src, NULL);
    ext->glCompileShader(shader);

    GLint ok = 0; ext->glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
    if (ok == GL_FALSE)
    {
        GLchar log[2048]; GLsizei len = 0;
        ext->glGetShaderInfoLog(shader, 2048, &len, log);
        OSG_WARN << "[GpuDriven] GPU shader compile failed (" << name << "): "
                 << std::string(log, len > 0 ? size_t(len) : 0) << std::endl;
        ext->glDeleteShader(shader);
        return 0;
    }
    return shader;
}

GLuint linkProgram(osg::GLExtensions* ext,
                   const std::vector<std::pair<GLenum, std::string> >& stages,
                   const std::string& name)
{
    GLuint program = ext->glCreateProgram();
    if (program == 0) return 0;
    std::vector<GLuint> shaders;
    for (size_t i = 0; i < stages.size(); ++i)
    {
        GLuint shader = compileShader(ext, stages[i].first, stages[i].second, name);
        if (shader == 0)
        {
            for (size_t j = 0; j < shaders.size(); ++j) ext->glDeleteShader(shaders[j]);
            return 0;
        }
        ext->glAttachShader(program, shader);
        shaders.push_back(shader);
    }

    ext->glLinkProgram(program);
    GLint ok = 0; ext->glGetProgramiv(program, GL_LINK_STATUS, &ok);
    for (size_t j = 0; j < shaders.size(); ++j) ext->glDeleteShader(shaders[j]);
    if (ok == GL_FALSE)
    {
        GLchar log[2048]; GLsizei len = 0;
        ext->glGetProgramInfoLog(program, 2048, &len, log);
        OSG_WARN << "[GpuDriven] GPU program link failed (" << name << "): "
                 << std::string(log, len > 0 ? size_t(len) : 0) << std::endl;
        return 0;
    }
    return program;
}
#endif

} // namespace GpuDriven
} // namespace osgVerse
