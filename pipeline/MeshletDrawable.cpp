#include <osg/GLExtensions>
#include <osg/Geode>
#include <osg/State>
#include <osg/Material>
#include <osg/Notify>
#include <osg/Version>
#include <meshoptimizer/meshoptimizer.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include "MeshletDrawable.h"

#if defined(OSG_GLES2_AVAILABLE) || defined(OSG_GLES3_AVAILABLE) || \
    defined(VERSE_EMBEDDED_GLES2) || defined(VERSE_EMBEDDED_GLES3) || \
    !OSG_VERSION_GREATER_THAN(3, 3, 2)
#  define VERSE_MESHLET_GPU_SUPPORTED 0
#else
#  define VERSE_MESHLET_GPU_SUPPORTED 1
#endif

#if VERSE_MESHLET_GPU_SUPPORTED
#ifndef GL_MESH_SHADER_NV
#  define GL_MESH_SHADER_NV 0x9559
#endif
#ifndef GL_TASK_SHADER_NV
#  define GL_TASK_SHADER_NV 0x955A
#endif

namespace
{
    typedef void (GL_APIENTRY * DrawMeshTasksNVProc)(GLuint first, GLuint count);
    DrawMeshTasksNVProc s_drawMeshTasksNV = NULL;
    bool s_extensionWarned = false;

    // osg/GLDefines declares GLsizeiptr in namespace osg when the platform gl.h
    // predates GL 1.5, and relies on a global typedef otherwise.
#if defined(GL_VERSION_1_5) || defined(GL_ARB_vertex_buffer_object) || \
    defined(GL_ES_VERSION_2_0) || defined(OPENGLES_1_1_FOUND)
    typedef GLsizeiptr MeshletBufferSize;
#else
    typedef osg::GLsizeiptr MeshletBufferSize;
#endif

    // Shared GLSL declarations for the task, mesh and fragment stages.
    const char* s_commonGLSL =
        "struct MeshletDesc\n"
        "{\n"
        "    vec4 bboxMin;\n"
        "    vec4 bboxMax;\n"
        "    vec4 coneApex;\n"
        "    vec4 coneAxis;\n"
        "    uvec4 offsets;\n"
        "};\n"
        "layout(std140, binding = 0) uniform ViewUBO\n"
        "{\n"
        "    mat4 mv;\n"
        "    mat4 proj;\n"
        "    mat4 normalMat;\n"
        "    vec4 baseColor;\n"
        "    uvec4 params;\n"
        "};\n";

    const char* s_taskGLSL =
        "#version 450 core\n"
        "#extension GL_NV_mesh_shader : require\n"
        "#extension GL_NV_gpu_shader5 : require\n"
        "#extension GL_KHR_shader_subgroup_basic : require\n"
        "#extension GL_KHR_shader_subgroup_ballot : require\n"
        "#define TASK_MESHLETS 32\n"
        "layout(local_size_x = TASK_MESHLETS) in;\n"
        "%s"
        "layout(std430, binding = 0) readonly buffer DescBuffer { MeshletDesc descs[]; };\n"
        "taskNV out Task\n"
        "{\n"
        "    uint baseID;\n"
        "    uint8_t deltaIDs[TASK_MESHLETS];\n"
        "} OUT;\n"
        "bool visibleMeshlet(uint idx)\n"
        "{\n"
        "    MeshletDesc d = descs[idx];\n"
        "    vec3 bmin = d.bboxMin.xyz, bmax = d.bboxMax.xyz;\n"
        "    vec4 clipMin = vec4(1e30), clipMax = vec4(-1e30);\n"
        "    for (int c = 0; c < 8; ++c)\n"
        "    {\n"
        "        vec3 p = vec3((c & 1) != 0 ? bmax.x : bmin.x,\n"
        "                      (c & 2) != 0 ? bmax.y : bmin.y,\n"
        "                      (c & 4) != 0 ? bmax.z : bmin.z);\n"
        "        vec4 clip = proj * (mv * vec4(p, 1.0));\n"
        "        clipMin = min(clipMin, clip);\n"
        "        clipMax = max(clipMax, clip);\n"
        "    }\n"
        "    if (clipMax.w <= 0.0 || clipMin.x > clipMax.w || clipMax.x < -clipMax.w ||\n"
        "        clipMin.y > clipMax.w || clipMax.y < -clipMax.w ||\n"
        "        clipMin.z > clipMax.w || clipMax.z < -clipMax.w) return false;\n"
        "    if ((params.z & 1u) != 0u && d.bboxMin.w > 0.0)\n"
        "    {\n"
        "        vec3 apexEye = (mv * vec4(d.coneApex.xyz, 1.0)).xyz;\n"
        "        vec3 axisEye = mat3(normalMat) * d.coneAxis.xyz;\n"
        "        float lenAxis = length(axisEye), lenApex = length(apexEye);\n"
        "        if (lenAxis > 1e-6 && lenApex > 1e-6 &&\n"
        "            dot(axisEye, -apexEye) < (d.bboxMin.w - 0.1) * lenAxis * lenApex)\n"
        "            return false;\n"
        "    }\n"
        "    return true;\n"
        "}\n"
        "void main()\n"
        "{\n"
        "    uint lane = gl_LocalInvocationID.x;\n"
        "    uint base = gl_WorkGroupID.x * TASK_MESHLETS;\n"
        "    uint idx = base + lane;\n"
        "    bool render = (idx < params.y) ? visibleMeshlet(idx) : false;\n"
        "    uvec4 vote = subgroupBallot(render);\n"
        "    uint tasks = subgroupBallotBitCount(vote);\n"
        "    if (lane == 0u)\n"
        "    {\n"
        "        gl_TaskCountNV = tasks;\n"
        "        OUT.baseID = base;\n"
        "    }\n"
        "    if (render)\n"
        "        OUT.deltaIDs[subgroupBallotExclusiveBitCount(vote)] = uint8_t(lane);\n"
        "}\n";

