#include "PipelinePathTracing.h"
#include "Global.h"
#include "Utilities.h"
#include <osg/NodeVisitor>
#include <osg/Geometry>
#include <osgDB/ReadFile>
#include <osgViewer/View>
#include <sstream>
#include <ctime>

#include <split_bvh/split_bvh.h>
#include <split_bvh/bvh_translator.h>

using namespace osgVerse;

/* ------------------------------------------------------------------ */
/* Scene extractor: bakes world-space triangles + material references  */
/* ------------------------------------------------------------------ */

namespace osgVerse
{
    struct PTMaterialParams
    {
        osg::Vec4 albedo;
        osg::Vec3 radiance;   // emission.rgb * intensity, zero for non-lights
        float roughness, metallic;
        PTMaterialParams() : albedo(0.8f, 0.8f, 0.8f, 1.0f), radiance(0.0f, 0.0f, 0.0f),
            roughness(0.8f), metallic(0.0f) {}
    };

    struct PTTriangle
    {
        osg::Vec3 v0, v1, v2;
        osg::Vec3 n0, n1, n2;
        int matIdx;
    };

    class PathTracingSceneExtractor : public osg::NodeVisitor
    {
    public:
        PathTracingSceneExtractor(std::vector<PTTriangle>& tris,
                                  std::map<const osg::StateAttribute*, int>& matMap,
                                  std::vector<PTMaterialParams>& mats)
            : osg::NodeVisitor(osg::NodeVisitor::TRAVERSE_ALL_CHILDREN),
              _tris(tris), _matMap(matMap), _mats(mats)
        {
            setNodeMaskOverride(~0u);
            _matrixStack.push_back(osg::Matrix::identity());
            // Slot 0 is always the default gray material, used by drawables without
            // any PathTracingMaterial / osg::Material
            mats.push_back(PTMaterialParams());
            matMap[NULL] = 0;
        }

        void apply(osg::Node& node) override
        { pushStateSet(&node); traverse(node); popStateSet(&node); }

        void apply(osg::Transform& transform) override
        {
            pushStateSet(&transform);
            osg::Matrix m = _matrixStack.back();
            transform.computeLocalToWorldMatrix(m, this);
            _matrixStack.push_back(m);
            traverse(transform);
            _matrixStack.pop_back();
            popStateSet(&transform);
        }

#if OSG_VERSION_GREATER_THAN(3, 3, 99)
        void apply(osg::Drawable& drawable) override
        { processDrawable(drawable); traverse(drawable); }
#else
        void apply(osg::Geode& geode) override
        {
            pushStateSet(&geode);
            for (unsigned int i = 0; i < geode.getNumDrawables(); ++i)
                processDrawable(*geode.getDrawable(i));
            popStateSet(&geode);
            traverse(geode);
        }
#endif

    protected:
        void pushStateSet(osg::Node* n)
        { if (n->getStateSet()) _stateSets.push_back(n->getStateSet()); }
        void popStateSet(osg::Node* n)
        { if (n->getStateSet()) _stateSets.pop_back(); }

        const osg::StateAttribute* findMaterialAttribute(osg::Node& node)
        {
            osg::StateSet* own = node.getStateSet();
            if (own)
            {
                const osg::StateAttribute* a =
                    own->getAttribute(osg::StateAttribute::MATERIAL);
                if (a) return a;
            }
            for (int i = (int)_stateSets.size() - 1; i >= 0; --i)
            {
                const osg::StateAttribute* a =
                    _stateSets[i]->getAttribute(osg::StateAttribute::MATERIAL);
                if (a) return a;
            }
            return NULL;
        }

