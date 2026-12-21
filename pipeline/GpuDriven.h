#ifndef OSGVERSE_GPU_DRIVEN_HPP
#define OSGVERSE_GPU_DRIVEN_HPP

#include <osg/GL>
#include <osg/GLExtensions>
#include <string>
#include <utility>
#include <vector>

namespace osgVerse
{
    /** Shared helpers for desktop GPU-driven rendering paths (compute culling, SSBO and
        multi-draw indirect). Used by NaniteFallbackRenderer's GPU path and intended for
        other schedulers (for example Fragments instancing batches) that need the same GL
        feature checks, raw shader compilation and GL 4.3 context request. */
    namespace GpuDriven
    {
        /** True when the context exposes the GL 4.3+ entry points required by the
            compute cull + indirect draw path. */
        bool isSupported(osg::GLExtensions* ext);

        /** Request a GL 4.3+ context before the window is created. On desktop GL2-only
            (compatibility profile) builds this requests a compatibility profile mask,
            which still exposes compute shaders and SSBO on modern drivers. No-op on
            GLES/WebGL builds. */
        void requestContext(const char* version = "4.3");

        std::string joinPath(const std::string& dir, const std::string& name);
        bool readShaderFile(const std::string& path, std::string& out);

        /** Compile/link raw GLSL stages; logs the driver info log and returns 0 on failure. */
        GLuint compileShader(osg::GLExtensions* ext, GLenum type,
                             const std::string& source, const std::string& name);
        GLuint linkProgram(osg::GLExtensions* ext,
                           const std::vector<std::pair<GLenum, std::string> >& stages,
                           const std::string& name);
    }
}

#endif