    const char* s_meshGLSL =
        "#version 450 core\n"
        "#extension GL_NV_mesh_shader : require\n"
        "#extension GL_NV_gpu_shader5 : require\n"
        "%s"
        "#define TASK_MESHLETS 32\n"
        "#define WORKGROUP_SIZE 32\n"
        "layout(local_size_x = WORKGROUP_SIZE) in;\n"
        "layout(max_vertices = MAX_VERTS, max_primitives = MAX_PRIMS) out;\n"
        "layout(triangles) out;\n"
        "layout(std430, binding = 0) readonly buffer DescBuffer { MeshletDesc descs[]; };\n"
        "struct MeshletVertex { vec4 pos; vec4 normal; };\n"
        "layout(std430, binding = 1) readonly buffer VertexBuffer { MeshletVertex vertices[]; };\n"
        "layout(std430, binding = 2) readonly buffer VertexIndexBuffer { uint vertexIndices[]; };\n"
        "layout(std430, binding = 3) readonly buffer PrimIndexBuffer { uint primIndices[]; };\n"
        "#ifdef USE_TASK_STAGE\n"
        "taskNV in Task\n"
        "{\n"
        "    uint baseID;\n"
        "    uint8_t deltaIDs[TASK_MESHLETS];\n"
        "} IN;\n"
        "#endif\n"
        "layout(location = 0) out PerVertex { vec3 eyeNormal; } OUT[];\n"
        "void main()\n"
        "{\n"
        "#ifdef USE_TASK_STAGE\n"
        "    uint meshletIdx = IN.baseID + uint(IN.deltaIDs[gl_WorkGroupID.x]);\n"
        "#else\n"
        "    uint meshletIdx = gl_WorkGroupID.x;\n"
        "#endif\n"
        "    MeshletDesc d = descs[meshletIdx];\n"
        "    uint lane = gl_LocalInvocationID.x;\n"
        "    for (uint v = lane; v < d.offsets.y; v += WORKGROUP_SIZE)\n"
        "    {\n"
        "        uint gv = vertexIndices[d.offsets.x + v];\n"
        "        MeshletVertex vd = vertices[gv];\n"
        "        gl_MeshVerticesNV[v].gl_Position = proj * (mv * vec4(vd.pos.xyz, 1.0));\n"
        "        OUT[v].eyeNormal = normalize(mat3(normalMat) * vd.normal.xyz);\n"
        "    }\n"
        "    for (uint p = lane; p < d.offsets.w; p += WORKGROUP_SIZE)\n"
        "    {\n"
        "        uint base = d.offsets.z + p * 3u;\n"
        "        gl_PrimitiveIndicesNV[p * 3u + 0u] = primIndices[base + 0u];\n"
        "        gl_PrimitiveIndicesNV[p * 3u + 1u] = primIndices[base + 1u];\n"
        "        gl_PrimitiveIndicesNV[p * 3u + 2u] = primIndices[base + 2u];\n"
        "        gl_MeshPrimitivesNV[p].gl_PrimitiveID = int(meshletIdx * MAX_PRIMS + p);\n"
        "    }\n"
        "    if (lane == 0u) gl_PrimitiveCountNV = d.offsets.w;\n"
        "}\n";

