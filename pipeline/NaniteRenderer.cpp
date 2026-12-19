#include "NaniteRenderer.h"
#include <osg/io_utils>
#include <osg/Notify>
#include <osg/PolygonMode>
#include <osg/StateSet>
#include <osg/Shader>
#include <osg/Geode>
#include <osg/Drawable>
#include <osg/State>
#include <osg/DisplaySettings>
#include <osg/GLExtensions>
#include <osg/Polytope>
#include <osg/Plane>
#include <osgDB/ReadFile>
#include <pipeline/ShaderLibrary.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

// Windows SDK <GL/gl.h> only declares OpenGL 1.1; keep the GPU path portable
// between compat (<GL/gl.h>), core (GL3 headers) and OpenGL ES builds.
#ifndef GL_ARRAY_BUFFER
#define GL_ARRAY_BUFFER 0x8892
#endif
#ifndef GL_ELEMENT_ARRAY_BUFFER
#define GL_ELEMENT_ARRAY_BUFFER 0x8893
#endif
typedef ptrdiff_t NaniteGLsizeiptr;
#if defined(GL_VERSION_3_2)
typedef GLsync NaniteGLsync;
#else
typedef osg::GLsync NaniteGLsync;
#endif

#ifndef GL_COMPUTE_SHADER
#define GL_COMPUTE_SHADER 0x91B9
#endif
#ifndef GL_SHADER_STORAGE_BUFFER
#define GL_SHADER_STORAGE_BUFFER 0x90D2
#endif
#ifndef GL_DRAW_INDIRECT_BUFFER
#define GL_DRAW_INDIRECT_BUFFER 0x8F3F
#endif
#ifndef GL_STREAM_READ
#define GL_STREAM_READ 0x88E1
#endif
#ifndef GL_SHADER_STORAGE_BARRIER_BIT
#define GL_SHADER_STORAGE_BARRIER_BIT 0x00002000
#endif
#ifndef GL_COMMAND_BARRIER_BIT
#define GL_COMMAND_BARRIER_BIT 0x00000040
#endif
#ifndef GL_SYNC_GPU_COMMANDS_COMPLETE
#define GL_SYNC_GPU_COMMANDS_COMPLETE 0x9117
#endif
#ifndef GL_SYNC_FLUSH_COMMANDS_BIT
#define GL_SYNC_FLUSH_COMMANDS_BIT 0x00000001
#endif
#ifndef GL_ALREADY_SIGNALED
#define GL_ALREADY_SIGNALED 0x911A
#endif
#ifndef GL_TIMEOUT_EXPIRED
#define GL_TIMEOUT_EXPIRED 0x911B
#endif
#ifndef GL_CONDITION_SATISFIED
#define GL_CONDITION_SATISFIED 0x911C
#endif
#ifndef GL_WAIT_FAILED
#define GL_WAIT_FAILED 0x911D
#endif
#ifndef GL_MAP_READ_BIT
#define GL_MAP_READ_BIT 0x0001
#endif

// GLES/WebGL builds have no desktop OpenGL 4.3 compute/SSBO/indirect path
#if defined(OSG_GLES2_AVAILABLE) || defined(OSG_GLES3_AVAILABLE) || \
    defined(VERSE_EMBEDDED_GLES2) || defined(VERSE_EMBEDDED_GLES3)
#  define VERSE_NANITE_GPU_SUPPORTED 0
#else
#  define VERSE_NANITE_GPU_SUPPORTED 1
#endif

namespace osgVerse
{
    static osg::Vec4 hsvToColor(float h, float s = 0.72f, float v = 0.98f)
    {
        h = h - std::floor(h);
        float i = std::floor(h * 6.0f), f = h * 6.0f - i;
        float p = v * (1.0f - s), q = v * (1.0f - s * f), t = v * (1.0f - s * (1.0f - f));
        switch (int(i) % 6)
        {
        case 0: return osg::Vec4(v, t, p, 1.0f);
        case 1: return osg::Vec4(q, v, p, 1.0f);
        case 2: return osg::Vec4(p, v, t, 1.0f);
        case 3: return osg::Vec4(p, q, v, 1.0f);
        case 4: return osg::Vec4(t, p, v, 1.0f);
        default: return osg::Vec4(v, p, q, 1.0f);
        }
    }

    osg::Vec4 naniteClusterColor(unsigned int id)
    {
        unsigned int h = id * 2654435761u;  // golden ratio hash for stable per-cluster colors
        return hsvToColor(float(h & 0xffffu) / 65535.0f);
    }

    osg::Vec4 naniteLevelColor(int depth)
    {
        return hsvToColor(0.618034f * float(depth) + 0.05f);
    }

    struct NaniteGpuLevelData
    {
        std::vector<float> vertices;         //!< interleaved pos3, normal3, uv2, color4
        std::vector<unsigned int> indices;   //!< local indices, offset by command baseVertex
    };

    struct NaniteGpuChunkLevel
    {
        unsigned int firstIndex;
        unsigned int indexCount;
        unsigned int baseVertex;
        unsigned int clusterCount;
    };

    struct GpuData
    {
        GpuData()
            : owner(NULL), stats(NULL), levelCount(0), chunkCount(0), instanceCount(0),
              pixelError(2.0f), fixedLevel(-1), frustumCulling(true), unlit(false),
              gpuStats(true), failed(false), viewportHeight(720.0f)
        { lightDir[0] = 0.2f; lightDir[1] = 0.3f; lightDir[2] = 0.9f; }

        NaniteFallbackRenderer* owner;
        NaniteFallbackRenderer::Stats* stats;
        std::string shaderDir;
        std::string failureReason;
        int levelCount, chunkCount, instanceCount;
        float pixelError;
        int fixedLevel;
        bool frustumCulling, unlit, gpuStats;
        bool failed;
        float lightDir[3];

        std::vector<NaniteGpuLevelData> levels;
        std::vector<NaniteGpuChunkLevel> chunkLevels;   //!< level-major: level * chunkCount + chunk
        std::vector<osg::Vec4f> chunkBounds;            //!< xyz center, w radius
        std::vector<osg::Vec4f> instanceOffsets;        //!< xyz translation
        std::vector<osg::Matrixf> instanceMatrices;
        std::vector<float> levelErrors;

        // Per-frame state filled by NaniteFallbackRenderer::update(); the camera matrices
        // themselves are read from the OSG render state at draw time so rendering always
        // matches the camera currently being rendered (no one-frame lag).
        float viewportHeight;
    };

    static std::string joinNaniteShaderPath(const std::string& dir, const std::string& name)
    {
        if (dir.empty()) return name;
        if (dir[dir.size() - 1] == '/') return dir + name;
        return dir + "/" + name;
    }

    static bool readNaniteShaderFile(const std::string& path, std::string& out)
    {
        std::ifstream file(path.c_str(), std::ios::in | std::ios::binary);
        if (!file.is_open()) return false;
        std::ostringstream ss; ss << file.rdbuf();
        out = ss.str();
        return !out.empty();
    }

    static bool hasNaniteGpuFunctions(osg::GLExtensions* ext)
    {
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
    }