        int getMaterialIndex(const osg::StateAttribute* attr)
        {
            std::map<const osg::StateAttribute*, int>::iterator it = _matMap.find(attr);
            if (it != _matMap.end()) return it->second;
            PTMaterialParams p;
            const PathTracingMaterial* ptm = dynamic_cast<const PathTracingMaterial*>(attr);
            const osg::Material* m = dynamic_cast<const osg::Material*>(attr);
            if (ptm)
            {
                p.albedo = ptm->getAlbedo();
                const osg::Vec4& e = ptm->getEmission();
                p.radiance = osg::Vec3(e.x(), e.y(), e.z()) * e.w();
                p.roughness = osg::clampBetween(ptm->getRoughness(), 0.05f, 1.0f);
                p.metallic = ptm->getMetallic();
            }
            else if (m)
            {
                osg::Vec4 diffuse = m->getDiffuse(osg::Material::FRONT);
                osg::Vec4 emission = m->getEmission(osg::Material::FRONT);
                p.albedo = osg::Vec4(diffuse.x(), diffuse.y(), diffuse.z(), 1.0f);
                p.roughness = osg::clampBetween(1.0f - m->getShininess(osg::Material::FRONT), 0.05f, 1.0f);
                p.radiance = osg::Vec3(emission.x(), emission.y(), emission.z());
            }
            int idx = (int)_mats.size();
            _mats.push_back(p); _matMap[attr] = idx;
            return idx;
        }

        void addTriangle(const osg::Vec3& v0, const osg::Vec3& v1, const osg::Vec3& v2,
                         const osg::Vec3& n0, const osg::Vec3& n1, const osg::Vec3& n2, int matIdx)
        {
            PTTriangle t; t.v0 = v0; t.v1 = v1; t.v2 = v2;
            t.n0 = n0; t.n1 = n1; t.n2 = n2; t.matIdx = matIdx;
            _tris.push_back(t);
        }

        void processDrawable(osg::Drawable& drawable)
        {
            osg::Geometry* geom = drawable.asGeometry();
            if (!geom) return;
            const osg::Vec3Array* verts =
                dynamic_cast<const osg::Vec3Array*>(geom->getVertexArray());
            if (!verts || verts->empty()) return;
            const osg::Vec3Array* normals =
                dynamic_cast<const osg::Vec3Array*>(geom->getNormalArray());
            bool hasNormals = normals && normals->size() == verts->size();

            pushStateSet(&drawable);
            const osg::StateAttribute* attr = findMaterialAttribute(drawable);
            int matIdx = attr ? getMaterialIndex(attr) : 0;  // 0 = default gray material
            popStateSet(&drawable);

            const osg::Matrix& m = _matrixStack.back();
            bool identity = m.isIdentity();

            osg::ref_ptr<osg::Vec3Array> worldVerts = new osg::Vec3Array(verts->size());
            osg::ref_ptr<osg::Vec3Array> worldNorms = new osg::Vec3Array(verts->size());
            if (hasNormals)
            {
                osg::Matrix nm = m; nm.setTrans(0.0, 0.0, 0.0);  // rotation/scale only
                for (size_t i = 0; i < verts->size(); ++i)
                {
                    (*worldVerts)[i] = identity ? (*verts)[i] : (*verts)[i] * m;
                    (*worldNorms)[i] = osg::Matrix::transform3x3(osg::Vec3d((*normals)[i]), nm);
                }
            }
            else
            {
                for (size_t i = 0; i < verts->size(); ++i)
                    (*worldVerts)[i] = identity ? (*verts)[i] : (*verts)[i] * m;
            }

            const osg::Geometry::PrimitiveSetList& pss = geom->getPrimitiveSetList();
            for (size_t i = 0; i < pss.size(); ++i)
            {
                const osg::PrimitiveSet* ps = pss[i].get();
                GLenum mode = ps->getMode();
                if (mode == GL_TRIANGLES || mode == GL_TRIANGLE_STRIP || mode == GL_TRIANGLE_FAN ||
                    mode == GL_QUADS || mode == GL_QUAD_STRIP || mode == GL_POLYGON)
                {
                    unsigned int n = ps->getNumIndices();
                    for (unsigned int k = 0; k < n;)
                    {
                        unsigned int i0 = ps->index(k), i1, i2;
                        unsigned int step = 0;
                        if (mode == GL_TRIANGLES) { i1 = ps->index(k + 1); i2 = ps->index(k + 2); step = 3; }
                        else if (mode == GL_TRIANGLE_STRIP)
                        {
                            // alternate the winding of every second triangle
                            if (k % 2 == 0) { i1 = ps->index(k + 2); i2 = ps->index(k + 1); }
                            else { i1 = ps->index(k + 1); i2 = ps->index(k + 2); }
                            step = 1;
                        }
                        else if (mode == GL_TRIANGLE_FAN || mode == GL_POLYGON)
                        { i1 = ps->index(k + 1); i2 = ps->index(k + 2); step = 1; }
                        else if (mode == GL_QUADS)
                        {
                            i0 = ps->index(k); i1 = ps->index(k + 1);
                            i2 = ps->index(k + 2);
                            unsigned int i3 = ps->index(k + 3);
                            emitTriangle(*worldVerts, *worldNorms, hasNormals, i0, i1, i2, matIdx);
                            emitTriangle(*worldVerts, *worldNorms, hasNormals, i0, i2, i3, matIdx);
                            k += 4; continue;
                        }
                        else  // QUAD_STRIP
                        {
                            i0 = ps->index(k); i1 = ps->index(k + 1);
                            i2 = ps->index(k + 2);
                            unsigned int i3 = ps->index(k + 3);
                            emitTriangle(*worldVerts, *worldNorms, hasNormals, i0, i1, i2, matIdx);
                            emitTriangle(*worldVerts, *worldNorms, hasNormals, i1, i3, i2, matIdx);
                            k += 2; continue;
                        }
                        emitTriangle(*worldVerts, *worldNorms, hasNormals, i0, i1, i2, matIdx);
                        k += (mode == GL_TRIANGLES) ? 3 : (mode == GL_QUAD_STRIP ? 2 : step);
                    }
                }
            }
        }