    // Writes the same MRT layout as assets/shaders/deferred/std_gbuffer.frag.glsl so the
    // meshlet path feeds directly into the standard deferred lighting and post effects.
    const char* s_fragGLSL =
        "#version 450 core\n"
        "layout(location = 0) in PerVertex { vec3 eyeNormal; } IN;\n"
        "layout(location = 0) out vec4 fragData0;\n"
        "layout(location = 1) out vec4 fragData1;\n"
        "layout(location = 2) out vec4 fragData2;\n"
        "layout(location = 3) out vec4 fragData3;\n"
        "layout(location = 4) out vec4 fragData4;\n"
        "%s"
        "vec2 encodeNormalOctahedral(vec3 n)\n"
        "{\n"
        "    n /= (abs(n.x) + abs(n.y) + abs(n.z));\n"
        "    vec2 e = (n.z >= 0.0) ? n.xy\n"
        "           : (1.0 - abs(n.yx)) * vec2(n.x >= 0.0 ? 1.0 : -1.0, n.y >= 0.0 ? 1.0 : -1.0);\n"
        "    return e;\n"
        "}\n"
        "void main()\n"
        "{\n"
        "    vec3 n = normalize(IN.eyeNormal);\n"
        "    if (!gl_FrontFacing) n = -n;\n"
        "    vec2 octN = encodeNormalOctahedral(n) * 0.5 + 0.5;\n"
        "    fragData0 = vec4(octN, 0.0, 1.0);\n"
        "    fragData1 = vec4(baseColor.rgb, 0.0);\n"
        "    fragData2 = vec4(1.0, 1.0, 1.0, 0.5);\n"
        "    fragData3 = vec4(0.0);\n"
        "    fragData4 = vec4(0.0, 0.0, 0.0, 1.0);\n"
        "}\n";

    std::string formatShader(const char* fmt, const char* common)
    {
        std::string result(fmt);
        size_t pos = result.find("%s");
        if (pos != std::string::npos)
            result.replace(pos, 2, std::string(common) + "\n");
        return result;
    }

    GLuint compileRawShader(osg::GLExtensions* ext, GLenum type,
                            const std::string& source, const char* name)
    {
        GLuint shader = ext->glCreateShader(type);
        const char* src = source.c_str();
        ext->glShaderSource(shader, 1, &src, NULL);
        ext->glCompileShader(shader);
        GLint compiled = 0;
        ext->glGetShaderiv(shader, GL_COMPILE_STATUS, &compiled);
        if (!compiled)
        {
            GLint length = 0;
            ext->glGetShaderiv(shader, GL_INFO_LOG_LENGTH, &length);
            std::vector<char> log((size_t)osg::maximum(length, 1), '\0');
            ext->glGetShaderInfoLog(shader, length, NULL, &log[0]);
            OSG_WARN << "[Meshlet] " << name << " shader failed: " << &log[0] << std::endl;
            ext->glDeleteShader(shader);
            return 0;
        }
        return shader;
    }

    GLuint linkRawProgram(osg::GLExtensions* ext, const std::string& taskSource,
                          const std::string& meshSource, const std::string& fragSource,
                          const char* name)
    {
        GLuint task = taskSource.empty() ? 0 : compileRawShader(ext, GL_TASK_SHADER_NV, taskSource, name);
        GLuint mesh = compileRawShader(ext, GL_MESH_SHADER_NV, meshSource, name);
        GLuint frag = compileRawShader(ext, GL_FRAGMENT_SHADER, fragSource, name);
        if ((!taskSource.empty() && !task) || !mesh || !frag)
        {
            if (task) ext->glDeleteShader(task);
            if (mesh) ext->glDeleteShader(mesh);
            if (frag) ext->glDeleteShader(frag);
            return 0;
        }
        GLuint program = ext->glCreateProgram();
        if (task) ext->glAttachShader(program, task);
        ext->glAttachShader(program, mesh);
        ext->glAttachShader(program, frag);
        ext->glLinkProgram(program);
        ext->glDeleteShader(task);
        ext->glDeleteShader(mesh);
        ext->glDeleteShader(frag);
        GLint linked = 0;
        ext->glGetProgramiv(program, GL_LINK_STATUS, &linked);
        if (!linked)
        {
            GLint length = 0;
            ext->glGetProgramiv(program, GL_INFO_LOG_LENGTH, &length);
            std::vector<char> log((size_t)osg::maximum(length, 1), '\0');
            ext->glGetProgramInfoLog(program, length, NULL, &log[0]);
            OSG_WARN << "[Meshlet] " << name << " program link failed: " << &log[0] << std::endl;
            ext->glDeleteProgram(program);
            return 0;
        }
        return program;
    }

