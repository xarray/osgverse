#include "FragmentsGpuDriven.h"
#include <osg/io_utils>
#include "FragmentsInstancing.h"
#include <osg/BoundingBox>
#include <osg/Geode>
#include <osg/Geometry>
#include <osg/GLExtensions>
#include <osg/MatrixTransform>
#include <osg/Notify>
#include <osg/PrimitiveSet>
#include <osg/RenderInfo>
#include <osg/State>
#include <osg/StateSet>
#include <osg/Version>
#include <osg/observer_ptr>
#include <pipeline/Global.h>
#include <pipeline/GpuDriven.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <map>
#include <string>
#include <vector>

// Windows SDK <GL/gl.h> only declares OpenGL 1.1; keep the raw GL path portable
#ifndef GL_ARRAY_BUFFER
#define GL_ARRAY_BUFFER 0x8892
#endif
#ifndef GL_ELEMENT_ARRAY_BUFFER
#define GL_ELEMENT_ARRAY_BUFFER 0x8893
#endif
#ifndef GL_SHADER_STORAGE_BUFFER
#define GL_SHADER_STORAGE_BUFFER 0x90D2
#endif
#ifndef GL_DRAW_INDIRECT_BUFFER
#define GL_DRAW_INDIRECT_BUFFER 0x8F3F
#endif
#ifndef GL_SHADER_STORAGE_BARRIER_BIT
#define GL_SHADER_STORAGE_BARRIER_BIT 0x00002000
#endif
#ifndef GL_COMMAND_BARRIER_BIT
#define GL_COMMAND_BARRIER_BIT 0x00000040
#endif
#ifndef GL_COMPUTE_SHADER
#define GL_COMPUTE_SHADER 0x91B9
#endif

namespace bim_plugin
{
#if OSG_VERSION_GREATER_THAN(3, 3, 2)

namespace
{

typedef ptrdiff_t GpuBufferSize;

struct PrototypeMesh
{
    PrototypeMesh() : radius(0.0f), valid(false) {}
    std::vector<float> vertices;      //!< interleaved position(3), normal(3)
    std::vector<unsigned int> indices;
    osg::Vec3 center;
    float radius;
    bool valid;
};

bool extractPrototypeMesh(const osg::Geometry* geom, PrototypeMesh& out)
{
    if (!geom) return false;
    const osg::Vec3Array* verts = dynamic_cast<const osg::Vec3Array*>(geom->getVertexArray());
    if (!verts || verts->empty()) return false;
    const osg::Vec3Array* norms = dynamic_cast<const osg::Vec3Array*>(geom->getNormalArray());

    std::vector<unsigned int> indices;
    for (unsigned int p = 0; p < geom->getNumPrimitiveSets(); ++p)
    {
        const osg::PrimitiveSet* ps = geom->getPrimitiveSet(p);
        if (!ps || ps->getMode() != GL_TRIANGLES) continue;
        const unsigned int count = ps->getNumIndices();
        for (unsigned int i = 0; i + 2 < count; i += 3)
        {
            const unsigned int a = ps->index(i), b = ps->index(i + 1), c = ps->index(i + 2);
            if (a >= verts->size() || b >= verts->size() || c >= verts->size()) continue;
            indices.push_back(a); indices.push_back(b); indices.push_back(c);
        }
    }
    if (indices.empty()) return false;

    out.vertices.resize(verts->size() * 6);
    osg::BoundingBox bb;
    for (size_t i = 0; i < verts->size(); ++i)
    {
        const osg::Vec3& pos = (*verts)[i];
        bb.expandBy(pos);
        float* dst = &out.vertices[i * 6];
        dst[0] = pos.x(); dst[1] = pos.y(); dst[2] = pos.z();
        if (norms && i < norms->size())
        {
            const osg::Vec3& n = (*norms)[i];
            dst[3] = n.x(); dst[4] = n.y(); dst[5] = n.z();
        }
        else
        {
            dst[3] = 0.0f; dst[4] = 0.0f; dst[5] = 1.0f;
        }
    }
    out.indices.swap(indices);
    out.center = bb.center();
    out.radius = bb.radius();
    out.valid = true;
    return true;
}

// Must match BatchDesc in fragments_gpu_cull.comp.glsl (std430: 32 bytes)
struct GpuBatchDesc
{
    unsigned int firstIndex, indexCount, baseVertex, instanceStart;
    float color[4];
};
static_assert(sizeof(GpuBatchDesc) == 32, "GpuBatchDesc must match the compute shader layout");

class GpuGroupData : public osg::Referenced
{
public:
    GpuGroupData() : doubleSided(false), transparent(false), maxDistance(0.0f),
                     frustumCulling(true), triangles(0) {}