        void emitTriangle(const osg::Vec3Array& verts, const osg::Vec3Array& norms, bool hasNormals,
                          unsigned int i0, unsigned int i1, unsigned int i2, int matIdx)
        {
            if (i0 >= verts.size() || i1 >= verts.size() || i2 >= verts.size()) return;
            const osg::Vec3& a = verts[i0]; const osg::Vec3& b = verts[i1]; const osg::Vec3& c = verts[i2];
            osg::Vec3 n = (b - a) ^ (c - a);
            float len = n.length();
            if (len < 1.0e-12) return;  // degenerate
            osg::Vec3 fn = n / len;
            if (hasNormals)
            {   // world normals are already baked in processDrawable()
                osg::Vec3 n0 = norms[i0], n1 = norms[i1], n2 = norms[i2];
                if (n0.length2() < 1.0e-12) n0 = fn;
                if (n1.length2() < 1.0e-12) n1 = fn;
                if (n2.length2() < 1.0e-12) n2 = fn;
                addTriangle(a, b, c, n0, n1, n2, matIdx);
            }
            else
                addTriangle(a, b, c, fn, fn, fn, matIdx);
        }

        std::vector<PTTriangle>& _tris;
        std::map<const osg::StateAttribute*, int>& _matMap;
        std::vector<PTMaterialParams>& _mats;
        std::vector<osg::Matrix> _matrixStack;
        std::vector<osg::ref_ptr<osg::StateSet>> _stateSets;
    };

    /** Per-frame updater added to the main camera: syncs the PT camera, rebuilds the
        scene data when dirty and advances the accumulation counter */
    class PathTracingUpdater : public osg::NodeCallback
    {
    public:
        explicit PathTracingUpdater(PipelinePathTracing* p) : _pipeline(p) {}
        virtual void operator()(osg::Node* node, osg::NodeVisitor* nv)
        {
            osg::Camera* cam = node ? node->asCamera() : NULL;
            if (cam && _pipeline.valid()) _pipeline->updateFrame(cam);
            traverse(node, nv);
        }
    protected:
        osg::observer_ptr<PipelinePathTracing> _pipeline;
    };
}