    bool loadDrawMeshTasksNV()
    {
        if (s_drawMeshTasksNV) return true;
        s_drawMeshTasksNV = osg::convertPointerType<DrawMeshTasksNVProc>(
            osg::getGLExtensionFuncPtr("glDrawMeshTasksNV"));
        return s_drawMeshTasksNV != NULL;
    }
}
#endif  // VERSE_MESHLET_GPU_SUPPORTED

namespace osgVerse
{
    bool isMeshletSupported(unsigned int contextID)
    {
#if VERSE_MESHLET_GPU_SUPPORTED
        return osg::isGLExtensionSupported(contextID, "GL_NV_mesh_shader") && loadDrawMeshTasksNV();
#else
        return false;
#endif
    }

    //------------------------------------------------------------------------
    // L0: CPU meshlet construction
    //------------------------------------------------------------------------
    bool buildMeshletsFromGeometry(const osg::Geometry& geometry, MeshletData& out,
                                   unsigned int maxVertices, unsigned int maxPrimitives,
                                   float coneWeight)
    {
        const osg::Array* vertexArray = geometry.getVertexArray();
        const osg::Vec3Array* pos3 = dynamic_cast<const osg::Vec3Array*>(vertexArray);
        const osg::Vec4Array* pos4 = dynamic_cast<const osg::Vec4Array*>(vertexArray);
        if (!pos3 && !pos4) return false;
        size_t vertexCount = pos3 ? pos3->size() : pos4->size();
        if (vertexCount == 0 || vertexCount >= 0xFFFFFFFFu) return false;

        maxVertices = osg::maximum(8u, osg::minimum(256u, maxVertices));
        maxPrimitives = osg::maximum(8u, osg::minimum(256u, maxPrimitives));

        std::vector<float> positions(vertexCount * 3);
        out.vertices.resize(vertexCount);
        for (size_t i = 0; i < vertexCount; ++i)
        {
            const osg::Vec3 p = pos3 ? osg::Vec3((*pos3)[i])
                : osg::Vec3((*pos4)[i].x(), (*pos4)[i].y(), (*pos4)[i].z());
            positions[i * 3 + 0] = p.x();
            positions[i * 3 + 1] = p.y();
            positions[i * 3 + 2] = p.z();
            out.vertices[i].position[0] = p.x();
            out.vertices[i].position[1] = p.y();
            out.vertices[i].position[2] = p.z();
            out.vertices[i].position[3] = 1.0f;
        }

        const osg::Array* normalArray = geometry.getNormalArray();
        const osg::Vec3Array* norm3 = dynamic_cast<const osg::Vec3Array*>(normalArray);
        const osg::Vec4Array* norm4 = dynamic_cast<const osg::Vec4Array*>(normalArray);
        osg::Vec3 overallNormal(0.0f, 0.0f, 1.0f);
        if (norm3 && norm3->getBinding() == osg::Array::BIND_OVERALL && !norm3->empty())
            overallNormal = (*norm3)[0];
        else if (norm4 && norm4->getBinding() == osg::Array::BIND_OVERALL && !norm4->empty())
            overallNormal = osg::Vec3((*norm4)[0].x(), (*norm4)[0].y(), (*norm4)[0].z());

        for (size_t i = 0; i < vertexCount; ++i)
        {
            osg::Vec3 n = overallNormal;
            if (normalArray && normalArray->getBinding() == osg::Array::BIND_PER_VERTEX)
            {
                if (norm3 && i < norm3->size()) n = (*norm3)[i];
                else if (norm4 && i < norm4->size())
                    n = osg::Vec3((*norm4)[i].x(), (*norm4)[i].y(), (*norm4)[i].z());
            }
            n.normalize();
            out.vertices[i].normal[0] = n.x();
            out.vertices[i].normal[1] = n.y();
            out.vertices[i].normal[2] = n.z();
            out.vertices[i].normal[3] = 0.0f;
        }

        out.baseColor.set(0.8f, 0.8f, 0.8f, 1.0f);
        const osg::StateSet* ss = geometry.getStateSet();
        const osg::Material* mat = ss ? dynamic_cast<const osg::Material*>(
            ss->getAttribute(osg::StateAttribute::MATERIAL)) : NULL;
        if (mat) out.baseColor = mat->getDiffuse(osg::Material::FRONT);
        const osg::Array* colorArray = geometry.getColorArray();
        const osg::Vec4Array* color4 = dynamic_cast<const osg::Vec4Array*>(colorArray);
        if (color4 && !color4->empty() &&
            (color4->getBinding() == osg::Array::BIND_OVERALL ||
             color4->getBinding() == osg::Array::BIND_PER_VERTEX))
            out.baseColor = (*color4)[0];

        std::vector<unsigned int> indices;
        for (unsigned int i = 0; i < geometry.getNumPrimitiveSets(); ++i)
        {
            const osg::PrimitiveSet* ps = geometry.getPrimitiveSet(i);
            if (!ps || ps->getMode() != GL_TRIANGLES) continue;
            const osg::DrawElements* de = dynamic_cast<const osg::DrawElements*>(ps);
            if (de)
            {
                for (unsigned int j = 0; j < de->getNumIndices(); ++j)
                    indices.push_back(de->index(j));
            }
            else
            {
                const osg::DrawArrays* da = dynamic_cast<const osg::DrawArrays*>(ps);
                if (!da) continue;
                GLint first = da->getFirst();
                GLsizei count = da->getCount();
                for (GLsizei j = 0; j + 2 < count; j += 3)
                {
                    indices.push_back((unsigned int)(first + j));
                    indices.push_back((unsigned int)(first + j + 1));
                    indices.push_back((unsigned int)(first + j + 2));
                }
            }
        }
        if (indices.size() < 3) return false;

        // Drop out-of-range triangles (some models carry degenerate index data)
        size_t write = 0;
        for (size_t i = 0; i + 2 < indices.size(); i += 3)
        {
            if (indices[i] < vertexCount && indices[i + 1] < vertexCount && indices[i + 2] < vertexCount)
            {
                indices[write++] = indices[i];
                indices[write++] = indices[i + 1];
                indices[write++] = indices[i + 2];
            }
        }
        indices.resize(write);
        if (indices.size() < 3) return false;

        size_t maxMeshlets = meshopt_buildMeshletsBound(indices.size(), maxVertices, maxPrimitives);
        std::vector<meshopt_Meshlet> meshlets(maxMeshlets);
        std::vector<unsigned int> meshletVertices(indices.size());
        std::vector<unsigned char> meshletTriangles(indices.size());
        size_t numMeshlets = meshopt_buildMeshlets(meshlets.data(), meshletVertices.data(),
                              meshletTriangles.data(), indices.data(), indices.size(),
                              positions.data(), vertexCount, 12, maxVertices, maxPrimitives,
                              coneWeight);
        if (numMeshlets == 0) return false;

        out.vertexIndices.clear();
        out.primIndices.clear();
        out.descs.clear();
        out.descs.reserve(numMeshlets);
        out.coneCulling = false;

        for (size_t i = 0; i < numMeshlets; ++i)
        {
            const meshopt_Meshlet& m = meshlets[i];
            const unsigned int* mverts = &meshletVertices[m.vertex_offset];
            const unsigned char* mtris = &meshletTriangles[m.triangle_offset];
            meshopt_Bounds bounds = meshopt_computeMeshletBounds(mverts, mtris,
                                        m.triangle_count, positions.data(), vertexCount, 12);

            MeshletDescGPU desc;
            std::memset(&desc, 0, sizeof(desc));
            for (int a = 0; a < 3; ++a)
            {
                desc.bboxMin[a] = bounds.center[a] - bounds.radius;
                desc.bboxMax[a] = bounds.center[a] + bounds.radius;
                desc.coneApex[a] = bounds.cone_apex[a];
                desc.coneAxis[a] = bounds.cone_axis[a];
            }
            desc.bboxMin[3] = bounds.cone_cutoff;
            desc.offsets[0] = (unsigned int)out.vertexIndices.size();
            desc.offsets[1] = m.vertex_count;
            desc.offsets[2] = (unsigned int)out.primIndices.size();
            desc.offsets[3] = m.triangle_count;

            for (unsigned int v = 0; v < m.vertex_count; ++v)
                out.vertexIndices.push_back(mverts[v]);
            for (unsigned int k = 0; k < m.triangle_count * 3; ++k)
                out.primIndices.push_back((unsigned int)mtris[k]);
            out.descs.push_back(desc);
        }

        osg::Vec3 minP(positions[0], positions[1], positions[2]);
        osg::Vec3 maxP = minP;
        for (size_t i = 1; i < vertexCount; ++i)
        {
            float x = positions[i * 3], y = positions[i * 3 + 1], z = positions[i * 3 + 2];
            minP[0] = osg::minimum(minP[0], x);
            minP[1] = osg::minimum(minP[1], y);
            minP[2] = osg::minimum(minP[2], z);
            maxP[0] = osg::maximum(maxP[0], x);
            maxP[1] = osg::maximum(maxP[1], y);
            maxP[2] = osg::maximum(maxP[2], z);
        }
        out.bounds.set((minP + maxP) * 0.5f, (maxP - minP).length() * 0.5f);
        return true;
    }

