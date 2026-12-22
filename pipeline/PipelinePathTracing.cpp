#include "PipelinePathTracing.h"
#include "Global.h"
#include "Utilities.h"
#include <osg/NodeVisitor>
#include <osg/FrameStamp>
#include <osg/Geometry>
#include <osgDB/ReadFile>
#include <osgViewer/View>
#include <sstream>
#include <ctime>
#include <condition_variable>
#include <mutex>
#include <thread>

/** All denoising code uses this macro rather than VERSE_WITH_OIDN directly: the
    OIDN snapshot readback needs glGetTexImage, which does not exist in GLES (any
    version), so on GLES builds the denoiser is compiled out and the pipeline
    keeps the plain progressive display (the path tracer itself is unaffected:
    it needs only TBOs, available in GLES 3.2) */
#if defined(VERSE_WITH_OIDN) && !defined(OSG_GLES2_AVAILABLE) && \
    !defined(OSG_GLES3_AVAILABLE) && !defined(OSG_GLES1_AVAILABLE)
#   define VERSE_PT_DENOISER 1
#endif

#ifdef VERSE_PT_DENOISER
#   include <OpenImageDenoise/oidn.h>
#endif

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
        const osg::Image* texImage;  // diffuse texture of this material (may be NULL)
        osg::Vec4 texRect;           // atlas placement: offset.xy, scale.xy (set by buildAtlas)
        PTMaterialParams() : albedo(0.8f, 0.8f, 0.8f, 1.0f), radiance(0.0f, 0.0f, 0.0f),
            roughness(0.8f), metallic(0.0f), texImage(NULL), texRect(0.0f, 0.0f, 0.0f, 0.0f) {}
    };

    struct PTTriangle
    {
        osg::Vec3 v0, v1, v2;
        osg::Vec3 n0, n1, n2;
        osg::Vec2 uv0, uv1, uv2;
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
        template<typename T>
        void pushStateSet(T* n)
        { if (n->getStateSet()) _stateSets.push_back(n->getStateSet()); }
        template<typename T>
        void popStateSet(T* n)
        { if (n->getStateSet()) _stateSets.pop_back(); }

        template<typename T>
        const osg::StateAttribute* findMaterialAttribute(T& node)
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

        int getMaterialIndex(const osg::StateAttribute* attr, const osg::Image* diffuseImage)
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
            p.texImage = diffuseImage;
            int idx = (int)_mats.size();
            _mats.push_back(p); _matMap[attr] = idx;
            return idx;
        }

        /** The first usable uncompressed RGBA/RGB texture image in the state stack */
        template<typename T>
        const osg::Image* findDiffuseImage(T& node)
        {
            if (node.getStateSet())
            {
                const osg::Image* img = findDiffuseImageIn(*node.getStateSet());
                if (img) return img;
            }
            for (size_t k = 0; k < _stateSets.size(); ++k)
            {
                const osg::Image* img = findDiffuseImageIn(*_stateSets[k]);
                if (img) return img;
            }
            return NULL;
        }

        const osg::Image* findDiffuseImageIn(const osg::StateSet& ss)
        {
            // Prefer unit 0, then any other texture unit with an image-bearing Texture2D
            for (int unit = 0; unit < 8; ++unit)
            {
                const osg::StateAttribute* sa =
                    ss.getTextureAttribute(unit, osg::StateAttribute::TEXTURE);
                const osg::Texture2D* tex = dynamic_cast<const osg::Texture2D*>(sa);
                if (tex && tex->getImage(0) && !tex->getImage(0)->isCompressed()) return tex->getImage(0);
            }
            return NULL;
        }

        void addTriangle(const osg::Vec3& v0, const osg::Vec3& v1, const osg::Vec3& v2,
                         const osg::Vec3& n0, const osg::Vec3& n1, const osg::Vec3& n2,
                         const osg::Vec2& u0, const osg::Vec2& u1, const osg::Vec2& u2, int matIdx)
        {
            PTTriangle t; t.v0 = v0; t.v1 = v1; t.v2 = v2;
            t.n0 = n0; t.n1 = n1; t.n2 = n2;
            t.uv0 = u0; t.uv1 = u1; t.uv2 = u2; t.matIdx = matIdx;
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
            const osg::Image* diffuseImage = findDiffuseImage(drawable);
            int matIdx = attr ? getMaterialIndex(attr, diffuseImage) : 0;  // 0 = default gray
            popStateSet(&drawable);

            const osg::Vec2Array* uvs =
                dynamic_cast<const osg::Vec2Array*>(geom->getTexCoordArray(0));
            _curUVs = (uvs && uvs->size() == verts->size()) ? uvs : NULL;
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
            osg::Vec2 u0, u1, u2;
            if (_curUVs)
            { u0 = (*_curUVs)[i0]; u1 = (*_curUVs)[i1]; u2 = (*_curUVs)[i2]; }
            if (hasNormals)
            {   // world normals are already baked in processDrawable()
                osg::Vec3 n0 = norms[i0], n1 = norms[i1], n2 = norms[i2];
                if (n0.length2() < 1.0e-12) n0 = fn;
                if (n1.length2() < 1.0e-12) n1 = fn;
                if (n2.length2() < 1.0e-12) n2 = fn;
                addTriangle(a, b, c, n0, n1, n2, u0, u1, u2, matIdx);
            }
            else
                addTriangle(a, b, c, fn, fn, fn, u0, u1, u2, matIdx);
        }

        std::vector<PTTriangle>& _tris;
        std::map<const osg::StateAttribute*, int>& _matMap;
        std::vector<PTMaterialParams>& _mats;
        std::vector<osg::Matrix> _matrixStack;
        std::vector<osg::ref_ptr<osg::StateSet>> _stateSets;
        const osg::Vec2Array* _curUVs;  // TEXCOORD_0 of the drawable being processed
    };

    /** Packs all unique diffuse images of the materials into one RGBA8 atlas texture and
        records per-material (offset, scale). The same osg::Texture2D object is kept across
        rebuilds; only its image changes, so stage bindings stay valid. Returns false when
        no material carries a texture */
    bool buildTextureAtlas(std::vector<PTMaterialParams>& mats, osg::ref_ptr<osg::Texture2D>& atlas)
    {
        // Collect unique, GPU-uploadable images (RGB/RGBA 8-bit, uncompressed)
        std::vector<const osg::Image*> images;
        std::map<const osg::Image*, osg::Vec4> placed;  // (offsetX, offsetY, scaleX, scaleY)
        for (size_t i = 0; i < mats.size(); ++i)
        {
            mats[i].texRect = osg::Vec4(0.0f, 0.0f, 0.0f, 0.0f);
            const osg::Image* img = mats[i].texImage;
            if (!img || img->isCompressed()) continue;
            GLenum pf = img->getPixelFormat();
            if (pf != GL_RGB && pf != GL_RGBA && pf != GL_LUMINANCE && pf != GL_BGRA) continue;
            if (img->getDataType() != GL_UNSIGNED_BYTE && img->getDataType() != GL_UNSIGNED_INT_8_8_8_8_REV) continue;
            if (placed.find(img) == placed.end()) images.push_back(img);
        }
        if (images.empty()) return false;

        int maxSide = 0;
        for (size_t i = 0; i < images.size(); ++i)
            maxSide = osg::maximum(maxSide, osg::maximum(images[i]->s(), images[i]->t()));

        std::vector<osg::Vec4> rects(images.size());
        int atlasSize = osg::maximum(1024, maxSide);
        bool ok = false;
        while (atlasSize <= 8192)
        {
            int x = 0, y = 0, rowH = 0; ok = true;
            for (size_t i = 0; i < images.size(); ++i)
            {
                int w = images[i]->s(), h = images[i]->t();
                if (x + w > atlasSize) { x = 0; y += rowH; rowH = 0; }
                if (y + h > atlasSize) { ok = false; break; }  // need a larger atlas
                rects[i] = osg::Vec4((float)x / atlasSize, (float)y / atlasSize,
                                     (float)w / atlasSize, (float)h / atlasSize);
                x += w; rowH = osg::maximum(rowH, h);
            }
            if (ok) break;
            atlasSize *= 2;
        }
        if (!ok) return false;

        osg::ref_ptr<osg::Image> atlasImg = new osg::Image;
        atlasImg->allocateImage(atlasSize, atlasSize, 1, GL_RGBA, GL_UNSIGNED_BYTE);
        atlasImg->setInternalTextureFormat(GL_RGBA8);
        memset(atlasImg->data(), 0, atlasImg->getTotalSizeInBytes());

        std::map<const osg::Image*, osg::Vec4> placedOnce;
        for (size_t i = 0; i < images.size(); ++i)
        {
            const osg::Image* img = images[i];
            if (placedOnce.find(img) != placedOnce.end())
            { rects[i] = placedOnce[img]; continue; }  // share one placement between materials
            placedOnce[img] = rects[i];
            int px = (int)(rects[i].x() * atlasSize), py = (int)(rects[i].y() * atlasSize);
            for (int r = 0; r < img->t(); ++r)
            {
                unsigned char* dst = atlasImg->data(px, py + r);
                const unsigned char* src = img->data(0, r);
                int w = img->s();
                GLenum pf = img->getPixelFormat();
                for (int c = 0; c < w; ++c, dst += 4)
                {
                    switch (pf)
                    {
                    case GL_RGBA:  dst[0] = src[c*4+0]; dst[1] = src[c*4+1];
                                   dst[2] = src[c*4+2]; dst[3] = src[c*4+3]; break;
                    case GL_BGRA:  dst[0] = src[c*4+2]; dst[1] = src[c*4+1];
                                   dst[2] = src[c*4+0]; dst[3] = src[c*4+3]; break;
                    case GL_RGB:   dst[0] = src[c*3+0]; dst[1] = src[c*3+1];
                                   dst[2] = src[c*3+2]; dst[3] = 255; break;
                    default:       dst[0] = dst[1] = dst[2] = dst[3] = src[c]; break;
                    }
                }
            }
        }

        for (size_t i = 0; i < mats.size(); ++i)
        {
            if (!mats[i].texImage) continue;
            std::map<const osg::Image*, osg::Vec4>::iterator it = placedOnce.find(mats[i].texImage);
            if (it != placedOnce.end()) mats[i].texRect = it->second;
        }

        if (!atlas.valid())
        {
            atlas = new osg::Texture2D;
            atlas->setFilter(osg::Texture::MIN_FILTER, osg::Texture::LINEAR);
            atlas->setFilter(osg::Texture::MAG_FILTER, osg::Texture::LINEAR);
            atlas->setWrap(osg::Texture::WRAP_S, osg::Texture::CLAMP_TO_EDGE);
            atlas->setWrap(osg::Texture::WRAP_T, osg::Texture::CLAMP_TO_EDGE);
        }
        atlas->setImage(atlasImg.get());
        atlas->dirtyTextureObject();
        return true;
    }

    /** Per-frame updater added to the main camera: syncs the PT camera, rebuilds the
        scene data when dirty and advances the accumulation counter. applyStagesToView()
        clones the main camera for the compatibility forward pass, so this callback can
        be invoked more than once per rendered frame; guard by frame number, otherwise
        the second call overwrites the accumulation reset before the draw (the sum keeps
        growing while the display divisor stays small -> washed-out/white image on drag) */
    class PathTracingUpdater : public osg::NodeCallback
    {
    public:
        PathTracingUpdater(PipelinePathTracing* p, osg::Camera* mainCam)
            : _pipeline(p), _mainCamera(mainCam), _lastFrameNumber(0xffffffffu) {}
        virtual void operator()(osg::Node* node, osg::NodeVisitor* nv)
        {
            const osg::FrameStamp* fs = nv ? nv->getFrameStamp() : NULL;
            if (!fs || fs->getFrameNumber() != _lastFrameNumber)
            {
                _lastFrameNumber = fs ? fs->getFrameNumber() : 0;
                if (_pipeline.valid() && _mainCamera.valid())
                    _pipeline->updateFrame(_mainCamera.get());
            }
            traverse(node, nv);
        }
    protected:
        osg::observer_ptr<PipelinePathTracing> _pipeline;
        osg::observer_ptr<osg::Camera> _mainCamera;
        unsigned int _lastFrameNumber;
    };

    /** OIDN worker state: one CPU device, one RT filter and a small job queue fed from
        the render thread (GL readback of the accumulation) and drained by a background
        thread, so the denoising runs in parallel with the GPU path tracing.
        Compiled only when the OIDN dependency was found; without it the pipeline
        falls back to the plain progressive display. GLES builds compile all of this
        out (no glGetTexImage for the readback), see VERSE_PT_DENOISER above */