/* ------------------------------------------------------------------ */
/* PipelinePathTracing                                                 */
/* ------------------------------------------------------------------ */

PipelinePathTracing::PipelinePathTracing(int glContextVer, int glslVer)
    : Pipeline(glContextVer, glslVer), _numTris(0), _numMaterials(0), _numLights(0),
      _lightTotalArea(0.0f), _frameCount(0), _maxBounces(4), _exposure(1.0f),
      _sceneDirty(false), _ready(false)
{
    _lastCamPos.set(1.0e12f, 1.0e12f, 1.0e12f);
    _lastCamFwd.set(1.0e12f, 1.0e12f, 1.0e12f);
}

PipelinePathTracing::~PipelinePathTracing() {}

void PipelinePathTracing::setSunLight(const osg::Vec3& dir, const osg::Vec3& radiance)
{
    osg::Vec3 d = dir; d.normalize();
    if (_ptSunDir.valid()) { _ptSunDir->set(d); _ptSunRadiance->set(radiance); }
    else { _pendingSunDir = d; _pendingSunRadiance = radiance; }
}

void PipelinePathTracing::setSkyColor(const osg::Vec3& color)
{
    if (_ptSkyColor.valid()) _ptSkyColor->set(color);
    else _pendingSkyColor = color;
}

osg::Texture* PipelinePathTracing::getResultBuffer() const
{
    return (_traceStage1.valid() && _traceStage1->camera.valid())
        ? _traceStage1->getBufferTexture("PathTraceAccum1") : NULL;
}

void PipelinePathTracing::updateTbo(osg::TextureBuffer* tbo, const std::vector<float>& data)
{
    if (!tbo || data.empty()) return;
    osg::Image* img = tbo->getImage();
    size_t needed = data.size();
    if (!img || (size_t)img->s() < needed)
    {
        size_t cap = 65536; while (cap < needed) cap <<= 1;
        img = new osg::Image;
        img->allocateImage((int)cap, 1, 1, GL_RGBA, GL_FLOAT);
        img->setInternalTextureFormat(GL_RGBA32F_ARB);
        memset(img->data(), 0, img->getTotalSizeInBytes());
        tbo->setImage(img);
        // A TextureBuffer can not swap its buffer object without invalidating the
        // texture (see LightCluster::ensureIndexCapacity), so grow = re-create
        tbo->dirtyTextureObject();
    }
    memcpy(img->data(), &data[0], needed * sizeof(float));
    img->dirty();
}