    //------------------------------------------------------------------------
    // L1: GL_NV_mesh_shader drawable
    //------------------------------------------------------------------------
    MeshletDrawable::MeshletDrawable()
        : _failed(false)
    {
        _data.coneCulling = false;
        setCullingActive(true);
    }

    MeshletDrawable::MeshletDrawable(const MeshletData& data, const std::string& name)
        : _data(data), _failed(false)
    {
        setName(name);
        setCullingActive(true);
    }

    MeshletDrawable::MeshletDrawable(const MeshletDrawable& copy, const osg::CopyOp& copyop)
        : osg::Drawable(copy, copyop), _data(copy._data), _failed(false)
    {
    }

    MeshletDrawable::~MeshletDrawable()
    {
    }

    osg::BoundingBox MeshletDrawable::computeBoundingBox() const
    {
        if (!_data.bounds.valid()) return osg::BoundingBox();
        const osg::Vec3 c = _data.bounds.center();
        const float r = _data.bounds.radius();
        return osg::BoundingBox(c - osg::Vec3(r, r, r), c + osg::Vec3(r, r, r));
    }

    osg::BoundingSphere MeshletDrawable::computeBoundingSphere() const
    {
        return _data.bounds.valid() ? _data.bounds : osg::BoundingSphere();
    }