    bool doubleSided, transparent;
    float maxDistance;
    bool frustumCulling;
    std::vector<float> vertices;          //!< merged prototype vertices (pos3, normal3)
    std::vector<unsigned int> indices;    //!< merged prototype indices (local per prototype)
    std::vector<GpuBatchDesc> batches;
    std::vector<float> instances;         //!< 16 floats per source instance:
                                          //!< [0]=t.xyz+batch, [1]=quat, [2]=scale, [3]=sphere
    osg::BoundingBox bounds;
    size_t triangles;
};

struct GpuSharedState : public osg::Referenced
{
    GpuSharedState() : failed(false) {}

    bool failed;
    std::vector<osg::observer_ptr<osg::MatrixTransform>> parts;

    void fallback()
    {
        if (failed) return;
        failed = true;
        size_t restored = 0;
        for (size_t i = 0; i < parts.size(); ++i)
        {
            if (parts[i].valid())
            {
                parts[i]->setNodeMask(0xffffffffu);
                ++restored;
            }
        }
        OSG_WARN << "[ReaderWriterBIM] GPU-driven Fragments layer unavailable at draw time; restored "
                 << restored << " part node(s) to the standard scene" << std::endl;
    }
};

class FragmentsGpuDrawable : public osg::Drawable
{
public:
    struct ContextResources
    {
        ContextResources()
            : initialized(false), failed(false), computeProg(0), graphicsProg(0),
              vao(0), vbo(0), ibo(0), sourceBuf(0), batchBuf(0), visibleBuf(0),
              counterBuf(0), commandBuf(0),
              cViewProjection(-1), cEye(-1), cMaxDistance(-1), cInstanceCount(-1),
              cBatchCount(-1), cFrustumCulling(-1), cPass(-1),
              gModelView(-1), gProjection(-1), gLightDir(-1) {}

        bool initialized, failed;
        GLuint computeProg, graphicsProg;
        GLuint vao, vbo, ibo;
        GLuint sourceBuf, batchBuf, visibleBuf, counterBuf, commandBuf;
        GLint cViewProjection, cEye, cMaxDistance, cInstanceCount, cBatchCount;
        GLint cFrustumCulling, cPass;
        GLint gModelView, gProjection, gLightDir;
    };

    FragmentsGpuDrawable(GpuGroupData* data, GpuSharedState* shared)
        : osg::Drawable(), _data(data), _shared(shared)
    {
        setName("fragment_gpu_batch");
        setCullingActive(false);
    }

    FragmentsGpuDrawable(const FragmentsGpuDrawable& copy,
                         const osg::CopyOp& copyop = osg::CopyOp::SHALLOW_COPY)
        : osg::Drawable(copy, copyop), _data(copy._data), _shared(copy._shared) {}

    virtual osg::Object* cloneType() const { return new FragmentsGpuDrawable(_data.get(), _shared.get()); }
    virtual osg::Object* clone(const osg::CopyOp& copyop) const { return new FragmentsGpuDrawable(*this, copyop); }
    virtual bool isSameKindAs(const osg::Object* obj) const
    { return dynamic_cast<const FragmentsGpuDrawable*>(obj) != NULL; }
    virtual const char* libraryName() const { return "osgVerse"; }
    virtual const char* className() const { return "FragmentsGpuDrawable"; }

    virtual void drawImplementation(osg::RenderInfo& renderInfo) const
    {
        if (!_data.valid() || !_shared.valid() || _shared->failed) return;
        osg::State& state = *renderInfo.getState();
        const unsigned int contextID = state.getContextID();
        ContextResources& res = _contexts[contextID];
        if (!res.initialized)
        {
            res.initialized = true;
            res.failed = !initializeGL(state, res);
            if (res.failed) { _shared->fallback(); return; }
        }
        if (!res.failed) render(state, res);
    }