    static GLuint compileNaniteShader(osg::GLExtensions* ext, GLenum type,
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
            OSG_WARN << "[Nanite] GPU shader compile failed (" << name << "): "
                     << std::string(log, len > 0 ? size_t(len) : 0) << std::endl;
            ext->glDeleteShader(shader);
            return 0;
        }
        return shader;
    }

    static GLuint linkNaniteProgram(osg::GLExtensions* ext,
                                    const std::vector<std::pair<GLenum, std::string> >& stages,
                                    const std::string& name)
    {
        GLuint program = ext->glCreateProgram();
        if (program == 0) return 0;
        std::vector<GLuint> shaders;
        for (size_t i = 0; i < stages.size(); ++i)
        {
            GLuint shader = compileNaniteShader(ext, stages[i].first, stages[i].second, name);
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
            OSG_WARN << "[Nanite] GPU program link failed (" << name << "): "
                     << std::string(log, len > 0 ? size_t(len) : 0) << std::endl;
            return 0;
        }
        return program;
    }

    class NaniteGpuDrawable : public osg::Drawable
    {
    public:
        enum { STATS_SLOTS = 3 };

        struct LevelGL
        {
            LevelGL() : vao(0), vbo(0), ibo(0), indexCount(0) {}
            GLuint vao, vbo, ibo;
            unsigned int indexCount;
        };

        // Per-GL-context resources so the same drawable can be rendered by several contexts
        struct ContextResources
        {
            ContextResources()
                : initialized(false), failed(false), computeProg(0), graphicsProg(0),
                  chunkBoundsBuf(0), chunkLevelsBuf(0), instanceOffsetsBuf(0),
                  commandsBuf(0), statsWriteSlot(0), statsCount(0),
                  cViewProjection(-1), cEye(-1), cProjScale(-1), cZnear(-1),
                  cViewportHeight(-1), cPixelError(-1), cFixedLevel(-1), cLevelCount(-1),
                  cChunkCount(-1), cInstanceCount(-1), cFrustumCulling(-1), cLevelErrors(-1),
                  gViewProjection(-1), gViewMatrix(-1), gInstanceMatrix(-1),
                  gLightDir(-1), gShadeMix(-1)
            {
                for (int i = 0; i < STATS_SLOTS; ++i)
                {
                    statsBufs[i] = 0; statsFences[i] = 0; statsPending[i] = false;
                }
            }

            bool initialized, failed;
            GLuint computeProg, graphicsProg;
            GLuint chunkBoundsBuf, chunkLevelsBuf, instanceOffsetsBuf, commandsBuf;
            GLuint statsBufs[STATS_SLOTS];
            NaniteGLsync statsFences[STATS_SLOTS];
            bool statsPending[STATS_SLOTS];
            int statsWriteSlot;
            int statsCount;
            std::vector<LevelGL> levelGL;
            GLint cViewProjection, cEye, cProjScale, cZnear, cViewportHeight;
            GLint cPixelError, cFixedLevel, cLevelCount, cChunkCount;
            GLint cInstanceCount, cFrustumCulling, cLevelErrors;
            GLint gViewProjection, gViewMatrix, gInstanceMatrix;
            GLint gLightDir, gShadeMix;
        };

        NaniteGpuDrawable(GpuData* data) : osg::Drawable(), _data(data)
        {
            setCullingActive(false);
        }

        NaniteGpuDrawable(const NaniteGpuDrawable& copy, const osg::CopyOp& copyop = osg::CopyOp::SHALLOW_COPY)
            : osg::Drawable(copy, copyop), _data(copy._data) {}

        virtual osg::Object* cloneType() const { return new NaniteGpuDrawable(_data); }
        virtual osg::Object* clone(const osg::CopyOp& copyop) const { return new NaniteGpuDrawable(*this, copyop); }
        virtual bool isSameKindAs(const osg::Object* obj) const { return dynamic_cast<const NaniteGpuDrawable*>(obj) != NULL; }
        virtual const char* libraryName() const { return "osgVerse"; }
        virtual const char* className() const { return "NaniteGpuDrawable"; }

        virtual void drawImplementation(osg::RenderInfo& renderInfo) const
        {
            if (!_data || _data->failed) return;
            osg::State& state = *renderInfo.getState();
            unsigned int contextID = state.getContextID();
            ContextResources& res = _contexts[contextID];
            if (!res.initialized)
            {
                res.initialized = true;
                res.failed = !initializeGL(state, res);
                if (res.failed) _data->failed = true;
            }
            if (!res.failed) render(state, res);
        }

        virtual void releaseGLObjects(osg::State* state) const
        {
            if (state != NULL)
            {
                unsigned int contextID = state->getContextID();
                std::map<unsigned int, ContextResources>::iterator itr = _contexts.find(contextID);
                if (itr != _contexts.end())
                {
                    osg::GLExtensions* ext = state->get<osg::GLExtensions>();
                    if (ext != NULL) releaseContext(*ext, itr->second);
                    _contexts.erase(itr);
                }
            }
            osg::Drawable::releaseGLObjects(state);
        }

    protected:
        virtual ~NaniteGpuDrawable() {}

        bool initializeGL(osg::State& state, ContextResources& res) const;
        void render(osg::State& state, ContextResources& res) const;
        void releaseContext(osg::GLExtensions& ext, ContextResources& res) const;
        void publishStats(const ContextResources& res, const std::vector<unsigned int>& gpuStats) const;

        GpuData* _data;
        mutable std::map<unsigned int, ContextResources> _contexts;
    };

    bool NaniteGpuDrawable::initializeGL(osg::State& state, ContextResources& res) const
    {
        osg::GLExtensions* ext = state.get<osg::GLExtensions>();
        if (!hasNaniteGpuFunctions(ext))
        {
            _data->failureReason = "OpenGL 4.3+ not available";
            OSG_WARN << "[Nanite] GPU-driven renderer needs OpenGL 4.3+ (compute shaders, "
                     << "SSBO, multi-draw indirect); falling back to CPU path" << std::endl;
            return false;
        }

        std::string vsSrc, fsSrc, csSrc;
        if (!readNaniteShaderFile(joinNaniteShaderPath(_data->shaderDir, "nanite/gpu.vert.glsl"), vsSrc) ||
            !readNaniteShaderFile(joinNaniteShaderPath(_data->shaderDir, "nanite/gpu.frag.glsl"), fsSrc) ||
            !readNaniteShaderFile(joinNaniteShaderPath(_data->shaderDir, "nanite/gpu_cull.comp.glsl"), csSrc))
        {
            _data->failureReason = "GPU shaders not found";
            OSG_WARN << "[Nanite] Failed to load GPU-driven shaders under " << _data->shaderDir
                     << "nanite/" << std::endl;
            return false;
        }

        std::vector<std::pair<GLenum, std::string> > gfxStages;
        gfxStages.push_back(std::make_pair(GLenum(GL_VERTEX_SHADER), vsSrc));
        gfxStages.push_back(std::make_pair(GLenum(GL_FRAGMENT_SHADER), fsSrc));
        res.graphicsProg = linkNaniteProgram(ext, gfxStages, "nanite gpu graphics");

        std::vector<std::pair<GLenum, std::string> > cullStages;
        cullStages.push_back(std::make_pair(GLenum(GL_COMPUTE_SHADER), csSrc));
        res.computeProg = linkNaniteProgram(ext, cullStages, "nanite gpu cull");
        if (!res.graphicsProg || !res.computeProg)
        {
            _data->failureReason = "GPU shader compile/link failed";
            return false;
        }

        res.cViewProjection = ext->glGetUniformLocation(res.computeProg, "uViewProjection");
        res.cEye = ext->glGetUniformLocation(res.computeProg, "uEye");
        res.cProjScale = ext->glGetUniformLocation(res.computeProg, "uProjScale");
        res.cZnear = ext->glGetUniformLocation(res.computeProg, "uZnear");
        res.cViewportHeight = ext->glGetUniformLocation(res.computeProg, "uViewportHeight");
        res.cPixelError = ext->glGetUniformLocation(res.computeProg, "uPixelError");
        res.cFixedLevel = ext->glGetUniformLocation(res.computeProg, "uFixedLevel");
        res.cLevelCount = ext->glGetUniformLocation(res.computeProg, "uLevelCount");
        res.cChunkCount = ext->glGetUniformLocation(res.computeProg, "uChunkCount");
        res.cInstanceCount = ext->glGetUniformLocation(res.computeProg, "uInstanceCount");
        res.cFrustumCulling = ext->glGetUniformLocation(res.computeProg, "uFrustumCulling");
        res.cLevelErrors = ext->glGetUniformLocation(res.computeProg, "uLevelErrors[0]");
        res.gViewProjection = ext->glGetUniformLocation(res.graphicsProg, "uViewProjection");
        res.gViewMatrix = ext->glGetUniformLocation(res.graphicsProg, "uViewMatrix");
        res.gInstanceMatrix = ext->glGetUniformLocation(res.graphicsProg, "uInstanceMatrix");
        res.gLightDir = ext->glGetUniformLocation(res.graphicsProg, "lightDir");
        res.gShadeMix = ext->glGetUniformLocation(res.graphicsProg, "shadeMix");

        const GLsizei vertexStride = 12 * sizeof(float);
        res.levelGL.resize(size_t(_data->levelCount));
        for (int k = 0; k < _data->levelCount; ++k)
        {
            LevelGL& level = res.levelGL[size_t(k)];
            const NaniteGpuLevelData& host = _data->levels[size_t(k)];
            level.indexCount = unsigned(host.indices.size());
            if (level.indexCount == 0 || host.vertices.empty()) continue;

            ext->glGenVertexArrays(1, &level.vao);
            state.bindVertexArrayObject(level.vao);
            ext->glGenBuffers(1, &level.vbo);
            ext->glBindBuffer(GL_ARRAY_BUFFER, level.vbo);
            ext->glBufferData(GL_ARRAY_BUFFER, NaniteGLsizeiptr(host.vertices.size() * sizeof(float)),
                              host.vertices.data(), GL_STATIC_DRAW);
            ext->glGenBuffers(1, &level.ibo);
            ext->glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, level.ibo);
            ext->glBufferData(GL_ELEMENT_ARRAY_BUFFER,
                              NaniteGLsizeiptr(host.indices.size() * sizeof(unsigned int)),
                              host.indices.data(), GL_STATIC_DRAW);
            ext->glEnableVertexAttribArray(0);
            ext->glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, vertexStride, (const void*)0);
            ext->glEnableVertexAttribArray(1);
            ext->glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, vertexStride,
                                       (const void*)(size_t(3) * sizeof(float)));
            ext->glEnableVertexAttribArray(2);
            ext->glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, vertexStride,
                                       (const void*)(size_t(6) * sizeof(float)));
            ext->glEnableVertexAttribArray(3);
            ext->glVertexAttribPointer(3, 4, GL_FLOAT, GL_FALSE, vertexStride,
                                       (const void*)(size_t(8) * sizeof(float)));
            state.unbindVertexArrayObject();
        }

        ext->glBindBuffer(GL_ARRAY_BUFFER, 0);

        // Chunk bounds (xyz center, w radius)
        if (!_data->chunkBounds.empty())
        {
            ext->glGenBuffers(1, &res.chunkBoundsBuf);
            ext->glBindBuffer(GL_SHADER_STORAGE_BUFFER, res.chunkBoundsBuf);
            ext->glBufferData(GL_SHADER_STORAGE_BUFFER,
                              NaniteGLsizeiptr(_data->chunkBounds.size() * sizeof(osg::Vec4f)),
                              _data->chunkBounds.data(), GL_STATIC_DRAW);
        }
        // Per chunk-level index range and cluster count
        if (!_data->chunkLevels.empty())
        {
            ext->glGenBuffers(1, &res.chunkLevelsBuf);
            ext->glBindBuffer(GL_SHADER_STORAGE_BUFFER, res.chunkLevelsBuf);
            ext->glBufferData(GL_SHADER_STORAGE_BUFFER,
                              NaniteGLsizeiptr(_data->chunkLevels.size() * sizeof(NaniteGpuChunkLevel)),
                              _data->chunkLevels.data(), GL_STATIC_DRAW);
        }
        // Per-instance translation offsets
        if (!_data->instanceOffsets.empty())
        {
            ext->glGenBuffers(1, &res.instanceOffsetsBuf);
            ext->glBindBuffer(GL_SHADER_STORAGE_BUFFER, res.instanceOffsetsBuf);
            ext->glBufferData(GL_SHADER_STORAGE_BUFFER,
                              NaniteGLsizeiptr(_data->instanceOffsets.size() * sizeof(osg::Vec4f)),
                              _data->instanceOffsets.data(), GL_STATIC_DRAW);
        }
        // Draw commands written every frame by the compute shader
        size_t commandCount = size_t(_data->levelCount) * size_t(_data->instanceCount) *
                              size_t(_data->chunkCount);
        ext->glGenBuffers(1, &res.commandsBuf);
        ext->glBindBuffer(GL_SHADER_STORAGE_BUFFER, res.commandsBuf);
        ext->glBufferData(GL_SHADER_STORAGE_BUFFER, NaniteGLsizeiptr(commandCount * 20), NULL, GL_DYNAMIC_DRAW);

        // Stats ring: per-level item/triangle/cluster counts + per-chunk visibility flags.
        // Several slots allow the CPU to read an older slot asynchronously via fences.
        res.statsCount = 3 * _data->levelCount + _data->chunkCount;
        for (int i = 0; i < STATS_SLOTS; ++i)
        {
            ext->glGenBuffers(1, &res.statsBufs[i]);
            ext->glBindBuffer(GL_SHADER_STORAGE_BUFFER, res.statsBufs[i]);
            ext->glBufferData(GL_SHADER_STORAGE_BUFFER,
                              NaniteGLsizeiptr(size_t(std::max(res.statsCount, 1)) * sizeof(unsigned int)),
                              NULL, GL_STREAM_READ);
            res.statsFences[i] = 0;
            res.statsPending[i] = false;
        }
        res.statsWriteSlot = 0;
        ext->glBindBuffer(GL_SHADER_STORAGE_BUFFER, 0);
        return true;
    }

    void NaniteGpuDrawable::releaseContext(osg::GLExtensions& ext, ContextResources& res) const
    {
        for (int i = 0; i < STATS_SLOTS; ++i)
        {
            if (res.statsFences[i] != 0) { ext.glDeleteSync(res.statsFences[i]); res.statsFences[i] = 0; }
            res.statsPending[i] = false;
        }
        for (size_t i = 0; i < res.levelGL.size(); ++i)
        {
            LevelGL& level = res.levelGL[i];
            if (level.vao != 0) { ext.glDeleteVertexArrays(1, &level.vao); level.vao = 0; }
            if (level.vbo != 0) { ext.glDeleteBuffers(1, &level.vbo); level.vbo = 0; }
            if (level.ibo != 0) { ext.glDeleteBuffers(1, &level.ibo); level.ibo = 0; }
        }
        res.levelGL.clear();
        GLuint buffers[7] = { res.chunkBoundsBuf, res.chunkLevelsBuf, res.instanceOffsetsBuf,
                              res.commandsBuf, res.statsBufs[0], res.statsBufs[1], res.statsBufs[2] };
        ext.glDeleteBuffers(7, buffers);
        res.chunkBoundsBuf = res.chunkLevelsBuf = res.instanceOffsetsBuf = 0;
        res.commandsBuf = 0;
        for (int i = 0; i < STATS_SLOTS; ++i) res.statsBufs[i] = 0;
        if (res.computeProg != 0) { ext.glDeleteProgram(res.computeProg); res.computeProg = 0; }
        if (res.graphicsProg != 0) { ext.glDeleteProgram(res.graphicsProg); res.graphicsProg = 0; }
        res.initialized = false;
        res.failed = false;
    }

    void NaniteGpuDrawable::publishStats(const ContextResources& res,
                                         const std::vector<unsigned int>& gpuStats) const
    {
        GpuData& d = *_data;
        const int L = d.levelCount, C = d.chunkCount;
        NaniteFallbackRenderer::Stats stats;
        stats.levelInstances.assign(size_t(L), 0);
        stats.totalChunks = C;
        int firstLevel = -1; bool mixedLevels = false;
        for (int k = 0; k < L; ++k)
        {
            unsigned int count = gpuStats[size_t(k)];
            stats.levelInstances[size_t(k)] = int(count);
            if (count > 0)
            {
                stats.activeLevels++;
                if (firstLevel < 0) firstLevel = k;
                else if (firstLevel != k) mixedLevels = true;
                stats.totalInstances += int(count);
                stats.triangles += gpuStats[size_t(L + k)];
                stats.clusters += gpuStats[size_t(2 * L + k)];
            }
        }
        stats.level = (!mixedLevels && firstLevel >= 0) ? firstLevel : -1;
        int activeChunks = 0;
        for (int c = 0; c < C; ++c)
            if (gpuStats[size_t(3 * L + c)] != 0) activeChunks++;
        stats.activeChunks = activeChunks;
        unsigned int drawCalls = 0;
        for (size_t k = 0; k < res.levelGL.size(); ++k)
            if (res.levelGL[k].vao != 0 && res.levelGL[k].indexCount > 0)
                drawCalls += unsigned(std::max(d.instanceCount, 1));
        stats.drawCalls = drawCalls;
        if (d.stats) *d.stats = stats;
    }

    void NaniteGpuDrawable::render(osg::State& state, ContextResources& res) const
    {
        osg::GLExtensions* ext = state.get<osg::GLExtensions>();
        if (!ext || !res.computeProg || !res.graphicsProg) return;
        GpuData& d = *_data;
        const int L = d.levelCount, C = d.chunkCount, I = d.instanceCount;
        if (L <= 0 || C <= 0 || I <= 0 || res.statsBufs[0] == 0) return;
        const size_t commandCount = size_t(L) * size_t(C) * size_t(I);
        const int writeSlot = res.statsWriteSlot;

        // Asynchronously publish the newest completed stats slot (no synchronous GPU readback)
        if (d.gpuStats)
        {
            for (int offset = STATS_SLOTS - 1; offset >= 1; --offset)
            {
                int slot = (writeSlot - offset + STATS_SLOTS) % STATS_SLOTS;
                if (!res.statsPending[slot] || res.statsFences[slot] == 0) continue;
                GLenum status = ext->glClientWaitSync(res.statsFences[slot], 0, 0);
                if (status == GL_TIMEOUT_EXPIRED) continue;
                if (status != GL_WAIT_FAILED)
                {
                    std::vector<unsigned int> gpuStats(size_t(std::max(res.statsCount, 1)), 0u);
                    ext->glBindBuffer(GL_SHADER_STORAGE_BUFFER, res.statsBufs[slot]);
                    void* ptr = ext->glMapBufferRange(
                        GL_SHADER_STORAGE_BUFFER, 0,
                        NaniteGLsizeiptr(gpuStats.size() * sizeof(unsigned int)), GL_MAP_READ_BIT);
                    if (ptr != NULL)
                    {
                        std::memcpy(gpuStats.data(), ptr, gpuStats.size() * sizeof(unsigned int));
                        ext->glUnmapBuffer(GL_SHADER_STORAGE_BUFFER);
                        publishStats(res, gpuStats);
                    }
                    ext->glBindBuffer(GL_SHADER_STORAGE_BUFFER, 0);
                }
                ext->glDeleteSync(res.statsFences[slot]);
                res.statsFences[slot] = 0;
                res.statsPending[slot] = false;
            }
        }

        // Ensure the slot we are about to overwrite is no longer in flight
        if (res.statsPending[writeSlot])
        {
            if (res.statsFences[writeSlot] != 0)
            {
                ext->glClientWaitSync(res.statsFences[writeSlot], GL_SYNC_FLUSH_COMMANDS_BIT,
                                      1000000000ULL);
                ext->glDeleteSync(res.statsFences[writeSlot]);
                res.statsFences[writeSlot] = 0;
            }
            res.statsPending[writeSlot] = false;
        }

        // Clear stats and bind all storage buffers
        if (d.gpuStats)
        {
            std::vector<unsigned int> zeros(size_t(std::max(res.statsCount, 1)), 0u);
            ext->glBindBuffer(GL_SHADER_STORAGE_BUFFER, res.statsBufs[writeSlot]);
            ext->glBufferSubData(GL_SHADER_STORAGE_BUFFER, 0,
                                 NaniteGLsizeiptr(zeros.size() * sizeof(unsigned int)), zeros.data());
        }
        ext->glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, res.chunkBoundsBuf);
        ext->glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 1, res.chunkLevelsBuf);
        ext->glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 2, res.instanceOffsetsBuf);
        ext->glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 3, res.commandsBuf);
        ext->glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 4, res.statsBufs[writeSlot]);

        // Camera data comes from the active OSG render state so the GPU-driven pass always
        // uses the exact camera being rendered (and works for any camera viewing the node)
        osg::Matrixf viewMf, projMf;
        viewMf.set(state.getModelViewMatrix().ptr());
        projMf.set(state.getProjectionMatrix().ptr());
        osg::Matrixf vpMf = viewMf * projMf;
        osg::Vec3f eye = osg::Matrixf::inverse(viewMf).getTrans();
        float projScale = float(projMf(1, 1));
        float znear = 0.01f;
        float znearDenom = float(projMf(2, 2) - 1.0f);
        if (std::fabs(znearDenom) > 1e-6f) znear = float(projMf(3, 2)) / znearDenom;
        float height = std::max(d.viewportHeight, 1.0f);
        const osg::Viewport* viewport = state.getCurrentViewport();
        if (viewport != NULL) height = float(std::max(int(viewport->height()), 1));

        // Compute pass: per (chunk, instance, level) cull + level selection + commands
        ext->glUseProgram(res.computeProg);
        if (res.cViewProjection >= 0)
            ext->glUniformMatrix4fv(res.cViewProjection, 1, GL_FALSE, vpMf.ptr());
        if (res.cEye >= 0) ext->glUniform3fv(res.cEye, 1, eye.ptr());
        if (res.cProjScale >= 0) ext->glUniform1f(res.cProjScale, projScale);
        if (res.cZnear >= 0) ext->glUniform1f(res.cZnear, znear);
        if (res.cViewportHeight >= 0) ext->glUniform1f(res.cViewportHeight, height);
        if (res.cPixelError >= 0) ext->glUniform1f(res.cPixelError, d.pixelError);
        if (res.cFixedLevel >= 0) ext->glUniform1i(res.cFixedLevel, d.fixedLevel);
        if (res.cLevelCount >= 0) ext->glUniform1i(res.cLevelCount, L);
        if (res.cChunkCount >= 0) ext->glUniform1i(res.cChunkCount, C);
        if (res.cInstanceCount >= 0) ext->glUniform1i(res.cInstanceCount, I);
        if (res.cFrustumCulling >= 0)
            ext->glUniform1i(res.cFrustumCulling, d.frustumCulling ? 1 : 0);
        if (res.cLevelErrors >= 0)
            ext->glUniform1fv(res.cLevelErrors, GLsizei(std::min(int(d.levelErrors.size()), 32)),
                              d.levelErrors.data());

        GLuint groupsX = GLuint((commandCount + 63) / 64);
        ext->glDispatchCompute(groupsX, 1, 1);
        ext->glMemoryBarrier(GL_SHADER_STORAGE_BARRIER_BIT | GL_COMMAND_BARRIER_BIT);

        // Commands move from the SSBO binding to the indirect draw binding
        for (GLuint i = 0; i < 5; ++i) ext->glBindBufferBase(GL_SHADER_STORAGE_BUFFER, i, 0);
        ext->glBindBuffer(GL_DRAW_INDIRECT_BUFFER, res.commandsBuf);

        // Graphics pass: one multi-draw indirect batch per (instance, level)
        ext->glUseProgram(res.graphicsProg);
        if (res.gViewProjection >= 0)
            ext->glUniformMatrix4fv(res.gViewProjection, 1, GL_FALSE, vpMf.ptr());
        if (res.gViewMatrix >= 0)
            ext->glUniformMatrix4fv(res.gViewMatrix, 1, GL_FALSE, viewMf.ptr());
        if (res.gLightDir >= 0) ext->glUniform3fv(res.gLightDir, 1, d.lightDir);
        if (res.gShadeMix >= 0) ext->glUniform1f(res.gShadeMix, d.unlit ? 0.0f : 1.0f);

        for (int k = 0; k < L; ++k)
        {
            const LevelGL& level = res.levelGL[size_t(k)];
            if (level.vao == 0 || level.indexCount == 0) continue;
            state.bindVertexArrayObject(level.vao);
            for (int inst = 0; inst < I; ++inst)
            {
                if (res.gInstanceMatrix >= 0)
                    ext->glUniformMatrix4fv(res.gInstanceMatrix, 1, GL_FALSE,
                                            d.instanceMatrices[size_t(inst)].ptr());
                size_t offset = (size_t(inst) * size_t(L) + size_t(k)) * size_t(C) * 20;
                ext->glMultiDrawElementsIndirect(GL_TRIANGLES, GL_UNSIGNED_INT,
                                                 (const void*)(uintptr_t(offset)), GLsizei(C), 0);
            }
        }
        state.unbindVertexArrayObject();
        ext->glBindBuffer(GL_DRAW_INDIRECT_BUFFER, 0);

        // Queue the fence for this frame's stats; the CPU reads it on a later frame
        if (d.gpuStats)
        {
            res.statsFences[writeSlot] = ext->glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
            res.statsPending[writeSlot] = (res.statsFences[writeSlot] != 0);
        }
        res.statsWriteSlot = (writeSlot + 1) % STATS_SLOTS;

        if (!d.gpuStats && d.stats)
        {
            NaniteFallbackRenderer::Stats stats;
            stats.levelInstances.assign(size_t(L), 0);
            stats.totalChunks = C;
            unsigned int drawCalls = 0;
            for (size_t k = 0; k < res.levelGL.size(); ++k)
                if (res.levelGL[k].vao != 0 && res.levelGL[k].indexCount > 0)
                    drawCalls += unsigned(I);
            stats.drawCalls = drawCalls;
            *d.stats = stats;
        }

        // Restore OSG's cached GL program binding after using raw programs
        ext->glUseProgram(0);
        state.setLastAppliedProgramObject(0);
    }

    NaniteFallbackRenderer::~NaniteFallbackRenderer()
    {
        delete _gpu;
        _gpu = NULL;
    }

    bool NaniteFallbackRenderer::isGpuDriven() const
    {
        return _gpu != NULL && !_gpu->failed;
    }

    void NaniteFallbackRenderer::requestGpuContext(const char* version)
    {
#if VERSE_NANITE_GPU_SUPPORTED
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

    NaniteFallbackRenderer::NaniteFallbackRenderer(
        const std::vector<osg::ref_ptr<NaniteGeometry>>& chunks, const Options& options,
        const std::string& shaderDir)
        : _options(options), _root(new osg::Group), _program(new osg::Program),
          _cpuFallbackBuilt(false), _useInstancing(false), _valid(false), _gpu(NULL)
    {
        initialize(chunks, shaderDir);
    }

    NaniteFallbackRenderer::NaniteFallbackRenderer(NaniteGeometry* geometry, const Options& options,
                                                   const std::string& shaderDir)
        : _options(options), _root(new osg::Group), _program(new osg::Program),
          _cpuFallbackBuilt(false), _useInstancing(false), _valid(false), _gpu(NULL)
    {
        std::vector<osg::ref_ptr<NaniteGeometry>> chunks;
        if (geometry) chunks.push_back(geometry);
        initialize(chunks, shaderDir);
    }

    static bool isSphereOutsidePolytope(const osg::Polytope& polytope,
                                        const osg::Vec3d& center, double radius)
    {
        const osg::Polytope::PlaneList& planes = polytope.getPlaneList();
        for (size_t i = 0; i < planes.size(); ++i)
        {
            const osg::Plane& plane = planes[i];
            osg::Vec3 n = plane.getNormal();
            double dist = double(n.x()) * center.x() + double(n.y()) * center.y() +
                          double(n.z()) * center.z() + double(plane[3]);
            if (dist < -radius) return true;
        }
        return false;
    }

    void NaniteFallbackRenderer::initialize(const std::vector<osg::ref_ptr<NaniteGeometry>>& inputChunks,
                                            const std::string& shaderDir)
    {
        std::vector<osg::ref_ptr<NaniteGeometry>> chunks;
        for (size_t i = 0; i < inputChunks.size(); ++i)
        {
            if (inputChunks[i].valid() && !inputChunks[i]->getClusters().empty())
                chunks.push_back(inputChunks[i]);
        }
        if (chunks.empty())
        {
            OSG_WARN << "[Nanite] Fallback renderer needs at least one built NaniteGeometry" << std::endl;
            return;
        }

        _shaderDir = shaderDir;
        int instanceCount = std::max(1, std::min(_options.instances, MAX_INSTANCES));
        _useInstancing = (instanceCount > 1);

        // All chunks share the same fixed-cut error thresholds so a cut level means the
        // same object-space error budget everywhere, while each chunk culls/cuts independently.
        if (_options.gpuDriven && _options.levels > 32)
        {
            OSG_WARN << "[Nanite] GPU-driven path supports at most 32 fixed cuts, clamping from "
                     << _options.levels << std::endl;
            _options.levels = 32;
        }
        std::vector<const NaniteGeometry*> geoms;
        geoms.reserve(chunks.size());
        for (size_t i = 0; i < chunks.size(); ++i) geoms.push_back(chunks[i].get());
        _levelErrors = NaniteGeometry::makeFixedCutErrors(geoms, _options.levels);
        _levelTriangles.assign(_levelErrors.size(), 0);
        _levelClusters.assign(_levelErrors.size(), 0);

        _chunks.resize(chunks.size());
        for (size_t ci = 0; ci < chunks.size(); ++ci)
        {
            _chunks[ci].dag = chunks[ci];
            _chunks[ci].bounds = chunks[ci]->getBoundingBox();
        }

        // Instances: one copy by default; with --instances N copies are laid out on an XZ grid.
        osg::BoundingBoxd bb;
        bb.init();
        for (size_t i = 0; i < _chunks.size(); ++i) bb.expandBy(_chunks[i].bounds);
        osg::Vec3d bbCenter = bb.center();
        int cols = int(std::ceil(std::sqrt(double(instanceCount))));
        int rows = (instanceCount + cols - 1) / cols;
        double spacing = std::max(std::max(bb.xMax() - bb.xMin(), bb.zMax() - bb.zMin()), 1.0) * 1.15;
        for (int i = 0; i < instanceCount; ++i)
        {
            int col = i % cols, row = i / cols;
            osg::Vec3d offset((col - (cols - 1) * 0.5) * spacing, 0.0,
                              (row - (rows - 1) * 0.5) * spacing);
            _instanceMatrices.push_back(osg::Matrix::translate(
                osg::Vec3(float(offset.x()), float(offset.y()), float(offset.z()))));
            _instanceCenters.push_back(osg::Vec3(float(bbCenter.x() + offset.x()),
                                                  float(bbCenter.y() + offset.y()),
                                                  float(bbCenter.z() + offset.z())));
        }
        _bounds = bb;
        if (instanceCount > 1)
        {
            _bounds.init();
            for (size_t c = 0; c < _chunks.size(); ++c)
                for (size_t i = 0; i < _instanceMatrices.size(); ++i)
                {
                    osg::Vec3d offset = _instanceMatrices[i].getTrans();
                    for (int corner = 0; corner < 8; ++corner)
                        _bounds.expandBy(_chunks[c].bounds.corner(corner) + offset);
                }
        }

#if VERSE_NANITE_GPU_SUPPORTED
        if (_options.gpuDriven)
        {
            GpuData* gpu = new GpuData;
            gpu->owner = this;
            gpu->stats = &_stats;
            gpu->shaderDir = shaderDir;
            gpu->levelCount = int(_levelErrors.size());
            gpu->chunkCount = int(_chunks.size());
            gpu->instanceCount = int(_instanceMatrices.size());
            gpu->pixelError = _options.pixelError;
            gpu->fixedLevel = _options.fixedLevel;
            gpu->frustumCulling = _options.frustumCulling;
            gpu->unlit = _options.unlit;
            gpu->gpuStats = _options.gpuStats;
            for (int i = 0; i < 3; ++i) gpu->lightDir[i] = _options.lightDir[i];
            gpu->levelErrors = _levelErrors;
            gpu->levels.resize(size_t(gpu->levelCount));
            gpu->chunkLevels.resize(size_t(gpu->levelCount) * size_t(gpu->chunkCount));

            gpu->chunkBounds.resize(size_t(gpu->chunkCount));
            for (int ci = 0; ci < gpu->chunkCount; ++ci)
            {
                const osg::BoundingBoxd& cb = _chunks[size_t(ci)].bounds;
                osg::Vec3d center = cb.center();
                gpu->chunkBounds[size_t(ci)] = osg::Vec4f(
                    float(center.x()), float(center.y()), float(center.z()),
                    float(std::max(cb.radius(), 1e-4)));
            }
            gpu->instanceMatrices.resize(size_t(gpu->instanceCount));
            gpu->instanceOffsets.resize(size_t(gpu->instanceCount));
            for (int i = 0; i < gpu->instanceCount; ++i)
            {
                gpu->instanceMatrices[size_t(i)] = osg::Matrixf(_instanceMatrices[size_t(i)]);
                osg::Vec3d t = _instanceMatrices[size_t(i)].getTrans();
                gpu->instanceOffsets[size_t(i)] = osg::Vec4f(float(t.x()), float(t.y()), float(t.z()), 1.0f);
            }

            for (int ci = 0; ci < gpu->chunkCount; ++ci)
            {
                const Chunk& chunk = _chunks[size_t(ci)];
                for (int k = 0; k < gpu->levelCount; ++k)
                {
                    std::vector<unsigned int> cut;
                    chunk.dag->collectCutByError(_levelErrors[size_t(k)], cut);
                    NaniteCutMesh mesh = chunk.dag->buildCutMesh(cut);
                    NaniteGpuLevelData& host = gpu->levels[size_t(k)];
                    unsigned int baseVertex = unsigned(host.vertices.size() / 12);
                    unsigned int firstIndex = unsigned(host.indices.size());
                    for (size_t i = 0; i < mesh.vertices.size(); ++i)
                    {
                        const NaniteVertex& v = mesh.vertices[i];
                        osg::Vec4 color;
                        if (_options.colorMode == COLOR_DEPTH)
                            color = naniteLevelColor(mesh.levels[i]);
                        else if (_options.colorMode == COLOR_WHITE)
                            color = osg::Vec4(1.0f, 1.0f, 1.0f, 1.0f);
                        else
                            color = naniteClusterColor(mesh.clusterIds[i] + unsigned(ci) * 1000003u);
                        host.vertices.push_back(v.px); host.vertices.push_back(v.py);
                        host.vertices.push_back(v.pz); host.vertices.push_back(v.nx);
                        host.vertices.push_back(v.ny); host.vertices.push_back(v.nz);
                        host.vertices.push_back(v.tx); host.vertices.push_back(v.ty);
                        host.vertices.push_back(color.x()); host.vertices.push_back(color.y());
                        host.vertices.push_back(color.z()); host.vertices.push_back(color.w());
                    }
                    host.indices.insert(host.indices.end(), mesh.indices.begin(), mesh.indices.end());

                    NaniteGpuChunkLevel& desc =
                        gpu->chunkLevels[size_t(k) * size_t(gpu->chunkCount) + size_t(ci)];
                    desc.firstIndex = firstIndex;
                    desc.indexCount = unsigned(mesh.indices.size());
                    desc.baseVertex = baseVertex;
                    desc.clusterCount = unsigned(cut.size());
                    _levelTriangles[size_t(k)] += mesh.triangles;
                    _levelClusters[size_t(k)] += unsigned(cut.size());
                }
            }

            if (_options.verbose)
            {
                for (size_t k = 0; k < _levelErrors.size(); ++k)
                {
                    std::printf("[Nanite] fixed cut %zu: error=%.6g chunks=%d clusters=%u triangles=%u\n",
                                k, _levelErrors[k], int(_chunks.size()),
                                _levelClusters[k], _levelTriangles[k]);
                }
                std::printf("[Nanite] GPU-driven renderer built %d chunks x %d levels\n",
                            int(_chunks.size()), int(_levelErrors.size()));
                std::fflush(stdout);
            }

            NaniteGpuDrawable* drawable = new NaniteGpuDrawable(gpu);
            osg::ref_ptr<osg::Geode> geode = new osg::Geode;
            geode->setCullingActive(false);
            geode->addDrawable(drawable);
            osg::StateSet* ss = geode->getOrCreateStateSet();
            ss->setMode(GL_DEPTH_TEST, osg::StateAttribute::ON);
            ss->setMode(GL_CULL_FACE, osg::StateAttribute::OFF);
            ss->setMode(GL_BLEND, osg::StateAttribute::OFF);
            osg::ref_ptr<osg::PolygonMode> poly = new osg::PolygonMode(
                osg::PolygonMode::FRONT_AND_BACK,
                _options.wireframe ? osg::PolygonMode::LINE : osg::PolygonMode::FILL);
            ss->setAttributeAndModes(poly.get(), osg::StateAttribute::ON);
            _root->addChild(geode.get());
            _gpuNode = geode.get();
            _gpu = gpu;
            _valid = true;
            return;
        }
#else
        if (_options.gpuDriven)
        {
            _fallbackReason = "requires desktop OpenGL 4.3+ (GLES/WebGL build)";
            OSG_WARN << "[Nanite] GPU-driven path unavailable: " << _fallbackReason
                     << "; falling back to CPU renderer" << std::endl;
        }
#endif

        if (!loadCpuProgram()) return;
        buildCpuGeometry();
        if (_options.verbose)
        {
            for (size_t k = 0; k < _levelErrors.size(); ++k)
            {
                std::printf("[Nanite] fixed cut %zu: error=%.6g chunks=%d clusters=%u triangles=%u\n",
                            k, _levelErrors[k], int(_chunks.size()),
                            _levelClusters[k], _levelTriangles[k]);
            }
            std::printf("[Nanite] fallback renderer built %d chunks x %d levels\n",
                        int(_chunks.size()), int(_levelErrors.size()));
            std::fflush(stdout);
        }
        _valid = true;
    }

    bool NaniteFallbackRenderer::loadCpuProgram()
    {
        osg::Shader* vs = osgDB::readShaderFile(
            osg::Shader::VERTEX, joinNaniteShaderPath(_shaderDir, "nanite/fallback.vert.glsl"));
        osg::Shader* fs = osgDB::readShaderFile(
            osg::Shader::FRAGMENT, joinNaniteShaderPath(_shaderDir, "nanite/fallback.frag.glsl"));
        if (!vs || !fs)
        {
            OSG_WARN << "[Nanite] Failed to load fallback shaders under " << _shaderDir
                     << "nanite/" << std::endl;
            return false;
        }
        _program = new osg::Program;
        _program->addShader(vs); _program->addShader(fs);
        ShaderLibrary::instance()->updateProgram(*_program, NULL, 0);
        return true;
    }

    void NaniteFallbackRenderer::buildCpuGeometry()
    {
        _levelTriangles.assign(_levelErrors.size(), 0);
        _levelClusters.assign(_levelErrors.size(), 0);
        osg::ref_ptr<osg::PolygonMode> poly = new osg::PolygonMode(
            osg::PolygonMode::FRONT_AND_BACK,
            _options.wireframe ? osg::PolygonMode::LINE : osg::PolygonMode::FILL);

        for (size_t ci = 0; ci < _chunks.size(); ++ci)
        {
            Chunk& chunk = _chunks[ci];
            chunk.levels.clear();
            chunk.levels.resize(_levelErrors.size());

            for (size_t k = 0; k < _levelErrors.size(); ++k)
            {
                std::vector<unsigned int> cut;
                chunk.dag->collectCutByError(_levelErrors[k], cut);
                NaniteCutMesh mesh = chunk.dag->buildCutMesh(cut);

                Level& level = chunk.levels[k];
                level.error = _levelErrors[k];
                level.clusters = unsigned(cut.size());
                level.triangles = mesh.triangles;
                _levelTriangles[k] += mesh.triangles;
                _levelClusters[k] += unsigned(cut.size());

                size_t vertexCount = mesh.vertices.size();
                level.vertices = new osg::Vec3Array(vertexCount);
                level.normals = new osg::Vec3Array(vertexCount);
                level.uvs = new osg::Vec2Array(vertexCount);
                level.colors = new osg::Vec4Array(vertexCount);
                for (size_t i = 0; i < vertexCount; ++i)
                {
                    const NaniteVertex& v = mesh.vertices[i];
                    (*level.vertices)[i] = osg::Vec3(v.px, v.py, v.pz);
                    (*level.normals)[i] = osg::Vec3(v.nx, v.ny, v.nz);
                    (*level.uvs)[i] = osg::Vec2(v.tx, v.ty);
                    if (_options.colorMode == COLOR_DEPTH)
                        (*level.colors)[i] = naniteLevelColor(mesh.levels[i]);
                    else if (_options.colorMode == COLOR_WHITE)
                        (*level.colors)[i] = osg::Vec4(1.0f, 1.0f, 1.0f, 1.0f);
                    else
                        (*level.colors)[i] = naniteClusterColor(
                            mesh.clusterIds[i] + unsigned(ci) * 1000003u);
                }

                level.primitive = new osg::DrawElementsUInt(GL_TRIANGLES);
                level.primitive->resize(mesh.indices.size());
                if (!mesh.indices.empty())
                    std::memcpy(&(*level.primitive)[0], mesh.indices.data(),
                                sizeof(unsigned int) * mesh.indices.size());

                osg::Geometry* geom = new osg::Geometry;
                geom->setUseDisplayList(false);
                geom->setUseVertexBufferObjects(true);
                geom->setCullingActive(false);  // chunks are culled by the renderer; instances can move
                geom->setVertexArray(level.vertices.get());
                geom->setNormalArray(level.normals.get(), osg::Array::BIND_PER_VERTEX);
                geom->setTexCoordArray(0, level.uvs.get());
                geom->setColorArray(level.colors.get(), osg::Array::BIND_PER_VERTEX);
                geom->addPrimitiveSet(level.primitive.get());
                level.geometry = geom;

                level.geode = new osg::Geode;
                level.geode->addDrawable(geom);
                level.geode->setCullingActive(false);
                level.geode->setNodeMask(0);

                osg::StateSet* ss = level.geode->getOrCreateStateSet();
                ss->setAttributeAndModes(_program.get(), osg::StateAttribute::ON);
                ss->setAttributeAndModes(poly.get(), osg::StateAttribute::ON);
                ss->addUniform(new osg::Uniform("lightDir",
                    osg::Vec3(_options.lightDir[0], _options.lightDir[1], _options.lightDir[2])));
                ss->addUniform(new osg::Uniform("shadeMix", _options.unlit ? 0.0f : 1.0f));
                ss->addUniform(new osg::Uniform("useInstancing", _useInstancing ? 1 : 0));

                osg::Uniform* matrices = ss->getOrCreateUniform(
                    "instanceMatrices", osg::Uniform::FLOAT_MAT4, MAX_INSTANCES);
                for (int i = 0; i < MAX_INSTANCES; ++i)
                    matrices->setElement(unsigned(i), osg::Matrix::identity());
                level.matrices = matrices;
                _root->addChild(level.geode.get());
            }
        }
    }

    void NaniteFallbackRenderer::update(const osg::Vec3& eye, float projScale, float znear,
                                        int viewportHeight, const osg::Matrixd* viewProjection)
    {
        if (_gpu != NULL && !_gpu->failed)
        {
            // The GPU path reads camera matrices from the OSG render state at draw time;
            // here we only sync the live render options (level error budget, fixed level, etc.)
            GpuData* gpu = _gpu;
            gpu->pixelError = _options.pixelError;
            gpu->fixedLevel = _options.fixedLevel;
            gpu->frustumCulling = _options.frustumCulling;
            gpu->unlit = _options.unlit;
            gpu->gpuStats = _options.gpuStats;
            for (int i = 0; i < 3; ++i) gpu->lightDir[i] = _options.lightDir[i];
            if (viewportHeight > 0) gpu->viewportHeight = float(viewportHeight);
            _lastEye = eye;
            return;
        }

        // The GPU drawable failed to initialize (e.g. GL < 4.3 or missing shaders): build
        // the CPU fallback geometries lazily so the renderer keeps working automatically.
        if (_gpu != NULL && _gpu->failed && !_cpuFallbackBuilt)
        {
            _cpuFallbackBuilt = true;
            _fallbackReason = _gpu->failureReason.empty() ? "GPU initialization failed"
                                                          : _gpu->failureReason;
            OSG_WARN << "[Nanite] GPU-driven path unavailable (" << _fallbackReason
                     << "), falling back to CPU renderer" << std::endl;
            if (_gpuNode.valid())
            {
                _root->removeChild(_gpuNode.get());
                _gpuNode = NULL;
            }
            for (size_t k = 0; k < _gpu->levels.size(); ++k)
            {
                std::vector<float>().swap(_gpu->levels[k].vertices);
                std::vector<unsigned int>().swap(_gpu->levels[k].indices);
            }
            if (!loadCpuProgram()) return;
            buildCpuGeometry();
        }

        _stats = Stats();
        _stats.levelInstances.assign(_levelErrors.size(), 0);
        if (!_valid || _chunks.empty() || _levelErrors.empty()) return;

        const int levelCount = int(_levelErrors.size());
        const int chunkCount = int(_chunks.size());
        std::vector<std::vector<int>> counts(chunkCount, std::vector<int>(levelCount, 0));
        const float invHalfProj = 1.0f / std::max(projScale * 0.5f, 1e-6f);
        const float height = float(std::max(viewportHeight, 1));

        osg::Polytope frustum;
        bool useFrustum = (_options.frustumCulling && viewProjection != NULL);
        if (useFrustum)
        {
            frustum.setToUnitFrustum();
            frustum.transformProvidingInverse(*viewProjection);
        }

        for (int ci = 0; ci < chunkCount; ++ci)
        {
            const Chunk& chunk = _chunks[ci];
            double chunkRadius = std::max(chunk.bounds.radius(), 1e-4);
            for (size_t i = 0; i < _instanceMatrices.size(); ++i)
            {
                osg::Vec3d offset(_instanceMatrices[i].getTrans());
                osg::Vec3d center = chunk.bounds.center() + offset;
                if (useFrustum && isSphereOutsidePolytope(frustum, center, chunkRadius))
                    continue;

                int selected = 0;
                if (_options.fixedLevel >= 0)
                    selected = std::min(std::max(_options.fixedLevel, 0), levelCount - 1);
                else
                {
                    osg::Vec3d dvec = center - osg::Vec3d(eye);
                    float dist = std::max(float(dvec.length()) - float(chunkRadius), znear);
                    float errorBudget = (_options.pixelError / height) * dist * invHalfProj;
                    for (int k = 1; k < levelCount; ++k)
                    {
                        if (_levelErrors[k] <= errorBudget * (1.0f + 1e-5f)) selected = k;
                        else break;
                    }
                }

                int slot = counts[ci][selected]++;
                if (_useInstancing && slot < MAX_INSTANCES)
                    _chunks[ci].levels[selected].matrices->setElement(unsigned(slot), _instanceMatrices[i]);
                counts[ci][selected] = std::min(counts[ci][selected], MAX_INSTANCES);
            }
        }

        int activeLevels = 0, activeChunks = 0;
        int firstLevel = -1;
        bool mixedLevels = false;
        for (int ci = 0; ci < chunkCount; ++ci)
        {
            bool chunkActive = false;
            for (int k = 0; k < levelCount; ++k)
            {
                Level& level = _chunks[ci].levels[k];
                int count = counts[ci][k];
                level.instanceCount = count;
                bool active = (count > 0);
                level.geode->setNodeMask(active ? 0xffffffffu : 0u);
                if (_useInstancing && active)
                    level.primitive->setNumInstances(count);
                if (active)
                {
                    chunkActive = true;
                    activeLevels++;
                    if (firstLevel < 0) firstLevel = k;
                    else if (firstLevel != k) mixedLevels = true;
                    _stats.triangles += level.triangles * unsigned(count);
                    _stats.clusters += level.clusters * unsigned(count);
                    _stats.totalInstances += count;
                }
                _stats.levelInstances[k] += count;
            }
            if (chunkActive) activeChunks++;
        }
        _stats.activeLevels = activeLevels;
        _stats.activeChunks = activeChunks;
        _stats.totalChunks = chunkCount;
        _stats.drawCalls = unsigned(activeLevels);
        _stats.level = (!mixedLevels && firstLevel >= 0) ? firstLevel : -1;
        _lastEye = eye;
    }
}