    void MeshletDrawable::releaseGLObjects(osg::State* state) const
    {
#if VERSE_MESHLET_GPU_SUPPORTED
        if (state)
        {
            std::map<unsigned int, ContextResources>::iterator itr = _contexts.find(state->getContextID());
            if (itr != _contexts.end())
            {
                ContextResources& res = itr->second;
                osg::GLExtensions* ext = state->get<osg::GLExtensions>();
                if (ext)
                {
                    if (res.program) ext->glDeleteProgram(res.program);
                    if (res.vao) ext->glDeleteVertexArrays(1, &res.vao);
                    if (res.ubo) ext->glDeleteBuffers(1, &res.ubo);
                    if (res.descBuffer) ext->glDeleteBuffers(1, &res.descBuffer);
                    if (res.vertexBuffer) ext->glDeleteBuffers(1, &res.vertexBuffer);
                    if (res.vertexIndexBuffer) ext->glDeleteBuffers(1, &res.vertexIndexBuffer);
                    if (res.primIndexBuffer) ext->glDeleteBuffers(1, &res.primIndexBuffer);
                }
                _contexts.erase(itr);
            }
        }
#endif
        osg::Drawable::releaseGLObjects(state);
    }

    bool MeshletDrawable::initializeGL(osg::State& state, ContextResources& res) const
    {
#if !VERSE_MESHLET_GPU_SUPPORTED
        (void)state; (void)res;
        return false;
#else
        if (!isMeshletSupported(state.getContextID()))
        {
            if (!s_extensionWarned)
            {
                s_extensionWarned = true;
                OSG_WARN << "[Meshlet] GL_NV_mesh_shader is not supported by this GPU/driver; "
                         << "meshlet drawables are skipped (requires NVIDIA Turing+ desktop GL 4.5)"
                         << std::endl;
            }
            return false;
        }
        osg::GLExtensions* ext = state.get<osg::GLExtensions>();
        if (!ext || !ext->glGenBuffers || !ext->glBindBufferBase || !ext->glGenVertexArrays)
            return false;

        unsigned int maxV = 64, maxP = 84;
        for (size_t i = 0; i < _data.descs.size(); ++i)
        {
            maxV = osg::maximum(maxV, _data.descs[i].offsets[1]);
            maxP = osg::maximum(maxP, _data.descs[i].offsets[3]);
        }
        maxV = osg::minimum(256u, maxV);
        maxP = osg::minimum(256u, maxP);

        std::string meshHeader = "#define USE_TASK_STAGE\n"
                                 "#define MAX_VERTS " + std::to_string(maxV) + "\n"
                                 "#define MAX_PRIMS " + std::to_string(maxP) + "\n" +
                                 std::string(s_commonGLSL) + "\n";
        std::string fragSource = formatShader(s_fragGLSL, s_commonGLSL);
        res.program = linkRawProgram(ext, formatShader(s_taskGLSL, s_commonGLSL),
                                     formatShader(s_meshGLSL, meshHeader.c_str()),
                                     fragSource, "meshlet");
        res.hasTaskStage = (res.program != 0);
        if (!res.program)
        {
            // Some drivers reject a task/mesh pair with this payload layout; the mesh-only
            // path still renders meshlets (without early cluster culling).
            OSG_WARN << "[Meshlet] task+mesh program failed; falling back to mesh-only program"
                     << std::endl;
            meshHeader = "#define MAX_VERTS " + std::to_string(maxV) + "\n"
                         "#define MAX_PRIMS " + std::to_string(maxP) + "\n" +
                         std::string(s_commonGLSL) + "\n";
            res.program = linkRawProgram(ext, "",
                                         formatShader(s_meshGLSL, meshHeader.c_str()),
                                         fragSource, "meshlet mesh-only");
        }
        if (!res.program) return false;

        ext->glGenVertexArrays(1, &res.vao);
        ext->glGenBuffers(1, &res.ubo);
        ext->glGenBuffers(1, &res.descBuffer);
        ext->glGenBuffers(1, &res.vertexBuffer);
        ext->glGenBuffers(1, &res.vertexIndexBuffer);
        ext->glGenBuffers(1, &res.primIndexBuffer);

        ext->glBindBuffer(GL_UNIFORM_BUFFER, res.ubo);
        ext->glBufferData(GL_UNIFORM_BUFFER, 224, NULL, GL_DYNAMIC_DRAW);
        ext->glBindBuffer(GL_UNIFORM_BUFFER, 0);

        ext->glBindBuffer(GL_SHADER_STORAGE_BUFFER, res.descBuffer);
        ext->glBufferData(GL_SHADER_STORAGE_BUFFER,
                          (MeshletBufferSize)(_data.descs.size() * sizeof(MeshletDescGPU)),
                          _data.descs.empty() ? NULL : &_data.descs[0], GL_STATIC_DRAW);
        ext->glBindBuffer(GL_SHADER_STORAGE_BUFFER, res.vertexBuffer);
        ext->glBufferData(GL_SHADER_STORAGE_BUFFER,
                          (MeshletBufferSize)(_data.vertices.size() * sizeof(MeshletVertex)),
                          _data.vertices.empty() ? NULL : &_data.vertices[0], GL_STATIC_DRAW);
        ext->glBindBuffer(GL_SHADER_STORAGE_BUFFER, res.vertexIndexBuffer);
        ext->glBufferData(GL_SHADER_STORAGE_BUFFER,
                          (MeshletBufferSize)(_data.vertexIndices.size() * sizeof(unsigned int)),
                          _data.vertexIndices.empty() ? NULL : &_data.vertexIndices[0], GL_STATIC_DRAW);
        ext->glBindBuffer(GL_SHADER_STORAGE_BUFFER, res.primIndexBuffer);
        ext->glBufferData(GL_SHADER_STORAGE_BUFFER,
                          (MeshletBufferSize)(_data.primIndices.size() * sizeof(unsigned int)),
                          _data.primIndices.empty() ? NULL : &_data.primIndices[0], GL_STATIC_DRAW);
        ext->glBindBuffer(GL_SHADER_STORAGE_BUFFER, 0);
        res.initialized = true;
        return true;
#endif
    }