#ifdef VERSE_PT_DENOISER
    struct PipelinePathTracing::OidnData
    {
        OIDNDevice device = nullptr;
        OIDNFilter filter = nullptr;
        int w = 0, h = 0;
        float jobScale = 1.0f;          // 1 / sample count of the queued snapshot
        float jobPos[3] = { 0, 0, 0 };  // camera pose of the queued snapshot, used to
        float jobFwd[3] = { 0, 0, 0 };  // detect results that are too old to be shown

        std::vector<float> rgbaBuf;     // RGBA32F snapshot as read back from the GPU
        std::vector<float> inBuf;       // RGB32F snapshot fed to the filter (color)
        std::vector<float> outBuf;      // RGB32F denoised output of the filter
        std::vector<float> result;      // last finished denoised snapshot (handoff)

        std::thread worker;
        std::mutex mutex;
        std::condition_variable cv;
        bool quit = false;
        bool hasJob = false;            // inBuf holds an unprocessed snapshot
        bool executing = false;         // worker is inside oidnExecuteFilter
        bool hasResult = false;         // result holds an unconsumed output
        bool setupFailed = false;       // last ensureFilter() attempt failed
        int failedW = 0, failedH = 0;   // dimensions of the failed attempt

        ~OidnData()
        {
            if (worker.joinable())
            {
                { std::lock_guard<std::mutex> lk(mutex); quit = true; }
                cv.notify_all(); worker.join();
            }
            releaseFilter();
            if (device) oidnReleaseDevice(device);
        }

        void releaseFilter()
        {
            if (filter) { oidnReleaseFilter(filter); filter = nullptr; }
        }

        /** (Re)create the filter for the given dimensions; main/render thread only,
            caller must hold the mutex and make sure the worker is idle */
        bool ensureFilter(int nw, int nh)
        {
            if (setupFailed && failedW == nw && failedH == nh)
                return false;   // already tried and failed with the same dimensions
            if (filter && w == nw && h == nh) return true;
            releaseFilter();
            inBuf.clear(); inBuf.resize((size_t)nw * nh * 3);
            outBuf.clear(); outBuf.resize((size_t)nw * nh * 3);
            result.clear(); result.resize((size_t)nw * nh * 3);
            rgbaBuf.clear(); rgbaBuf.resize((size_t)nw * nh * 4);
            filter = oidnNewFilter(device, "RT");
            if (!filter) return false;
            // OIDN 2.x requires a separate output image and accepts only FLOAT3
            // color/output; the denoised radiance is written to outBuf
            oidnSetSharedFilterImage(filter, "color", inBuf.data(), OIDN_FORMAT_FLOAT3,
                                     (size_t)nw, (size_t)nh, 0, sizeof(float) * 3, 0);
            oidnSetSharedFilterImage(filter, "output", outBuf.data(), OIDN_FORMAT_FLOAT3,
                                     (size_t)nw, (size_t)nh, 0, sizeof(float) * 3, 0);
            oidnSetFilterInt(filter, "quality", OIDN_QUALITY_FAST);
            oidnCommitFilter(filter);
            const char* cm = NULL;
            OIDNError err = oidnGetDeviceError(device, &cm);
            if (err != OIDN_ERROR_NONE)
            {
                OSG_WARN << "[PipelinePathTracing] OIDN filter setup failed: "
                         << (cm ? cm : "unknown error") << std::endl;
                releaseFilter();
                setupFailed = true; failedW = nw; failedH = nh;
                return false;
            }
            setupFailed = false;
            w = nw; h = nh;
            return true;
        }

        void run()
        {
            for (;;)
            {
                std::unique_lock<std::mutex> lk(mutex);
                cv.wait(lk, [this] { return quit || hasJob; });
                if (quit) return;
                hasJob = false; executing = true;
                lk.unlock();

                if (jobScale != 1.0f)
                {   // turn the accumulation sum into the averaged radiance OIDN expects
                    const size_t n = inBuf.size();
                    for (size_t i = 0; i < n; ++i) inBuf[i] *= jobScale;
                }
                oidnExecuteFilter(filter);
                const char* em = NULL;
                OIDNError err = oidnGetDeviceError(device, &em);

                lk.lock();
                executing = false;
                if (err == OIDN_ERROR_NONE)
                {
                    std::copy(outBuf.begin(), outBuf.end(), result.begin());
                    hasResult = true;
                }
                else
                {
                    static bool warned = false;
                    if (!warned)
                    {
                        OSG_WARN << "[PipelinePathTracing] OIDN denoising failed: "
                                 << (em ? em : "unknown error") << std::endl;
                        warned = true;
                    }
                }
            }
        }
    };