bool PipelinePathTracing::rebuildSceneData()
{
    if (!_scene.valid()) return false;

    std::vector<PTTriangle> tris;
    std::map<const osg::StateAttribute*, int> matMap;
    std::vector<PTMaterialParams> mats;
    PathTracingSceneExtractor extractor(tris, matMap, mats);  // slot 0 = default gray
    _scene->accept(extractor);

    _numTris = (int)tris.size();
    _numMaterials = (int)mats.size();
    _numLights = 0; _lightTotalArea = 0.0f;
    if (_numTris == 0)
    {
        OSG_WARN << "[PipelinePathTracing] No triangles found in the scene" << std::endl;
        return false;
    }

    // Per-triangle bounds for the BVH build
    std::vector<RadeonRays::bbox> bounds(_numTris);
    for (int i = 0; i < _numTris; ++i)
    {
        const PTTriangle& t = tris[i];
        bounds[i] = RadeonRays::bbox(GLSLPT::Vec3(t.v0.x(), t.v0.y(), t.v0.z()));
        bounds[i].grow(GLSLPT::Vec3(t.v1.x(), t.v1.y(), t.v1.z()));
        bounds[i].grow(GLSLPT::Vec3(t.v2.x(), t.v2.y(), t.v2.z()));
    }

    RadeonRays::SplitBvh bvh(1.0f, 64, 3, 1.0e-3f, 0.5f);
    bvh.Build(&bounds[0], _numTris);

    // Flatten the BVH and re-layout the triangles in leaf order
    RadeonRays::BvhTranslator translator;
    translator.Process(&bvh);

    std::vector<float> nodeData, triData, normData, matData, lightData;
    nodeData.reserve(translator.nodes.size() * 8);
    for (size_t i = 0; i < translator.nodes.size(); ++i)
    {
        const RadeonRays::BvhTranslator::Node& n = translator.nodes[i];
        nodeData.push_back(n.bboxmin.x); nodeData.push_back(n.bboxmin.y);
        nodeData.push_back(n.bboxmin.z); nodeData.push_back(n.LRLeaf.x);
        nodeData.push_back(n.bboxmax.x); nodeData.push_back(n.bboxmax.y);
        nodeData.push_back(n.bboxmax.z); nodeData.push_back(n.LRLeaf.y);
    }

    const int* sortedIndices = bvh.GetIndices();
    triData.reserve(_numTris * 12); normData.reserve(_numTris * 12);
    std::vector<int> lightTriIndices;   // sorted-space triangle indices of the lights
    for (int i = 0; i < _numTris; ++i)
    {
        const PTTriangle& t = tris[sortedIndices[i]];
        int matIdx = t.matIdx;
        bool isLight = mats[matIdx].radiance.length2() > 0.0f;
        if (isLight) lightTriIndices.push_back(i);

        triData.push_back(t.v0.x()); triData.push_back(t.v0.y()); triData.push_back(t.v0.z());
        triData.push_back(float(matIdx));
        triData.push_back(t.v1.x() - t.v0.x()); triData.push_back(t.v1.y() - t.v0.y());
        triData.push_back(t.v1.z() - t.v0.z()); triData.push_back(0.0f);
        triData.push_back(t.v2.x() - t.v0.x()); triData.push_back(t.v2.y() - t.v0.y());
        triData.push_back(t.v2.z() - t.v0.z()); triData.push_back(0.0f);

        normData.push_back(t.n0.x()); normData.push_back(t.n0.y()); normData.push_back(t.n0.z());
        normData.push_back(0.0f);
        normData.push_back(t.n1.x()); normData.push_back(t.n1.y()); normData.push_back(t.n1.z());
        normData.push_back(0.0f);
        normData.push_back(t.n2.x()); normData.push_back(t.n2.y()); normData.push_back(t.n2.z());
        normData.push_back(0.0f);
    }

    matData.reserve(_numMaterials * 8);
    for (size_t i = 0; i < mats.size(); ++i)
    {
        matData.push_back(mats[i].albedo.x()); matData.push_back(mats[i].albedo.y());
        matData.push_back(mats[i].albedo.z()); matData.push_back(mats[i].roughness);
        matData.push_back(mats[i].radiance.x()); matData.push_back(mats[i].radiance.y());
        matData.push_back(mats[i].radiance.z()); matData.push_back(mats[i].metallic);
    }

    // Light sampling list with cumulative areas (sorted-space indices)
    std::vector<float> areas(lightTriIndices.size());
    for (size_t i = 0; i < lightTriIndices.size(); ++i)
    {
        const PTTriangle& t = tris[sortedIndices[lightTriIndices[i]]];
        osg::Vec3 e1 = t.v1 - t.v0, e2 = t.v2 - t.v0;
        areas[i] = 0.5f * (e1 ^ e2).length();
        _lightTotalArea += areas[i];
    }
    float cum = 0.0f;
    for (size_t i = 0; i < lightTriIndices.size(); ++i)
    {
        cum += areas[i];
        lightData.push_back(float(lightTriIndices[i]));
        lightData.push_back(areas[i]); lightData.push_back(cum);
        lightData.push_back(float(tris[sortedIndices[lightTriIndices[i]]].matIdx));
    }
    _numLights = (int)lightTriIndices.size();

    updateTbo(_tboNodes.get(), nodeData);
    updateTbo(_tboTris.get(), triData);
    updateTbo(_tboNorms.get(), normData);
    updateTbo(_tboMats.get(), matData);
    updateTbo(_tboLights.get(), lightData);

    _ptNumLights->set(_numLights);
    _ptLightTotalArea->set(_lightTotalArea);
    OSG_NOTICE << "[PipelinePathTracing] Scene rebuilt: " << _numTris << " triangles, "
               << _numMaterials << " materials, " << _numLights << " light triangles ("
               << translator.nodes.size() << " BVH nodes)" << std::endl;
    return true;
}