    virtual void releaseGLObjects(osg::State* state) const
    {
        if (state != NULL)
        {
            const unsigned int contextID = state->getContextID();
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
    virtual ~FragmentsGpuDrawable() {}

    bool initializeGL(osg::State& state, ContextResources& res) const;
    void render(osg::State& state, ContextResources& res) const;
    void releaseContext(osg::GLExtensions& ext, ContextResources& res) const;

    osg::ref_ptr<GpuGroupData> _data;
    osg::ref_ptr<GpuSharedState> _shared;
    mutable std::map<unsigned int, ContextResources> _contexts;
};

static GLuint createBuffer(osg::GLExtensions* ext, GLenum target, const void* data,
                           GpuBufferSize size, GLenum usage)
{
    GLuint buffer = 0;
    ext->glGenBuffers(1, &buffer);
    ext->glBindBuffer(target, buffer);
    ext->glBufferData(target, size, data, usage);
    return buffer;
}

bool FragmentsGpuDrawable::initializeGL(osg::State& state, ContextResources& res) const
{
    osg::GLExtensions* ext = state.get<osg::GLExtensions>();
    if (!osgVerse::GpuDriven::isSupported(ext))
    {
        OSG_WARN << "[ReaderWriterBIM] GPU-driven Fragments layer needs OpenGL 4.3+ (compute shaders, "
                 << "SSBO, multi-draw indirect); falling back to the standard scene" << std::endl;
        return false;
    }

    const std::string dir = osgVerse::GpuDriven::joinPath(SHADER_DIR, "fragments_gpu");
    std::string vsSrc, fsSrc, csSrc;
    if (!osgVerse::GpuDriven::readShaderFile(osgVerse::GpuDriven::joinPath(dir, "fragments_gpu.vert.glsl"), vsSrc) ||
        !osgVerse::GpuDriven::readShaderFile(osgVerse::GpuDriven::joinPath(dir, "fragments_gpu.frag.glsl"), fsSrc) ||
        !osgVerse::GpuDriven::readShaderFile(osgVerse::GpuDriven::joinPath(dir, "fragments_gpu_cull.comp.glsl"), csSrc))
    {
        OSG_WARN << "[ReaderWriterBIM] Failed to load GPU-driven Fragments shaders under " << dir << std::endl;
        return false;
    }

    std::vector<std::pair<GLenum, std::string> > gfxStages;
    gfxStages.push_back(std::make_pair(GLenum(GL_VERTEX_SHADER), vsSrc));
    gfxStages.push_back(std::make_pair(GLenum(GL_FRAGMENT_SHADER), fsSrc));
    res.graphicsProg = osgVerse::GpuDriven::linkProgram(ext, gfxStages, "fragments gpu graphics");

    std::vector<std::pair<GLenum, std::string> > cullStages;
    cullStages.push_back(std::make_pair(GLenum(GL_COMPUTE_SHADER), csSrc));
    res.computeProg = osgVerse::GpuDriven::linkProgram(ext, cullStages, "fragments gpu cull");
    if (!res.graphicsProg || !res.computeProg)
    {
        OSG_WARN << "[ReaderWriterBIM] GPU-driven Fragments shaders need a desktop GL 4.6 context "
                 << "(gl_BaseInstance); falling back to the standard scene" << std::endl;
        releaseContext(*ext, res);
        return false;
    }

    res.cViewProjection = ext->glGetUniformLocation(res.computeProg, "uViewProjection");
    res.cEye = ext->glGetUniformLocation(res.computeProg, "uEye");
    res.cMaxDistance = ext->glGetUniformLocation(res.computeProg, "uMaxDistance");
    res.cInstanceCount = ext->glGetUniformLocation(res.computeProg, "uInstanceCount");
    res.cBatchCount = ext->glGetUniformLocation(res.computeProg, "uBatchCount");
    res.cFrustumCulling = ext->glGetUniformLocation(res.computeProg, "uFrustumCulling");
    res.cPass = ext->glGetUniformLocation(res.computeProg, "uPass");
    res.gModelView = ext->glGetUniformLocation(res.graphicsProg, "uModelView");
    res.gProjection = ext->glGetUniformLocation(res.graphicsProg, "uProjection");
    res.gLightDir = ext->glGetUniformLocation(res.graphicsProg, "uLightDir");

    const GpuGroupData& d = *_data;
    const size_t instanceCount = d.instances.size() / 16;
    const size_t batchCount = d.batches.size();
    if (instanceCount == 0 || batchCount == 0) { releaseContext(*ext, res); return false; }

    // Merged prototype geometry
    const size_t vertexStride = 6 * sizeof(float);
    ext->glGenVertexArrays(1, &res.vao);
#if OSG_VERSION_GREATER_THAN(3, 5, 9)
    state.bindVertexArrayObject(res.vao);
#else
    ext->glBindVertexArray(res.vao);
#endif
    res.vbo = createBuffer(ext, GL_ARRAY_BUFFER, d.vertices.empty() ? NULL : d.vertices.data(),
                           GpuBufferSize(d.vertices.size() * sizeof(float)), GL_STATIC_DRAW);
    res.ibo = createBuffer(ext, GL_ELEMENT_ARRAY_BUFFER, d.indices.empty() ? NULL : d.indices.data(),
                           GpuBufferSize(d.indices.size() * sizeof(unsigned int)), GL_STATIC_DRAW);
    ext->glEnableVertexAttribArray(0);
    ext->glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, GLsizei(vertexStride), (const void*)0);
    ext->glEnableVertexAttribArray(1);
    ext->glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, GLsizei(vertexStride),
                               (const void*)(3 * sizeof(float)));
#if OSG_VERSION_GREATER_THAN(3, 5, 9)
    state.unbindVertexArrayObject();
#else
    ext->glBindVertexArray(0);
#endif