#endif  // VERSE_PT_DENOISER

    /** Pre-draw callback of the display stage: uploads the finished denoised snapshot
        into the texture shown by the display shader, then queues a new snapshot.
        Only installed when the denoiser is available, so without OIDN it never runs
        and denoiseFrame() below compiles to an empty body */
    class PathTracingDenoiseCallback : public osg::Camera::DrawCallback
    {
    public:
        explicit PathTracingDenoiseCallback(PipelinePathTracing* p) : _pipeline(p) {}
        virtual void operator()(const osg::Camera& camera) const
        {
            if (_pipeline.valid()) _pipeline->denoiseFrame(camera.getGraphicsContext());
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
      _sceneDirty(false), _ready(false),
      _oidn(NULL), _denoiseEnabled(true), _denoiseSampleLimit(32),
      _denoiseShow(false), _denoiseUpload(false), _denoiseRequest(false),
      _stageW(0), _stageH(0)
{
    _lastCamPos.set(1.0e12f, 1.0e12f, 1.0e12f);
    _lastCamFwd.set(1.0e12f, 1.0e12f, 1.0e12f);
}

PipelinePathTracing::~PipelinePathTracing()
{
#ifdef VERSE_PT_DENOISER
    delete _oidn;   // OidnData is a complete type only when OIDN is compiled in
#endif
}

bool PipelinePathTracing::isDenoiseAvailable() const
{
#ifdef VERSE_PT_DENOISER
    return true;    // compiled with OIDN support; available even before setup()
#else
    return false;   // no OIDN dependency: the pipeline keeps the plain progressive path
#endif
}

void PipelinePathTracing::setDenoiseEnabled(bool b)
{
    if (b && !isDenoiseAvailable())
    {
        OSG_WARN << "[PipelinePathTracing] Denoising requested but the OIDN dependency "
                 << "was not found at build time; ignoring" << std::endl;
        return;
    }
    _denoiseEnabled = b;
}

bool PipelinePathTracing::initDenoiser()
{
#ifdef VERSE_PT_DENOISER
    if (_oidn) return true;
    OidnData* d = new OidnData;
    d->device = oidnNewDevice(OIDN_DEVICE_TYPE_CPU);
    if (!d->device)
    {
        OSG_WARN << "[PipelinePathTracing] OIDN CPU device creation failed; "
                 << "denoising will be disabled" << std::endl;
        delete d; return false;
    }
    oidnCommitDevice(d->device);
    d->worker = std::thread([d] { d->run(); });
    _oidn = d;
    OSG_NOTICE << "[PipelinePathTracing] OIDN denoiser started (CPU device, "
               << "show denoised output while samples <= " << _denoiseSampleLimit << ")"
               << std::endl;
    return true;
#elif defined(VERSE_WITH_OIDN)
    // OIDN is compiled in but this is a GLES build: the snapshot readback uses
    // glGetTexImage, which GLES does not provide (see VERSE_PT_DENOISER above)
    OSG_NOTICE << "[PipelinePathTracing] Denoising disabled on GLES builds "
               << "(glGetTexImage is unavailable); using the plain progressive image"
               << std::endl;
    return false;
#else
    return false;
#endif
}

void PipelinePathTracing::denoiseFrame(const osg::GraphicsContext* gc)
{
#ifdef VERSE_PT_DENOISER
    if (!_oidn || !gc || !gc->getState()) return;
    int ctx = gc->getState()->getContextID();
    OidnData* d = _oidn;

    // 1) Upload the finished result of the previous frame into the display texture
    if (_denoiseUpload)
    {
        _denoiseUpload = false;
        osg::Image* img = _denoiseTexture->getImage();
        if (!img || img->s() != d->w || img->t() != d->h)
        {
            img = new osg::Image;
            img->allocateImage(d->w, d->h, 1, GL_RGB, GL_FLOAT);
            img->setInternalTextureFormat(GL_RGB32F_ARB);
            _denoiseTexture->setImage(img);
        }
        {
            std::lock_guard<std::mutex> lk(d->mutex);
            std::copy(d->result.begin(), d->result.end(), (float*)img->data());
            d->hasResult = false;
        }
        img->dirty();
    }

    // 2) Maybe queue a new snapshot: worker must be completely idle
    if (_denoiseRequest)
    {
        {
            std::lock_guard<std::mutex> lk(d->mutex);
            if (d->quit || d->hasJob || d->executing || d->hasResult) return;
            if (!d->ensureFilter(_stageW, _stageH)) return;
        }
        osg::Texture* accum1 = _traceStage1.valid()
            ? _traceStage1->getBufferTexture("PathTraceAccum1") : NULL;
        osg::Texture::TextureObject* to = accum1 ? accum1->getTextureObject(ctx) : NULL;
        if (!to) return;

        GLint prevTex = 0; glGetIntegerv(GL_TEXTURE_BINDING_2D, &prevTex);
        glBindTexture(GL_TEXTURE_2D, to->id());
        glGetTexImage(GL_TEXTURE_2D, 0, GL_RGBA, GL_FLOAT, d->rgbaBuf.data());
        glBindTexture(GL_TEXTURE_2D, prevTex);

        // Drop the alpha channel: the RT filter accepts FLOAT3 color only
        {
            const size_t n = (size_t)d->w * d->h;
            const float* src = d->rgbaBuf.data();
            float* dst = d->inBuf.data();
            for (size_t i = 0; i < n; ++i)
            {
                dst[i * 3] = src[i * 4];
                dst[i * 3 + 1] = src[i * 4 + 1];
                dst[i * 3 + 2] = src[i * 4 + 2];
            }
        }

        {
            std::lock_guard<std::mutex> lk(d->mutex);
            int samples = _frameCount;   // total samples of the frame being displayed
            d->jobScale = (samples > 0) ? 1.0f / (float)samples : 1.0f;
            d->jobPos[0] = _lastCamPos.x(); d->jobPos[1] = _lastCamPos.y();
            d->jobPos[2] = _lastCamPos.z();
            d->jobFwd[0] = _lastCamFwd.x(); d->jobFwd[1] = _lastCamFwd.y();
            d->jobFwd[2] = _lastCamFwd.z();
            d->hasJob = true;
        }
        d->cv.notify_one();
    }
#endif
}

bool PipelinePathTracing::snapshotMatchesView() const
{
#ifdef VERSE_PT_DENOISER
    const OidnData* d = _oidn;
    if (!d) return false;
    osg::Vec3 jobPos(d->jobPos[0], d->jobPos[1], d->jobPos[2]);
    osg::Vec3 jobFwd(d->jobFwd[0], d->jobFwd[1], d->jobFwd[2]);
    // Both vectors are written/read on the render thread only (the worker never
    // touches them), so reading them without the mutex is safe here
    if ((jobPos - _lastCamPos).length2() > 1.0e-4f) return false;
    if (jobFwd.length2() <= 0.0f) return false;
    return (jobFwd * _lastCamFwd) > 0.9999f;   // both are normalized
#else
    return false;   // no denoiser, no snapshots
#endif
}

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

    // Pack all diffuse textures into one atlas (offsets written back into the materials)
    bool hasAtlas = buildTextureAtlas(mats, _atlasTexture);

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

    // SBVH spatial splits duplicate primitive references, so the packed index array is
    // longer than the triangle count. Leaves address this packed array, not the original one
    const int* sortedIndices = bvh.GetIndices();
    int packedTris = (int)bvh.GetNumIndices();

    std::vector<float> nodeData, triData, normData, uvData, matData, lightData;
    nodeData.reserve(translator.nodes.size() * 8);
    int maxDepth = 0;
    for (size_t i = 0; i < translator.nodes.size(); ++i)
    {
        const RadeonRays::BvhTranslator::Node& n = translator.nodes[i];
        // 2nd texel .w discriminates the node type without a 3rd texel:
        //   leaf:     numprims + 1 (> 0), 1st texel .w = first triangle index
        //   internal: -(rightChild + 1) (< 0), 1st texel .w = left child index
        float second = (n.LRLeaf.z > 0.5f) ? (n.LRLeaf.y + 1.0f) : (-n.LRLeaf.y - 1.0f);
        nodeData.push_back(n.bboxmin.x); nodeData.push_back(n.bboxmin.y);
        nodeData.push_back(n.bboxmin.z); nodeData.push_back(n.LRLeaf.x);
        nodeData.push_back(n.bboxmax.x); nodeData.push_back(n.bboxmax.y);
        nodeData.push_back(n.bboxmax.z); nodeData.push_back(second);
    }

    // A fixed-size GLSL traversal stack must be deeper than the flattened tree.
    // Also verify that every node is reachable from the root exactly once (a broken
    // translator layout would silently drop parts of the scene)
    {
        std::vector<int> depth(translator.nodes.size(), 0), visits(translator.nodes.size(), 0);
        std::vector<int> todo; todo.push_back(0); visits[0] = 1;
        int maxTri = -1;
        while (!todo.empty())
        {
            int ni = todo.back(); todo.pop_back();
            const RadeonRays::BvhTranslator::Node& n = translator.nodes[ni];
            if (n.LRLeaf.z > 0.5f)
            {
                maxDepth = osg::maximum(maxDepth, depth[ni]);
                int first = (int)n.LRLeaf.x, count = (int)n.LRLeaf.y;
                maxTri = osg::maximum(maxTri, first + count - 1);
                continue;
            }
            int lc = (int)n.LRLeaf.x, rc = (int)n.LRLeaf.y;
            if (lc >= 0 && (size_t)lc < depth.size())
            { depth[lc] = depth[ni] + 1; visits[lc]++; todo.push_back(lc); }
            if (rc >= 0 && (size_t)rc < depth.size())
            { depth[rc] = depth[ni] + 1; visits[rc]++; todo.push_back(rc); }
        }
        int badVisits = 0;
        for (size_t i = 0; i < visits.size(); ++i) if (visits[i] != 1) badVisits++;
        if (badVisits > 0)
            OSG_WARN << "[PipelinePathTracing] BVH has " << badVisits
                     << " unreachable/duplicated nodes" << std::endl;
        if (maxDepth > 60)
            OSG_WARN << "[PipelinePathTracing] BVH depth " << maxDepth
                     << " exceeds the 64-entry GLSL traversal stack" << std::endl;
        if (maxTri >= packedTris)
            OSG_WARN << "[PipelinePathTracing] BVH leaf references triangle " << maxTri
                     << " beyond packed count " << packedTris << std::endl;
    }

    triData.reserve(packedTris * 12); normData.reserve(packedTris * 12); uvData.reserve(packedTris * 12);
    std::vector<int> lightTriIndices;   // sorted-space triangle indices of the lights
    for (int i = 0; i < packedTris; ++i)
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

        uvData.push_back(t.uv0.x()); uvData.push_back(t.uv0.y()); uvData.push_back(0.0f); uvData.push_back(0.0f);
        uvData.push_back(t.uv1.x()); uvData.push_back(t.uv1.y()); uvData.push_back(0.0f); uvData.push_back(0.0f);
        uvData.push_back(t.uv2.x()); uvData.push_back(t.uv2.y()); uvData.push_back(0.0f); uvData.push_back(0.0f);
    }

    matData.reserve(_numMaterials * 12);
    for (size_t i = 0; i < mats.size(); ++i)
    {
        matData.push_back(mats[i].albedo.x()); matData.push_back(mats[i].albedo.y());
        matData.push_back(mats[i].albedo.z()); matData.push_back(mats[i].roughness);
        matData.push_back(mats[i].radiance.x()); matData.push_back(mats[i].radiance.y());
        matData.push_back(mats[i].radiance.z()); matData.push_back(mats[i].metallic);
        // 3rd texel: diffuse texture placement in the atlas (scale 0 = no texture)
        matData.push_back(mats[i].texRect.x()); matData.push_back(mats[i].texRect.y());
        matData.push_back(mats[i].texRect.z()); matData.push_back(mats[i].texRect.w());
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
    updateTbo(_tboUVs.get(), uvData);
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
    _tboUVs = new osg::TextureBuffer; _tboUVs->setFilter(osg::Texture::MIN_FILTER, osg::Texture::NEAREST);
    _tboUVs->setFilter(osg::Texture::MAG_FILTER, osg::Texture::NEAREST);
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
    // The display divisor is a different quantity from the trace stages' reset
    // counter, so it gets its own name/object instead of overloading PTFrameCount
    _ptFrameCountDisplay = new osg::Uniform("PTSampleCount", 2);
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
    _traceStage0->applyTexture(_tboUVs.get(), "PTUVTex", 4);
    _traceStage0->applyTexture(_tboMats.get(), "PTMatTex", 5);
    _traceStage0->applyTexture(_tboLights.get(), "PTLightTex", 6);
    _traceStage1->applyTexture(_tboNodes.get(), "PTNodeTex", 1);
    _traceStage1->applyTexture(_tboTris.get(), "PTTriTex", 2);
    _traceStage1->applyTexture(_tboNorms.get(), "PTNormTex", 3);
    _traceStage1->applyTexture(_tboUVs.get(), "PTUVTex", 4);
    _traceStage1->applyTexture(_tboMats.get(), "PTMatTex", 5);
    _traceStage1->applyTexture(_tboLights.get(), "PTLightTex", 6);
    if (_atlasTexture.valid())
    {
        _traceStage0->applyTexture(_atlasTexture.get(), "PTTexAtlas", 7);
        _traceStage1->applyTexture(_atlasTexture.get(), "PTTexAtlas", 7);
    }
    _displayStage->applyTexture(accum1, "AccumBuffer", 0);

    applyCommonUniforms(_traceStage0.get(), false);
    applyCommonUniforms(_traceStage1.get(), false);
    applyCommonUniforms(_displayStage.get(), true);

    // OIDN real-time denoising (optional dependency): the display stage reads both the
    // raw accumulation and the denoised snapshot of the previous frame; a pre-draw
    // callback uploads/queues snapshots on the render thread while a CPU worker denoises.
    // Without VERSE_PT_DENOISER (no OIDN, or a GLES build) nothing here is created:
    // the display shader's PTDenoiseEnabled uniform then stays at its default 0 and
    // the plain progressive
    // average of the accumulation is shown, exactly as before
    _stageW = w; _stageH = h;
#ifdef VERSE_PT_DENOISER
    _ptDenoiseEnabled = new osg::Uniform("PTDenoiseEnabled", 0.0f);
    _displayStage->applyUniform(_ptDenoiseEnabled.get());
    _denoiseTexture = new osg::Texture2D;
    _denoiseTexture->setInternalFormat(GL_RGB32F_ARB);
    // The denoised snapshot has the stage dimensions (e.g. 2560x1600): keep it NPOT,
    // OSG's default resize hint would scale it to a power-of-two square, destroying
    // the aspect ratio of the shown image
    _denoiseTexture->setResizeNonPowerOfTwoHint(false);
    _denoiseTexture->setFilter(osg::Texture::MIN_FILTER, osg::Texture::LINEAR);
    _denoiseTexture->setFilter(osg::Texture::MAG_FILTER, osg::Texture::LINEAR);
    _denoiseTexture->setWrap(osg::Texture::WRAP_S, osg::Texture::CLAMP_TO_EDGE);
    _denoiseTexture->setWrap(osg::Texture::WRAP_T, osg::Texture::CLAMP_TO_EDGE);
    _displayStage->applyTexture(_denoiseTexture.get(), "DenoisedBuffer", 1);
    if (initDenoiser() && _denoiseEnabled)
        _displayStage->camera->setPreDrawCallback(new PathTracingDenoiseCallback(this));
#endif  // VERSE_PT_DENOISER

    _updater = new PathTracingUpdater(this, view->getCamera());
    view->getCamera()->addUpdateCallback(_updater.get());

    // The path tracer presents its own full-screen image and never rasterizes the scene:
    // skip the deferred-callback / depth-blit / projection-clamp machinery that the
    // standard pipeline installs on the forward pass (it would only log warnings here)
    _deferredMachineryEnabled = false;
    applyStagesToView(view, forwardMask);

    // The compatibility forward camera is a clone of the main camera and inherits the
    // updater callback. Remove that copy: the frame-number guard above is the safety net,
    // but not running a redundant scene sync on every frame is cheaper and clearer
    osg::Camera* forwardCam = getForwardCamera();
    if (forwardCam && forwardCam != view->getCamera()) forwardCam->setUpdateCallback(NULL);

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

    // Denoising decision (all flags are consumed later in the same frame, before the
    // cull of the display stage): show the denoised snapshot only while the progressive
    // accumulation has not converged yet, then hand back to the raw average.
    // Without VERSE_PT_DENOISER the flags just stay false: the display shader's
    // PTDenoiseEnabled uniform is absent (default 0), so the raw average is shown
#ifdef VERSE_PT_DENOISER
    int totalSamples = _frameCount + 2;
    bool denoiseActive = (_oidn && _denoiseEnabled && _denoiseSampleLimit > 0);
    _denoiseShow = false; _denoiseUpload = false; _denoiseRequest = false;
    float dnWeight = 0.0f;
    if (denoiseActive)
    {
        if (totalSamples <= _denoiseSampleLimit) _denoiseRequest = true;
        bool fresh = false;
        { std::lock_guard<std::mutex> lk(_oidn->mutex); fresh = _oidn->hasResult; }
        if (fresh)
        {
            if (snapshotMatchesView())
            {
                // Blend the denoised snapshot out smoothly as the raw average converges:
                // a hard switch at the sample limit would pop between the smooth and the
                // noisy image. The snapshot is one frame old but the view is static then
                float t = (2.0f * _denoiseSampleLimit - totalSamples) / (float)_denoiseSampleLimit;
                dnWeight = (t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t));
                if (dnWeight > 0.0f) _denoiseShow = _denoiseUpload = true;
            }
            else
            {   // Stale snapshot from an older camera pose (denoising takes much longer
                // than a frame while dragging): showing it would make the image jump
                // back to the old view. Drop it and keep the raw progressive average
                std::lock_guard<std::mutex> lk(_oidn->mutex);
                _oidn->hasResult = false;
            }
        }
    }
    if (_ptDenoiseEnabled.valid()) _ptDenoiseEnabled->set(dnWeight);
#endif  // VERSE_PT_DENOISER
    _frameCount += 2;
}