    void MeshletDrawable::render(osg::State& state, ContextResources& res) const
    {
#if !VERSE_MESHLET_GPU_SUPPORTED
        (void)state; (void)res;
        return;
#else
        if (_data.descs.empty()) return;
        osg::GLExtensions* ext = state.get<osg::GLExtensions>();
        if (!ext) return;

        osg::Matrixf mv, proj;
        mv.set(state.getModelViewMatrix().ptr());
        proj.set(state.getProjectionMatrix().ptr());
        osg::Matrixf invMV = osg::Matrixf::inverse(mv);
        osg::Matrixf normalMatrix;
        normalMatrix.transpose(invMV);

        unsigned int uboData[56];  // 224 bytes: 3 mat4 + vec4 + uvec4
        std::memcpy(uboData, mv.ptr(), 64);
        std::memcpy(uboData + 16, proj.ptr(), 64);
        std::memcpy(uboData + 32, normalMatrix.ptr(), 64);
        float baseColor[4] = { _data.baseColor[0], _data.baseColor[1],
                               _data.baseColor[2], _data.baseColor[3] };
        std::memcpy(uboData + 48, baseColor, sizeof(baseColor));
        uboData[52] = 0;
        uboData[53] = (unsigned int)_data.descs.size();
        uboData[54] = _data.coneCulling ? 1u : 0u;
        uboData[55] = 0;

        ext->glBindBuffer(GL_UNIFORM_BUFFER, res.ubo);
        ext->glBufferSubData(GL_UNIFORM_BUFFER, 0, sizeof(uboData), uboData);
        ext->glBindBuffer(GL_UNIFORM_BUFFER, 0);
        ext->glBindBufferBase(GL_UNIFORM_BUFFER, 0, res.ubo);
        ext->glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, res.descBuffer);
        ext->glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 1, res.vertexBuffer);
        ext->glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 2, res.vertexIndexBuffer);
        ext->glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 3, res.primIndexBuffer);