    res.sourceBuf = createBuffer(ext, GL_SHADER_STORAGE_BUFFER, d.instances.data(),
                                 GpuBufferSize(d.instances.size() * sizeof(float)), GL_STATIC_DRAW);
    res.batchBuf = createBuffer(ext, GL_SHADER_STORAGE_BUFFER, d.batches.data(),
                                GpuBufferSize(d.batches.size() * sizeof(GpuBatchDesc)), GL_STATIC_DRAW);
    res.visibleBuf = createBuffer(ext, GL_SHADER_STORAGE_BUFFER, NULL,
                                  GpuBufferSize(instanceCount * 16 * sizeof(float)), GL_DYNAMIC_DRAW);
    std::vector<unsigned int> zeros(batchCount, 0u);
    res.counterBuf = createBuffer(ext, GL_SHADER_STORAGE_BUFFER, zeros.data(),
                                  GpuBufferSize(batchCount * sizeof(unsigned int)), GL_DYNAMIC_DRAW);
    res.commandBuf = createBuffer(ext, GL_SHADER_STORAGE_BUFFER, NULL,
                                  GpuBufferSize(batchCount * 20), GL_DYNAMIC_DRAW);
    ext->glBindBuffer(GL_ARRAY_BUFFER, 0);
    ext->glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
    ext->glBindBuffer(GL_SHADER_STORAGE_BUFFER, 0);
    return true;
}

void FragmentsGpuDrawable::releaseContext(osg::GLExtensions& ext, ContextResources& res) const
{
    GLuint buffers[5] = { res.vbo, res.ibo, res.sourceBuf, res.batchBuf, res.visibleBuf };
    GLuint moreBuffers[2] = { res.counterBuf, res.commandBuf };
    for (int i = 0; i < 5; ++i)
        if (buffers[i] != 0) ext.glDeleteBuffers(1, &buffers[i]);
    for (int i = 0; i < 2; ++i)
        if (moreBuffers[i] != 0) ext.glDeleteBuffers(1, &moreBuffers[i]);
    res.vbo = res.ibo = res.sourceBuf = res.batchBuf = res.visibleBuf = 0;
    res.counterBuf = res.commandBuf = 0;
    if (res.vao != 0) { ext.glDeleteVertexArrays(1, &res.vao); res.vao = 0; }
    if (res.computeProg != 0) { ext.glDeleteProgram(res.computeProg); res.computeProg = 0; }
    if (res.graphicsProg != 0) { ext.glDeleteProgram(res.graphicsProg); res.graphicsProg = 0; }
    res.initialized = false;
    res.failed = false;
}

void FragmentsGpuDrawable::render(osg::State& state, ContextResources& res) const
{
    osg::GLExtensions* ext = state.get<osg::GLExtensions>();
    if (!ext || !res.computeProg || !res.graphicsProg) return;
    const GpuGroupData& d = *_data;
    const int instanceCount = int(d.instances.size() / 16);
    const int batchCount = int(d.batches.size());
    if (instanceCount <= 0 || batchCount <= 0) return;

    ext->glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, res.sourceBuf);
    ext->glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 1, res.batchBuf);
    ext->glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 2, res.visibleBuf);
    ext->glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 3, res.counterBuf);
    ext->glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 4, res.commandBuf);

    osg::Matrixf viewMf, projMf;
    viewMf.set(state.getModelViewMatrix().ptr());
    projMf.set(state.getProjectionMatrix().ptr());
    osg::Matrixf vpMf = viewMf * projMf;
    osg::Vec3f eye = osg::Matrixf::inverse(viewMf).getTrans();
    const float lightDir[3] = { 0.2f, 0.3f, 0.9f };

    // Pass 0: per-instance frustum/distance cull + compaction
    ext->glUseProgram(res.computeProg);
    if (res.cViewProjection >= 0) ext->glUniformMatrix4fv(res.cViewProjection, 1, GL_FALSE, vpMf.ptr());
    if (res.cEye >= 0) ext->glUniform3fv(res.cEye, 1, eye.ptr());
    if (res.cMaxDistance >= 0) ext->glUniform1f(res.cMaxDistance, d.maxDistance);
    if (res.cInstanceCount >= 0) ext->glUniform1i(res.cInstanceCount, instanceCount);
    if (res.cBatchCount >= 0) ext->glUniform1i(res.cBatchCount, batchCount);
    if (res.cFrustumCulling >= 0) ext->glUniform1i(res.cFrustumCulling, d.frustumCulling ? 1 : 0);
    if (res.cPass >= 0) ext->glUniform1i(res.cPass, 0);
    ext->glDispatchCompute(GLuint((instanceCount + 63) / 64), 1, 1);
    ext->glMemoryBarrier(GL_SHADER_STORAGE_BARRIER_BIT);

    // Pass 1: per-batch indirect command + counter reset
    if (res.cPass >= 0) ext->glUniform1i(res.cPass, 1);
    ext->glDispatchCompute(GLuint((batchCount + 63) / 64), 1, 1);
    ext->glMemoryBarrier(GL_SHADER_STORAGE_BARRIER_BIT | GL_COMMAND_BARRIER_BIT);

    ext->glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 1, 0);
    ext->glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 2, 0);
    ext->glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 3, 0);
    ext->glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 4, 0);

    // Graphics: one multi-draw indirect call for all batches of this state group
    ext->glUseProgram(res.graphicsProg);
    if (res.gModelView >= 0) ext->glUniformMatrix4fv(res.gModelView, 1, GL_FALSE, viewMf.ptr());
    if (res.gProjection >= 0) ext->glUniformMatrix4fv(res.gProjection, 1, GL_FALSE, projMf.ptr());
    if (res.gLightDir >= 0) ext->glUniform3fv(res.gLightDir, 1, lightDir);