void PipelinePathTracing::applyCommonUniforms(Pipeline::Stage* stage, bool display)
{
    if (!stage) return;
    stage->applyUniform(_ptCamPos.get());
    stage->applyUniform(_ptCamBasis.get());
    stage->applyUniform(_ptTanHalfFov.get());
    stage->applyUniform(_ptAspect.get());
    stage->applyUniform(_ptSkyColor.get());
    stage->applyUniform(_ptMaxBounces.get());
    stage->applyUniform(display ? _ptFrameCountDisplay.get() : _ptFrameCountTrace.get());
    if (!display)
    {
        stage->applyUniform(_ptSunDir.get());
        stage->applyUniform(_ptSunRadiance.get());
        stage->applyUniform(_ptNumLights.get());
        stage->applyUniform(_ptLightTotalArea.get());
    }
    else
        stage->applyUniform(_ptExposure.get());
}

bool PipelinePathTracing::setup(osgViewer::View* view, int w, int h,
                                osg::GraphicsContext* gc, unsigned int forwardMask)
{
    if (!view || _ready) return false;
    int glslVer = getGlslTargetVersion();
    if (!isTextureBufferSupported(getGlCurrentVersion(), glslVer) || glslVer < 330)
    {
        OSG_WARN << "[PipelinePathTracing] The path-tracing pipeline needs a GL 3.3+ context "
                 << "with texture buffers (current GLSL target " << glslVer << ")" << std::endl;
        return false;
    }

    // The scene data TBOs are created here: stages bind the texture objects, which stay
    // the same across rebuilds (only the images behind them change)
    _tboNodes = new osg::TextureBuffer; _tboNodes->setFilter(osg::Texture::MIN_FILTER, osg::Texture::NEAREST);
    _tboNodes->setFilter(osg::Texture::MAG_FILTER, osg::Texture::NEAREST);
    _tboTris = new osg::TextureBuffer; _tboTris->setFilter(osg::Texture::MIN_FILTER, osg::Texture::NEAREST);
    _tboTris->setFilter(osg::Texture::MAG_FILTER, osg::Texture::NEAREST);
    _tboNorms = new osg::TextureBuffer; _tboNorms->setFilter(osg::Texture::MIN_FILTER, osg::Texture::NEAREST);
    _tboNorms->setFilter(osg::Texture::MAG_FILTER, osg::Texture::NEAREST);
    _tboMats = new osg::TextureBuffer; _tboMats->setFilter(osg::Texture::MIN_FILTER, osg::Texture::NEAREST);
    _tboMats->setFilter(osg::Texture::MAG_FILTER, osg::Texture::NEAREST);
    _tboLights = new osg::TextureBuffer; _tboLights->setFilter(osg::Texture::MIN_FILTER, osg::Texture::NEAREST);
    _tboLights->setFilter(osg::Texture::MAG_FILTER, osg::Texture::NEAREST);

    // Shared uniforms: one object per parameter, attached to all the stages
    _ptCamPos = new osg::Uniform("PTCamPos", osg::Vec3(0.0f, 0.0f, 5.0f));
    _ptCamBasis = new osg::Uniform("PTCamBasis", osg::Matrix3());
    _ptTanHalfFov = new osg::Uniform("PTTanHalfFov", 1.0f);
    _ptAspect = new osg::Uniform("PTAspect", 1.0f);
    _ptFrameCountTrace = new osg::Uniform("PTFrameCount", 0);
    _ptFrameCountDisplay = new osg::Uniform("PTFrameCount", 2);
    _ptSkyColor = new osg::Uniform("PTSkyColor", osg::Vec3(0.0f, 0.0f, 0.0f));
    _ptSunDir = new osg::Uniform("PTSunDir", osg::Vec3(0.0f, -1.0f, 0.0f));
    _ptSunRadiance = new osg::Uniform("PTSunRadiance", osg::Vec3(0.0f, 0.0f, 0.0f));
    _ptMaxBounces = new osg::Uniform("PTMaxBounces", _maxBounces);
    _ptNumLights = new osg::Uniform("PTNumLights", 0);
    _ptLightTotalArea = new osg::Uniform("PTLightTotalArea", 0.0f);
    _ptExposure = new osg::Uniform("PTExposure", _exposure);

    // Parameters that were configured before setup()
    _ptSunDir->set(_pendingSunDir); _ptSunRadiance->set(_pendingSunRadiance);
    _ptSkyColor->set(_pendingSkyColor);

    if (!rebuildSceneData()) return false;

    startStages(w, h, gc);

    osg::ref_ptr<osg::Shader> quadVS =
        osgDB::readShaderFile(osg::Shader::VERTEX, SHADER_DIR + "std_common_quad.vert.glsl");
    osg::ref_ptr<osg::Shader> traceFS =
        osgDB::readShaderFile(osg::Shader::FRAGMENT, SHADER_DIR + "pathtrace.frag.glsl");
    osg::ref_ptr<osg::Shader> displayFS =
        osgDB::readShaderFile(osg::Shader::FRAGMENT, SHADER_DIR + "pathtrace_display.frag.glsl");
    if (!quadVS.valid() || !traceFS.valid() || !displayFS.valid())
    {
        OSG_WARN << "[PipelinePathTracing] Failed to load shaders from " << SHADER_DIR << std::endl;
        return false;
    }

    // Two chained trace stages: each adds one sample to the other's output, so every
    // frame accumulates two samples per pixel without any per-frame attachment swap
    BufferDescriptions traceBuffers;
    traceBuffers.push_back(BufferDescription("PathTraceAccum0", RGBA_FLOAT32));
    _traceStage0 = addWorkStage("PathTrace0", 1.0f, quadVS.get(), traceFS.get(), traceBuffers);

    traceBuffers.clear();
    traceBuffers.push_back(BufferDescription("PathTraceAccum1", RGBA_FLOAT32));
    _traceStage1 = addWorkStage("PathTrace1", 1.0f, quadVS.get(), traceFS.get(), traceBuffers);

    _displayStage = addDisplayStage("PTDisplay", quadVS.get(), displayFS.get(),
                                    osg::Vec4(0.0f, 0.0f, 1.0f, 1.0f));
    // A final full-screen stage owns the window: clear both color and depth before
    // drawing the quad, otherwise stale depth from earlier passes can reject it
    _displayStage->camera->setClearColor(osg::Vec4(0.0f, 0.0f, 0.0f, 1.0f));
    _displayStage->camera->setClearMask(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

    osg::Texture* accum0 = _traceStage0->getBufferTexture("PathTraceAccum0");
    osg::Texture* accum1 = _traceStage1->getBufferTexture("PathTraceAccum1");
    if (!accum0 || !accum1) return false;

    // Stage 0 accumulates onto stage 1's result, stage 1 onto stage 0's (written this
    // frame). The display stage always shows stage 1, the latest one
    _traceStage0->applyTexture(accum1, "PTAccum", 0);
    _traceStage1->applyTexture(accum0, "PTAccum", 0);
    _traceStage0->applyTexture(_tboNodes.get(), "PTNodeTex", 1);
    _traceStage0->applyTexture(_tboTris.get(), "PTTriTex", 2);
    _traceStage0->applyTexture(_tboNorms.get(), "PTNormTex", 3);
    _traceStage0->applyTexture(_tboMats.get(), "PTMatTex", 4);
    _traceStage0->applyTexture(_tboLights.get(), "PTLightTex", 5);
    _traceStage1->applyTexture(_tboNodes.get(), "PTNodeTex", 1);
    _traceStage1->applyTexture(_tboTris.get(), "PTTriTex", 2);
    _traceStage1->applyTexture(_tboNorms.get(), "PTNormTex", 3);
    _traceStage1->applyTexture(_tboMats.get(), "PTMatTex", 4);
    _traceStage1->applyTexture(_tboLights.get(), "PTLightTex", 5);
    _displayStage->applyTexture(accum1, "AccumBuffer", 0);

    applyCommonUniforms(_traceStage0.get(), false);
    applyCommonUniforms(_traceStage1.get(), false);
    applyCommonUniforms(_displayStage.get(), true);

    _updater = new PathTracingUpdater(this);
    view->getCamera()->addUpdateCallback(_updater.get());

    applyStagesToView(view, forwardMask);

    // Keep the fixed-pipeline forward camera as the last slave owning the window: it is
    // the camera the viewer (and tools like configureViewerForAgent) consider the final
    // pass. With the traced scene hidden from the raster passes it simply draws nothing,
    // so the full-screen display stage right before it stays visible
    _ready = true;
    return true;
}

void PipelinePathTracing::updateFrame(osg::Camera* mainCam)
{
    if (!_ready || !mainCam) return;

    if (_sceneDirty)
    {
        _sceneDirty = false;
        rebuildSceneData();
        _frameCount = 0;
    }

    // Sync the path-tracing camera with the main camera; any change restarts the
    // accumulation, exactly like the TAA history reset
    osg::Vec3d eye, center, up;
    osg::Matrix viewMat = mainCam->getViewMatrix();
    osg::Matrix invView = osg::Matrix::inverse(viewMat);
    osg::Vec3 camPos = invView.getTrans();
    osg::Vec3 right(invView(0, 0), invView(0, 1), invView(0, 2));
    osg::Vec3 upV(invView(1, 0), invView(1, 1), invView(1, 2));
    osg::Vec3 forward = -osg::Vec3(invView(2, 0), invView(2, 1), invView(2, 2));

    double fovY = 30.0, aspect = 1.0, znear = 1.0, zfar = 1000.0;
    mainCam->getProjectionMatrixAsPerspective(fovY, aspect, znear, zfar);
    float tanHalfFov = tanf(osg::inDegrees(fovY * 0.5));

    float lastAspect = 1.0f, lastTan = 1.0f;
    _ptAspect->get(lastAspect);
    _ptTanHalfFov->get(lastTan);
    bool moved = (_lastCamPos - camPos).length2() > 1.0e-8 ||
                 (_lastCamFwd - forward).length2() > 1.0e-8 ||
                 fabsf((float)aspect - lastAspect) > 1.0e-6f ||
                 fabsf(tanHalfFov - lastTan) > 1.0e-6f;
    if (moved) _frameCount = 0;

    _ptCamPos->set(camPos);
    // GL uploads osg::Matrix3 (row-major) as column-major, so the basis vectors go
    // into the rows to arrive as the mat3 columns the shader expects
    _ptCamBasis->set(osg::Matrix3(right.x(), right.y(), right.z(),
                                  upV.x(), upV.y(), upV.z(),
                                  forward.x(), forward.y(), forward.z()));
    _ptTanHalfFov->set(tanHalfFov);
    _ptAspect->set((float)aspect);
    _lastCamPos = camPos; _lastCamFwd = forward;

    if (_ptMaxBounces.valid()) _ptMaxBounces->set(_maxBounces);
    if (_ptExposure.valid()) _ptExposure->set(_exposure);

    _ptFrameCountTrace->set(_frameCount);
    _ptFrameCountDisplay->set(_frameCount + 2);
    _frameCount += 2;
}