#if OSG_VERSION_GREATER_THAN(3, 5, 9)
        state.bindVertexArrayObject(res.vao);
#else
        ext->glBindVertexArray(res.vao);
#endif
        ext->glUseProgram(res.program);
        unsigned int numMeshlets = (unsigned int)_data.descs.size();
        s_drawMeshTasksNV(0, res.hasTaskStage ? ((numMeshlets + 31u) / 32u) : numMeshlets);

        ext->glUseProgram(0);
        state.setLastAppliedProgramObject(0);
#if OSG_VERSION_GREATER_THAN(3, 5, 9)
        state.unbindVertexArrayObject();
#else
        ext->glBindVertexArray(0);
#endif
        for (int i = 0; i < 4; ++i) ext->glBindBufferBase(GL_SHADER_STORAGE_BUFFER, i, 0);
        ext->glBindBufferBase(GL_UNIFORM_BUFFER, 0, 0);
#endif
    }

    void MeshletDrawable::drawImplementation(osg::RenderInfo& renderInfo) const
    {
#if !VERSE_MESHLET_GPU_SUPPORTED
        (void)renderInfo;
        return;
#else
        if (_failed || _data.descs.empty()) return;
        osg::State& state = *renderInfo.getState();
        unsigned int ctx = state.getContextID();
        ContextResources& res = _contexts[ctx];
        if (!res.initialized)
        {
            res.initialized = true;
            if (!initializeGL(state, res))
            {
                res.initialized = false;
                _failed = true;
                return;
            }
        }
        render(state, res);
#endif
    }

    //------------------------------------------------------------------------
    // In-place scene conversion
    //------------------------------------------------------------------------
    class MeshletConvertVisitor : public osg::NodeVisitor
    {
    public:
        MeshletConvertVisitor(unsigned int maxVertices, unsigned int maxPrimitives, bool coneCulling)
            : osg::NodeVisitor(TRAVERSE_ALL_CHILDREN), _maxVertices(maxVertices),
              _maxPrimitives(maxPrimitives), _coneCulling(coneCulling) {}

        virtual void apply(osg::Geode& geode)
        {
            for (unsigned int i = 0; i < geode.getNumDrawables(); ++i)
            {
                osg::Geometry* geom = geode.getDrawable(i)->asGeometry();
                if (!geom) continue;
                MeshletData data;
                if (!buildMeshletsFromGeometry(*geom, data, _maxVertices, _maxPrimitives,
                                               _coneCulling ? 0.5f : 0.0f))
                {
                    ++_stats.skippedDrawables;
                    continue;
                }
                data.coneCulling = _coneCulling;
                geode.setDrawable(i, new MeshletDrawable(data, geom->getName()));
                ++_stats.convertedDrawables;
                _stats.totalMeshlets += (unsigned int)data.descs.size();
                _stats.totalTriangles += (unsigned int)(data.primIndices.size() / 3);
            }
            traverse(geode);
        }

        MeshletConversionStats _stats;

    protected:
        unsigned int _maxVertices, _maxPrimitives;
        bool _coneCulling;
    };

    MeshletConversionStats convertSceneToMeshlets(osg::Node* root,
                                                  unsigned int maxVertices,
                                                  unsigned int maxPrimitives,
                                                  bool coneCulling)
    {
        MeshletConvertVisitor visitor(maxVertices, maxPrimitives, coneCulling);
        if (root) root->accept(visitor);
        return visitor._stats;
    }
}