#if OSG_VERSION_GREATER_THAN(3, 5, 9)
    state.bindVertexArrayObject(res.vao);
#else
    ext->glBindVertexArray(res.vao);
#endif
    ext->glBindBuffer(GL_DRAW_INDIRECT_BUFFER, res.commandBuf);
#if OSG_VERSION_GREATER_THAN(3, 5, 9)
    ext->glMultiDrawElementsIndirect(GL_TRIANGLES, GL_UNSIGNED_INT, (const void*)0, batchCount, 20);
#else
    (void)batchCount;  // multi-draw indirect requires OSG 3.6.0+
#endif
#if OSG_VERSION_GREATER_THAN(3, 5, 9)
    state.unbindVertexArrayObject();
#else
    ext->glBindVertexArray(0);
#endif
    ext->glBindBuffer(GL_DRAW_INDIRECT_BUFFER, 0);
    ext->glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, 0);

    // Restore OSG's cached GL program binding after using raw programs
    ext->glUseProgram(0);
    state.setLastAppliedProgramObject(0);
}

} // namespace

FragmentsGpuDrivenStats buildFragmentsGpuDrivenLayer(osg::Group* root, double maxDistance,
                                                     bool frustumCulling, bool verbose)
{
    FragmentsGpuDrivenStats stats;
    stats.maxDistance = maxDistance;
    if (!root) return stats;

    std::vector<FragmentsBatchItem> items;
    collectFragmentsBatches(root, items, NULL);

    osg::ref_ptr<GpuSharedState> shared = new GpuSharedState;
    std::map<int, osg::ref_ptr<GpuGroupData>> groupsByState;
    std::map<const osg::Geometry*, PrototypeMesh> prototypes;
    std::map<const osg::Geometry*, GpuBatchDesc> layoutsByGroup[4];

    for (size_t i = 0; i < items.size(); ++i)
    {
        FragmentsBatchItem& item = items[i];
        if (!item.geometry || item.worldMatrices.empty())
        {
            stats.skippedParts += item.parts.size();
            continue;
        }

        std::map<const osg::Geometry*, PrototypeMesh>::iterator pit = prototypes.find(item.geometry);
        if (pit == prototypes.end())
        {
            PrototypeMesh mesh;
            extractPrototypeMesh(item.geometry, mesh);
            pit = prototypes.insert(std::make_pair(item.geometry, std::move(mesh))).first;
        }
        if (!pit->second.valid)
        {
            stats.skippedParts += item.parts.size();
            continue;
        }

        const int stateKey = (item.doubleSided ? 1 : 0) | (item.transparent ? 2 : 0);
        osg::ref_ptr<GpuGroupData>& groupPtr = groupsByState[stateKey];
        if (!groupPtr.valid())
        {
            groupPtr = new GpuGroupData;
            groupPtr->doubleSided = item.doubleSided;
            groupPtr->transparent = item.transparent;
            groupPtr->maxDistance = float(maxDistance > 0.0 ? maxDistance : 0.0);
            groupPtr->frustumCulling = frustumCulling;
        }
        GpuGroupData* group = groupPtr.get();

        // Reuse the merged prototype range inside this state group; baseVertex/index range
        // are kept in a batch descriptor (layoutsByGroup uses a never-used color field).
        std::map<const osg::Geometry*, GpuBatchDesc>& layouts = layoutsByGroup[stateKey];
        std::map<const osg::Geometry*, GpuBatchDesc>::iterator lit = layouts.find(item.geometry);
        GpuBatchDesc layout;
        if (lit == layouts.end())
        {
            const PrototypeMesh& mesh = pit->second;
            layout.firstIndex = static_cast<unsigned int>(group->indices.size());
            layout.indexCount = static_cast<unsigned int>(mesh.indices.size());
            layout.baseVertex = static_cast<unsigned int>(group->vertices.size() / 6);
            layout.instanceStart = 0;
            for (int k = 0; k < 4; ++k) layout.color[k] = 0.0f;
            group->vertices.insert(group->vertices.end(), mesh.vertices.begin(), mesh.vertices.end());
            group->indices.insert(group->indices.end(), mesh.indices.begin(), mesh.indices.end());
            lit = layouts.insert(std::make_pair(item.geometry, layout)).first;
            ++stats.prototypes;
        }
        else layout = lit->second;

        GpuBatchDesc desc;
        desc.firstIndex = layout.firstIndex;
        desc.indexCount = layout.indexCount;
        desc.baseVertex = layout.baseVertex;
        desc.instanceStart = static_cast<unsigned int>(group->instances.size() / 16);
        for (int k = 0; k < 4; ++k) desc.color[k] = item.color[k];
        const unsigned int batchId = static_cast<unsigned int>(group->batches.size());
        group->batches.push_back(desc);

        const PrototypeMesh& mesh = pit->second;
        for (size_t m = 0; m < item.worldMatrices.size(); ++m)
        {
            const osg::Matrixd& mat = item.worldMatrices[m];
            osg::Vec3f t, s; osg::Quat q, so;
            mat.decompose(t, q, s, so);
            const double qLen = std::sqrt(q.x() * q.x() + q.y() * q.y() +
                                          q.z() * q.z() + q.w() * q.w());
            if (qLen > 1e-12)
            {
                const double inv = 1.0 / qLen;
                q = osg::Quat(q.x() * inv, q.y() * inv, q.z() * inv, q.w() * inv);
            }
            else q = osg::Quat();

            const osg::Vec3d worldCenter = osg::Vec3d(mesh.center) * mat;
            const double maxScale = std::max(std::fabs(double(s.x())),
                                             std::max(std::fabs(double(s.y())), std::fabs(double(s.z()))));
            const double radius = double(mesh.radius) * maxScale;
            const size_t offset = group->instances.size();
            group->instances.resize(offset + 16);
            float* dst = &group->instances[offset];
            dst[0] = t.x(); dst[1] = t.y(); dst[2] = t.z(); dst[3] = float(batchId);
            dst[4] = float(q.x()); dst[5] = float(q.y()); dst[6] = float(q.z()); dst[7] = float(q.w());
            dst[8] = s.x(); dst[9] = s.y(); dst[10] = s.z(); dst[11] = 0.0f;
            dst[12] = float(worldCenter.x()); dst[13] = float(worldCenter.y());
            dst[14] = float(worldCenter.z()); dst[15] = float(radius);

            group->bounds.expandBy(osg::Vec3(float(worldCenter.x() - radius), float(worldCenter.y() - radius),
                                             float(worldCenter.z() - radius)));
            group->bounds.expandBy(osg::Vec3(float(worldCenter.x() + radius), float(worldCenter.y() + radius),
                                             float(worldCenter.z() + radius)));
            ++stats.instances;
            group->triangles += desc.indexCount / 3;
        }

        for (size_t p = 0; p < item.parts.size(); ++p)
        {
            if (!item.parts[p].valid()) continue;
            item.parts[p]->setNodeMask(0);
            shared->parts.push_back(item.parts[p]);
            ++stats.parts;
        }
    }

    for (std::map<int, osg::ref_ptr<GpuGroupData>>::iterator it = groupsByState.begin();
         it != groupsByState.end(); ++it)
    {
        GpuGroupData* group = it->second.get();
        if (!group || group->batches.empty() || group->instances.empty()) continue;

        FragmentsGpuDrawable* drawable = new FragmentsGpuDrawable(group, shared.get());
        drawable->setInitialBound(group->bounds);
        osg::ref_ptr<osg::Geode> geode = new osg::Geode;
        geode->setName("fragment_gpu_batch");
        geode->setCullingActive(false);
        geode->addDrawable(drawable);
        osg::StateSet* ss = geode->getOrCreateStateSet();
        ss->setMode(GL_DEPTH_TEST, osg::StateAttribute::ON);
        ss->setMode(GL_CULL_FACE, group->doubleSided ? osg::StateAttribute::OFF : osg::StateAttribute::ON);
        ss->setMode(GL_BLEND, group->transparent ? osg::StateAttribute::ON : osg::StateAttribute::OFF);
        if (group->transparent) ss->setRenderingHint(osg::StateSet::TRANSPARENT_BIN);
        root->addChild(geode.get());

        ++stats.groups;
        stats.batches += group->batches.size();
        stats.vertices += group->vertices.size() / 6;
        stats.triangles += group->triangles;
    }

    if (stats.groups == 0)
    {
        shared->fallback();
        return stats;
    }

    stats.valid = true;
    if (verbose)
    {
        OSG_INFO << "[ReaderWriterBIM] Fragments GPU-driven: " << stats.parts << " parts -> "
                 << stats.batches << " batches / " << stats.instances << " instances in "
                 << stats.groups << " draw group(s), " << stats.prototypes << " prototypes, "
                 << stats.vertices << " vertices" << std::endl;
    }
    return stats;
}
#else
FragmentsGpuDrivenStats buildFragmentsGpuDrivenLayer(osg::Group* root, double maxDistance,
                                                     bool frustumCulling, bool verbose)
{
    (void)root; (void)frustumCulling; (void)verbose;
    FragmentsGpuDrivenStats stats;
    stats.maxDistance = maxDistance;
    OSG_WARN << "[ReaderWriterBIM] GPU-driven Fragments layer requires OpenSceneGraph 3.4.0 or "
             << "later; using the standard scene" << std::endl;
    return stats;
}
#endif

} // namespace bim_plugin
