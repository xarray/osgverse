#include <algorithm>
#include <iostream>
#include <osg/io_utils>
#include <osg/BufferIndexBinding>
#include <osg/BufferObject>
#include <osg/GLExtensions>
#include <osg/RenderInfo>
#include <osgUtil/CullVisitor>
#include <parallel_radix_sort.h>
#include <thread>
#include <limits.h>
#include "Math.h"
#include "GaussianGeometry.h"
using namespace osgVerse;

#define GLOBAL_3DGS_INDEX 7
#ifndef GL_HALF_FLOAT
#   define GL_HALF_FLOAT 0x140B
#endif
#ifndef GL_HALF_FLOAT_OES
#   define GL_HALF_FLOAT_OES 0x8D61
#endif
typedef struct __GLsync* GLsync;
#if OSG_VERSION_LESS_OR_EQUAL(3, 3, 2)
#   ifndef GL_SYNC_GPU_COMMANDS_COMPLETE
#       define GL_SYNC_GPU_COMMANDS_COMPLETE 0x9117
#   endif
#   ifndef GL_SYNC_FLUSH_COMMANDS_BIT
#       define GL_SYNC_FLUSH_COMMANDS_BIT 0x00000001
#   endif
#   ifndef GL_ALREADY_SIGNALED
#       define GL_ALREADY_SIGNALED 0x911A
#   endif
#   ifndef GL_CONDITION_SATISFIED
#       define GL_CONDITION_SATISFIED 0x911C
#   endif
typedef unsigned long long GLuint64;  // not provided by OSG 3.2 GL headers
#endif

namespace
{
    // GL_SHADER_STORAGE_BUFFER_OFFSET_ALIGNMENT: NV is 32, but Moore is 128...
    static const size_t SSBO_ALIGNMENT = 128;

    static osg::Matrix transpose(const osg::Matrix& m)
    {
        return osg::Matrix(m(0, 0), m(1, 0), m(2, 0), m(3, 0), m(0, 1), m(1, 1), m(2, 1), m(3, 1),
                           m(0, 2), m(1, 2), m(2, 2), m(3, 2), m(0, 3), m(1, 3), m(2, 3), m(3, 3));
    }

    static std::pair<int, int> calculateTextureDim(int count)
    {
        int w = 1; while (w * w < count) w <<= 1;
        int h = 1; while (w * h < count) h <<= 1;
        return std::pair<int, int>(w, h);
    }

    // GLCore stores glVertexAttribDivisor() in the currently bound VAO. OSG applies
    // VertexAttribDivisor as a StateAttribute *before* Drawable::draw() binds the
    // geometry's VAO, so on core profiles it hits VAO 0 (GL_INVALID_OPERATION:
    // "Invalid VAO bound") or the previously drawn geometry's VAO. A draw callback
    // runs after the VAO is bound, so set the divisors there and reset them afterwards.
    // Same fix as in readerwriter/LoadSceneGLTF.cpp.
    class GaussianDivisorCallback : public osg::Drawable::DrawCallback
    {
    public:
        GaussianDivisorCallback() {}
        GaussianDivisorCallback(const GaussianDivisorCallback& rhs,
                                const osg::CopyOp& op = osg::CopyOp::SHALLOW_COPY)
            : osg::Drawable::DrawCallback(rhs, op), _slots(rhs._slots) {}
        META_Object(osgVerse, GaussianDivisorCallback)

        void addSlot(unsigned int slot) { _slots.push_back(slot); }

        virtual void drawImplementation(osg::RenderInfo& renderInfo,
                                        const osg::Drawable* drawable) const
        {
#if OSG_VERSION_GREATER_THAN(3, 3, 2)
            osg::State* state = renderInfo.getState();
            const osg::GLExtensions* ext = state ? state->get<osg::GLExtensions>() : NULL;
            if (ext && ext->glVertexAttribDivisor)
                for (size_t i = 0; i < _slots.size(); ++i)
                    ext->glVertexAttribDivisor(_slots[i], 1);
            drawable->drawImplementation(renderInfo);
            if (ext && ext->glVertexAttribDivisor)
                for (size_t i = 0; i < _slots.size(); ++i)
                    ext->glVertexAttribDivisor(_slots[i], 0);
#else
            // osg::GLExtensions is unavailable in OSG 3.2; resolve the entry point directly.
            typedef void (GL_APIENTRY *PFNGLVERTEXATTRIBDIVISORPROC)(GLuint index, GLuint divisor);
            PFNGLVERTEXATTRIBDIVISORPROC divisorFunc = NULL;
            osg::setGLExtensionFuncPtr(divisorFunc, "glVertexAttribDivisor", "glVertexAttribDivisorARB");
            if (divisorFunc)
                for (size_t i = 0; i < _slots.size(); ++i) divisorFunc(_slots[i], 1);
            drawable->drawImplementation(renderInfo);
            if (divisorFunc)
                for (size_t i = 0; i < _slots.size(); ++i) divisorFunc(_slots[i], 0);
#endif
        }
    protected:
        std::vector<unsigned int> _slots;
    };

    class GaussianUniformCallback : public osg::NodeCallback
    {
    public:
        virtual void operator()(osg::Node* node, osg::NodeVisitor* nv)
        {
            osgUtil::CullVisitor* cv = static_cast<osgUtil::CullVisitor*>(nv);
            if (cv && cv->getCurrentCamera())
            {
                osg::StateSet* ss = node->getOrCreateStateSet();
                osg::Uniform* invScreen = ss->getUniform("InvScreenResolution"), * nearFar = ss->getUniform("NearFarPlanes");
                if (!invScreen)
                {
                    invScreen = ss->getOrCreateUniform("InvScreenResolution", osg::Uniform::FLOAT_VEC2);
                    invScreen->setDataVariance(osg::Object::DYNAMIC);
                }
                if (!nearFar)
                {
                    nearFar = ss->getOrCreateUniform("NearFarPlanes", osg::Uniform::FLOAT_VEC2);
                    nearFar->setDataVariance(osg::Object::DYNAMIC);
                }

                const osg::Viewport* vp = cv->getCurrentCamera()->getViewport();
                if (vp) invScreen->set(osg::Vec2(1.0f / vp->width(), 1.0f / vp->height()));

                double fov = 0.0, aspect = 0.0, znear = 0.0, zfar = 0.0;
                cv->getCurrentCamera()->getProjectionMatrixAsPerspective(fov, aspect, znear, zfar);
                nearFar->set(osg::Vec2(znear, zfar));
            }
            traverse(node, nv);
        }
    };

    struct TextureLookUpTable
    {
        template<typename T> static T* create(int w, int h, bool useVec3, bool useHalf)
        {
            osg::ref_ptr<T> tex = new T;  // TextureBuffer or Texture2D
            tex->setFilter(osg::Texture::MIN_FILTER, osg::Texture::NEAREST);
            tex->setFilter(osg::Texture::MAG_FILTER, osg::Texture::NEAREST);
            tex->setWrap(osg::Texture::WRAP_S, osg::Texture::MIRROR);
            tex->setWrap(osg::Texture::WRAP_T, osg::Texture::MIRROR);

            GLenum pf = (useVec3 ? GL_RGB : GL_RGBA);
#if defined(OSG_GLES2_AVAILABLE)
            // WebGL1 accepts only unsized formats; OES_texture_float supplies the float type.
            GLenum tf = pf;
            GLenum dataType = useHalf ? GL_HALF_FLOAT_OES : GL_FLOAT;
#else
            GLenum tf = (useVec3 ? (useHalf ? GL_RGB16F_ARB : GL_RGB32F_ARB)
                                 : (useHalf ? GL_RGBA16F_ARB : GL_RGBA32F_ARB));
            GLenum dataType = useHalf ? GL_HALF_FLOAT : GL_FLOAT;
#endif
            osg::ref_ptr<osg::Image> image = new osg::Image;
            image->allocateImage(w, h, 1, pf, dataType);
            image->setInternalTextureFormat(tf); tex->setImage(image.get());
            return tex.release();
        }

        template<typename T> static T* createIndex(int w, int h, osg::UIntArray* ref)
        {
            osg::ref_ptr<T> tex = new T;  // TextureBuffer or Texture2D
            tex->setFilter(osg::Texture::MIN_FILTER, osg::Texture::NEAREST);
            tex->setFilter(osg::Texture::MAG_FILTER, osg::Texture::NEAREST);
            tex->setWrap(osg::Texture::WRAP_S, osg::Texture::MIRROR);
            tex->setWrap(osg::Texture::WRAP_T, osg::Texture::MIRROR);

            osg::ref_ptr<osg::Image> image = new osg::Image;
#if !defined(VERSE_ENABLE_MTT) && !defined(OSG_GLES2_AVAILABLE) && !defined(OSG_GLES3_AVAILABLE)
            image->allocateImage(w, h, 1, GL_LUMINANCE, GL_UNSIGNED_INT);
            image->setInternalTextureFormat(GL_LUMINANCE32UI_EXT);
#else
            image->allocateImage(w, h, 1, GL_RED, GL_UNSIGNED_INT);
            image->setInternalTextureFormat(GL_R32UI);
#endif
            tex->setUserData(ref); tex->setImage(image.get()); return tex.release();
        }

        template<typename T> static osg::Image* getLayer(T* tex, int layer, bool asVec3, bool asHalf)
        {
            if (tex)
            {
                osg::Image* image = tex->getImage(0);
                bool useVec3 = (image->getPixelFormat() == GL_RGB);
                bool useHalf = (image->getDataType() == GL_HALF_FLOAT);
                if (asVec3 == useVec3 && asHalf == useHalf) return image;
            }
            OSG_WARN << "[GaussianGeometry] Failed to get lookup table: " << layer << "\n";
            return NULL;
        }

        static void setLayerData(osg::Image* image, const void* src, int elemSize, int num)
        {
            if (!image) return; else if (!image->data()) return; else image->dirty();
            if (num < (image->s() * image->t())) memcpy(image->data(), src, elemSize * num);
            else { OSG_WARN << "[GaussianGeometry] Failed to set lookup table\n"; }
        }

        template<typename T> static osg::Vec3* getFloat3(T* t, int d)
        { osg::Image* im = getLayer(t, d, true, false); return im ? (osg::Vec3*)im->data() : NULL; }
        template<typename T> static osg::Vec4* getFloat4(T* t, int d)
        { osg::Image* im = getLayer(t, d, false, false); return im ? (osg::Vec4*)im->data() : NULL; }
#if OSG_VERSION_GREATER_THAN(3, 1, 9)
        template<typename T> static osg::Vec3us* getHalf3(T* t, int d)
        { osg::Image* im = getLayer(t, d, true, true); return im ? (osg::Vec3us*)im->data() : NULL; }
        template<typename T> static osg::Vec4us* getHalf4(T* t, int d)
        { osg::Image* im = getLayer(t, d, false, true); return im ? (osg::Vec4us*)im->data() : NULL; }
#endif

        template<typename T> static void setFloat3(T* t, int d, const std::vector<osg::Vec3>* ptr, size_t s)
        { if (!ptr->empty()) setLayerData(getLayer(t, d, true, false), &(*ptr)[0], sizeof(osg::Vec3), s); }
        template<typename T> static void setFloat4(T* t, int d, const std::vector<osg::Vec4>* ptr, size_t s)
        { if (!ptr->empty()) setLayerData(getLayer(t, d, false, false), &(*ptr)[0], sizeof(osg::Vec4), s); }
#if OSG_VERSION_GREATER_THAN(3, 1, 9)
        template<typename T> static void setHalf3(T* t, int d, const std::vector<osg::Vec3us>* ptr, size_t s)
        { if (!ptr->empty()) setLayerData(getLayer(t, d, true, true), &(*ptr)[0], sizeof(osg::Vec3us), s); }
        template<typename T> static void setHalf4(T* t, int d, const std::vector<osg::Vec4us>* ptr, size_t s)
        { if (!ptr->empty()) setLayerData(getLayer(t, d, false, true), &(*ptr)[0], sizeof(osg::Vec4us), s); }
#endif
    };
}

GaussianGeometry::GaussianGeometry(RenderMethod m)
:   osg::Geometry(), _method(m), _degrees(0), _numSplats(0)
{
    setUseDisplayList(false); setUseVertexBufferObjects(true);
    if (_method == INSTANCING)
    {
        _coreBuffer = new osg::FloatArray;
        _coreAttrBuffer = new osg::UShortArray;
        _shcoefBuffer = new osg::UShortArray;
    }
}

GaussianGeometry::GaussianGeometry(const GaussianGeometry& copy, const osg::CopyOp& copyop)
:   osg::Geometry(copy, copyop), _preDataMap(copy._preDataMap), _preDataMap2(copy._preDataMap2),
    _coreBuffer(copy._coreBuffer), _coreAttrBuffer(copy._coreAttrBuffer), _shcoefBuffer(copy._shcoefBuffer),
    _method(copy._method), _degrees(copy._degrees), _numSplats(copy._numSplats)
{
    for (int i = 0; i < 4; ++i) _coreTex[i] = copy._coreTex[i];
#if defined(OSG_GLES2_AVAILABLE)
    _sortIndices = copy._sortIndices; _gpuIndices = copy._gpuIndices;
#endif
}

#if defined(OSG_GLES2_AVAILABLE)
void GaussianGeometry::syncGpuIndices()
{
    if (!_sortIndices.valid() || !_gpuIndices.valid()) return;
    size_t count = _sortIndices->size();
    if (_gpuIndices->size() != count) _gpuIndices->resize(count);
    for (size_t i = 0; i < count; ++i)
        (*_gpuIndices)[i] = (float)(*_sortIndices)[i];
    _gpuIndices->dirty();
}
#endif

osg::Program* GaussianGeometry::createProgram(osg::Shader* vs, osg::Shader* gs, osg::Shader* fs, RenderMethod m)
{
    osg::Program* program = new osg::Program;
    program->addShader(vs); program->addShader(fs);
    if (m == GEOMETRY_SHADER)
    {
        program->addShader(gs);
        program->setParameter(GL_GEOMETRY_VERTICES_OUT_EXT, 4);
        program->setParameter(GL_GEOMETRY_INPUT_TYPE_EXT, GL_POINTS);
        program->setParameter(GL_GEOMETRY_OUTPUT_TYPE_EXT, GL_TRIANGLE_STRIP);
        program->addBindAttribLocation("osg_Covariance0", 1);
        program->addBindAttribLocation("osg_Covariance1", 2);
        program->addBindAttribLocation("osg_CustomData", 3);
        program->addBindAttribLocation("osg_R_SH0", 4);
        program->addBindAttribLocation("osg_G_SH0", 5);
        program->addBindAttribLocation("osg_B_SH0", 6);
        program->addBindAttribLocation("osg_R_SH1", 7);
        program->addBindAttribLocation("osg_G_SH1", 8);
        program->addBindAttribLocation("osg_B_SH1", 9);
        program->addBindAttribLocation("osg_R_SH2", 10);
        program->addBindAttribLocation("osg_G_SH2", 11);
        program->addBindAttribLocation("osg_B_SH2", 12);
        program->addBindAttribLocation("osg_R_SH3", 13);
        program->addBindAttribLocation("osg_G_SH3", 14);
        program->addBindAttribLocation("osg_B_SH3", 15);
    }
    else
        program->addBindAttribLocation("osg_UserIndex", GLOBAL_3DGS_INDEX);
    return program;
}

void GaussianGeometry::checkShaderFlag()
{
#if OSG_VERSION_GREATER_THAN(3, 3, 6)
    if (_degrees > 0 && _method != INSTANCING_TEXTURE && _method != INSTANCING_TEX2D)
        getOrCreateStateSet()->setDefine("FULL_SH");
    else getOrCreateStateSet()->removeDefine("FULL_SH");

    if (_method != GEOMETRY_SHADER)
    {
        getOrCreateStateSet()->setDefine("USE_INSTANCING");
        if (_method == INSTANCING_TEXTURE) getOrCreateStateSet()->setDefine("USE_INSTANCING_TEX");
        if (_method == INSTANCING_TEX2D) getOrCreateStateSet()->setDefine("USE_INSTANCING_TEX2D");
    }
    else
    {
        getOrCreateStateSet()->removeDefine("USE_INSTANCING");
        getOrCreateStateSet()->removeDefine("USE_INSTANCING_TEX");
        getOrCreateStateSet()->removeDefine("USE_INSTANCING_TEX2D");
    }
#endif
}

void GaussianGeometry::setColorParameters(const std::vector<osg::Vec4>& src)
{
    int unit = (_method == INSTANCING_TEXTURE || _method == INSTANCING_TEX2D) ? 4 : 0;
    osg::ref_ptr<osg::Texture> paramTex; osg::StateSet* ss = getOrCreateStateSet();
    if (src.empty())
    {
        ss->removeTextureAttribute(unit, osg::StateAttribute::TEXTURE);
#if OSG_VERSION_GREATER_THAN(3, 3, 6)
        ss->removeDefine("CUSTOMIZED_TEX");
#endif
    }

    if (_method != GEOMETRY_SHADER)
    {
        std::pair<int, int> res = calculateTextureDim(_numSplats);
        if (_method == INSTANCING_TEX2D)
            paramTex = TextureLookUpTable::create<osg::Texture2D>(res.first, res.second, false, false);
#if OSG_VERSION_GREATER_THAN(3, 1, 9)
        else
            paramTex = TextureLookUpTable::create<osg::TextureBuffer>(res.first, res.second, false, false);
#endif

        ss->setTextureAttribute(unit, paramTex.get());
        ss->getOrCreateUniform("ParamTexture", osg::Uniform::INT)->set(unit);
#if OSG_VERSION_GREATER_THAN(3, 3, 6)
        ss->setDefine("CUSTOMIZED_TEX");
#endif
        TextureLookUpTable::setFloat4(paramTex.get(), 0, &src, src.size());
    }
    else
    {
        osg::ref_ptr<osg::Vec4Array> custom = new osg::Vec4Array;
        custom->assign(src.begin(), src.end()); custom->resize(_numSplats);
        setVertexAttribArray(3, custom.get()); setVertexAttribNormalize(3, false);
        setVertexAttribBinding(3, osg::Geometry::BIND_PER_VERTEX);
    }
}

osg::Vec4* GaussianGeometry::getColorParameters(bool dirty)
{
    if (_method != GEOMETRY_SHADER)
    {
        int unit = (_method == INSTANCING_TEXTURE || _method == INSTANCING_TEX2D) ? 4 : 0;
        osg::StateSet* ss = getOrCreateStateSet(); osg::Texture* param = NULL;
        param = static_cast<osg::Texture*>(ss->getTextureAttribute(unit, osg::StateAttribute::TEXTURE));
        if (dirty && param && param->getNumImages() > 0) param->getImage(0)->dirty();
        return param ? TextureLookUpTable::getFloat4(param, 0) : NULL;
    }
    else
    {
        osg::Array* custom = getVertexAttribArray(3); if (!custom) return NULL;
        if (dirty) custom->dirty(); return (osg::Vec4*)custom->getDataPointer();
    }
}

#define GET_POS4(v) osg::Vec4* v = const_cast<GaussianGeometry*>(this)->getPosition4();
osg::BoundingBox GaussianGeometry::getBounding(osg::Vec4* va) const
{
    osg::BoundingBox bbox;
    for (size_t i = 0; i < _numSplats; ++i)
    { const osg::Vec4& v = va[i]; bbox.expandBy(osg::Vec3(v[0], v[1], v[2])); }
    return bbox;
}

#if OSG_MIN_VERSION_REQUIRED(3, 3, 2)
osg::BoundingSphere GaussianGeometry::computeBound() const
{
    if (_method != GEOMETRY_SHADER) { GET_POS4(v); return getBounding(v); }
    return osg::Geometry::computeBound();
}

osg::BoundingBox GaussianGeometry::computeBoundingBox() const
{
    if (_method != GEOMETRY_SHADER) { GET_POS4(v); return getBounding(v); }
    return osg::Geometry::computeBoundingBox();
}
#else
osg::BoundingBox GaussianGeometry::computeBound() const
{
    if (_method != GEOMETRY_SHADER) { GET_POS4(v); return getBounding(v); }
    return osg::Geometry::computeBound();
}
#endif

osg::NodeCallback* GaussianGeometry::createUniformCallback()
{ return new GaussianUniformCallback; }

bool GaussianGeometry::finalize(int vOffset, int vCount)
{
    osg::StateSet* ss = getOrCreateStateSet();
    if (_method != GEOMETRY_SHADER)
    {
        if (vOffset > 0)
        {
            if (vCount < 0) vCount = 0; else if (_numSplats < vCount) vCount = _numSplats;
            if (_numSplats <= vOffset + vCount) vOffset = _numSplats - vCount;
            
            for (auto itr = _preDataMap.begin(); itr != _preDataMap.end(); ++itr)
            { std::vector<osg::Vec4>& d = itr->second; d.erase(d.begin(), d.begin() + vOffset); }
            for (auto itr = _preDataMap2.begin(); itr != _preDataMap2.end(); ++itr)
            { std::vector<osg::Vec3>& d = itr->second; d.erase(d.begin(), d.begin() + vOffset); }
        }
        if (vCount > 0 && vCount < _numSplats) _numSplats = vCount;
    }
    else
    {
        // FIXME: geometry shader case for vOffset & vCount?
        OSG_WARN << "[GaussianGeometry] Geometry-shader mode doesn't support setting vertex offset & count, "
                 << "which means it will render abnormally at present with LCC2 format" << std::endl;
    }

    std::pair<int, int> res = calculateTextureDim(_numSplats);
    OSG_INFO << "[GaussianGeometry] Create " << getName() << " with " << _numSplats << " splats ("
             << res.first << " x " << res.second << ")\n";

    if (_method != GEOMETRY_SHADER)
    {
        if (_method == INSTANCING_TEX2D)
            ss->addUniform(new osg::Uniform("TextureSize", osg::Vec2(res.first, res.second)));

        // Apply core attributes
        size_t blockSize = _numSplats * sizeof(osg::Vec4);
        blockSize = ((blockSize + SSBO_ALIGNMENT - 1) / SSBO_ALIGNMENT) * SSBO_ALIGNMENT;
        if (_coreBuffer.valid())
        {
#if OSG_VERSION_GREATER_THAN(3, 3, 3)
            osg::ShaderStorageBufferObject* ssbo = new osg::ShaderStorageBufferObject; ssbo->setUsage(GL_STATIC_DRAW);
            _coreBuffer->resize(blockSize / sizeof(float), 0.0f); _coreBuffer->setBufferObject(ssbo);
#if OSG_VERSION_GREATER_THAN(3, 5, 9)
            ss->setAttributeAndModes(new osg::ShaderStorageBufferBinding(0, _coreBuffer.get(), 0, blockSize));
#else
            ss->setAttributeAndModes(new osg::ShaderStorageBufferBinding(0, ssbo, 0, blockSize));
#endif

            if (_coreAttrBuffer.valid())
            {
                blockSize = _numSplats * sizeof(short) * 4;  // half4
                blockSize = ((blockSize + SSBO_ALIGNMENT - 1) / SSBO_ALIGNMENT) * SSBO_ALIGNMENT;
                ssbo = new osg::ShaderStorageBufferObject; ssbo->setUsage(GL_STATIC_DRAW);
                _coreAttrBuffer->resize(blockSize * 3 / sizeof(short), 0); _coreAttrBuffer->setBufferObject(ssbo);
#if OSG_VERSION_GREATER_THAN(3, 5, 9)
                ss->setAttributeAndModes(new osg::ShaderStorageBufferBinding(1, _coreAttrBuffer.get(), 0, blockSize));
                ss->setAttributeAndModes(new osg::ShaderStorageBufferBinding(2, _coreAttrBuffer.get(), blockSize, blockSize * 2));
                ss->setAttributeAndModes(new osg::ShaderStorageBufferBinding(3, _coreAttrBuffer.get(), blockSize * 2, blockSize * 3));
#else
                ss->setAttributeAndModes(new osg::ShaderStorageBufferBinding(1, ssbo, 0, blockSize));
                ss->setAttributeAndModes(new osg::ShaderStorageBufferBinding(2, ssbo, blockSize, blockSize * 2));
                ss->setAttributeAndModes(new osg::ShaderStorageBufferBinding(3, ssbo, blockSize * 2, blockSize * 3));
#endif
            }
#endif
        }
        else if (!_coreTex[0])
        {
            for (int i = 0; i < 4; ++i)
            {
                if (_method == INSTANCING_TEX2D)
                    _coreTex[i] = TextureLookUpTable::create<osg::Texture2D>(res.first, res.second, false, false);
#if OSG_VERSION_GREATER_THAN(3, 1, 9)
                else if (_method == INSTANCING_TEXTURE)
                    _coreTex[i] = TextureLookUpTable::create<osg::TextureBuffer>(res.first, res.second, false, false);
#endif
                ss->setTextureAttribute(i, _coreTex[i].get());
                ss->addUniform(new osg::Uniform(("CoreTexture" + std::to_string(i)).c_str(), i));
            }
        }

        size_t total = 0; char* ptr = _coreBuffer.valid() ? (char*)_coreBuffer->getDataPointer() : NULL;
        char* ptr2 = _coreAttrBuffer.valid() ? (char*)_coreAttrBuffer->getDataPointer() : NULL;
        for (int i = 0; i < 4; ++i)
        {
            std::vector<osg::Vec4>& src = _preDataMap["Layer" + std::to_string(i)];
            if (i == 0 && _coreBuffer.valid())
                { memcpy(ptr + total, src.data(), _numSplats * sizeof(osg::Vec4)); }
            else if (_coreAttrBuffer.valid())
            {
                std::vector<unsigned short> halfSrc; HalfFloat::convert<osg::Vec4>(src.data(), _numSplats, halfSrc);
                memcpy(ptr2 + total, halfSrc.data(), halfSrc.size() * sizeof(short)); total += blockSize;
            }
            else
                TextureLookUpTable::setFloat4(_coreTex[i].get(), i, &src, _numSplats);
        }
        _preDataMap.clear();  // clear host prepared data

        // Apply shcoef attributes
        size_t shDataSize = _preDataMap2.size();
        // The SH SSBO (binding 4) is only allocated for the INSTANCING method (see the
        // constructor); the texture methods carry no SH at all. Upload whenever the reader
        // supplied any band (3 layers = degree 1, 7 = degree 2, 15 = degree 3): the buffer is
        // zero-filled, so absent higher bands read as 0 against the shader fixed 15-entry layout.
        bool noSH = (_method == INSTANCING_TEXTURE || _method == INSTANCING_TEX2D);
        if (_degrees > 0 && shDataSize >= 3 && !noSH && _shcoefBuffer.valid())
        {
            size_t blockSize = _numSplats * sizeof(short) * 60;  // rgb4 * 15
            blockSize = ((blockSize + SSBO_ALIGNMENT - 1) / SSBO_ALIGNMENT) * SSBO_ALIGNMENT;
            if (_shcoefBuffer.valid())
            {
#if OSG_VERSION_GREATER_THAN(3, 3, 3)
                osg::ShaderStorageBufferObject* ssbo = new osg::ShaderStorageBufferObject; ssbo->setUsage(GL_STATIC_DRAW);
                _shcoefBuffer->resize(blockSize / sizeof(short), 0); _shcoefBuffer->setBufferObject(ssbo);
#if OSG_VERSION_GREATER_THAN(3, 5, 9)
                ss->setAttributeAndModes(new osg::ShaderStorageBufferBinding(4, _shcoefBuffer.get(), 0, blockSize));
#else
                ss->setAttributeAndModes(new osg::ShaderStorageBufferBinding(4, ssbo, 0, blockSize));
#endif
#endif
            }

            ptr = _shcoefBuffer.valid() ? (char*)_shcoefBuffer->getDataPointer() : NULL;
            for (size_t i = 0; i < shDataSize; ++i)
            {
                std::vector<osg::Vec3>& src = _preDataMap2["Layer" + std::to_string(i + 1)];
                if (_shcoefBuffer.valid())
                {
                    unsigned short* ptrU = (unsigned short*)ptr;
                    for (size_t j = 0; j < _numSplats; ++j)
                    {
                        size_t idx = (j * 15 + i) * 4; osg::Vec4 vec(src[j], 0.0f);
                        for (int k = 0; k < 3; ++k) { HalfFloat h(vec[k]); *(ptrU + idx + k) = h.x; }
                    }
                }
            }
        }
        _preDataMap2.clear();  // clear host prepared data

        // Create default quad and instanced primitive set
        osg::ref_ptr<osg::Vec3Array> quad = new osg::Vec3Array(4);
        (*quad)[0].set(1.0f, 1.0f, 0.0f); (*quad)[1].set(-1.0f, 1.0f, 0.0f);
        (*quad)[2].set(1.0f, -1.0f, 0.0f); (*quad)[3].set(-1.0f, -1.0f, 0.0f);
        setVertexArray(quad.get());

        osg::ref_ptr<osg::DrawElementsUShort> de = new osg::DrawElementsUShort(GL_TRIANGLES);
        de->push_back(0); de->push_back(1); de->push_back(2);
        de->push_back(1); de->push_back(3); de->push_back(2);
        de->setNumInstances(_numSplats);

        // Add an index array for sorting
#if defined(OSG_GLES2_AVAILABLE)
        // GLES2/WebGL1 has no integer vertex attributes: keep uint indices on the CPU for
        // sorting and mirror them into a float attribute which the vertex shader reads.
        _sortIndices = new osg::UIntArray(_numSplats);
        _gpuIndices = new osg::FloatArray(_numSplats);
        for (int i = 0; i < _numSplats; ++i)
        {
            (*_sortIndices)[i] = i;
            (*_gpuIndices)[i] = (float)i;
        }
        setVertexAttribArray(GLOBAL_3DGS_INDEX, _gpuIndices.get());
        setVertexAttribNormalize(GLOBAL_3DGS_INDEX, GL_FALSE);
        setVertexAttribBinding(GLOBAL_3DGS_INDEX, osg::Geometry::BIND_PER_VERTEX);
#else
        osg::ref_ptr<osg::UIntArray> indices = new osg::UIntArray(_numSplats);
        for (int i = 0; i < _numSplats; ++i) (*indices)[i] = i;
        setVertexAttribArray(GLOBAL_3DGS_INDEX, indices);
        setVertexAttribNormalize(GLOBAL_3DGS_INDEX, GL_FALSE);
        setVertexAttribBinding(GLOBAL_3DGS_INDEX, osg::Geometry::BIND_PER_VERTEX);
        if (indices->getVertexBufferObject()) indices->getVertexBufferObject()->setUsage(GL_DYNAMIC_DRAW);
#endif
#if OSG_VERSION_GREATER_THAN(3, 3, 3)
#if !defined(OSG_GLES2_AVAILABLE)
        indices->setPreserveDataType(true);  // force using glVertexAttribIPointer in osg/VertexArrayState
#endif
        // Every geometry uses the same single slot, so share one callback instance:
        // the callback is read-only during draw (GL calls act on the currently bound
        // VAO), safe to share across geometries and rendering contexts.
        static osg::ref_ptr<GaussianDivisorCallback> s_sharedDivisorCB;
        if (!s_sharedDivisorCB.valid())
        {
            s_sharedDivisorCB = new GaussianDivisorCallback;
            s_sharedDivisorCB->addSlot(GLOBAL_3DGS_INDEX);
        }
        setDrawCallback(s_sharedDivisorCB.get());
#endif
        return addPrimitiveSet(de.get());
    }
    else
    {
        osg::ref_ptr<osg::DrawElementsUInt> de = new osg::DrawElementsUInt(GL_POINTS);
        for (size_t i = 0; i < _numSplats; ++i) de->push_back(i);
        return addPrimitiveSet(de.get());
    }
}

std::vector<osg::ref_ptr<osgVerse::GaussianGeometry>> GaussianGeometry::divideByCluster(int vOffset, int vCount)
{
    if (vOffset > 0)
    {
        if (vCount < 0) vCount = 0; else if (_numSplats < vCount) vCount = _numSplats;
        if (_numSplats <= vOffset + vCount) vOffset = _numSplats - vCount;
    }
    int off = vOffset, cnt = (vCount > 0 && vCount < _numSplats) ? vCount : _numSplats;

    // Collect positions and use comination of K-Means and HDBScan to cluster
    const std::vector<osg::Vec4>& layer0 = _preDataMap["Layer0"];
    std::vector<osg::Vec3> pos(cnt), kmCenters;
    for (int i = 0; i < cnt; ++i)
    {
        const osg::Vec4& v = layer0[off + i];
        pos[i] = osg::Vec3(v[0], v[1], v[2]);
    }

    struct PartInfo { std::vector<unsigned int> indices; osg::BoundingBox bbox; osg::Vec3 anchor; };
    struct GroupInfo { std::vector<unsigned int> indices; osg::BoundingBox bbox; };
    std::vector<unsigned int> kmIndices = createKMeansCluster(pos, osg::minimum(cnt / 10, 100), kmCenters);
    
    // Get KMeans parts of input points
    std::map<int, PartInfo> partMap; float minRadius = FLT_MAX;
    for (size_t i = 0; i < kmIndices.size(); ++i)
    {
        PartInfo& part = partMap[kmIndices[i]];
        part.indices.push_back(i); part.bbox.expandBy(pos[i]);
        part.anchor = kmCenters[kmIndices[i]];
    }
    for (std::map<int, PartInfo>::iterator it = partMap.begin(); it != partMap.end(); ++it)
    { float r = it->second.bbox.radius(); if (r < minRadius) minRadius = r; }

    std::vector<int> labels;
    {
        HDBScanCluster hdbscan(kmCenters);
        unsigned int num = hdbscan.execute(2, minRadius * 2, HDBScanCluster::Euclidean);
        if (num < 2) return {}; else hdbscan.getLabels(labels);
    }

    // Get HDBScan groups of KMeans parts
    std::map<int, GroupInfo> subGroupMap; std::vector<GroupInfo> subGroups;
    for (size_t i = 0; i < labels.size(); ++i)
    {
        GroupInfo& gr = subGroupMap[labels[i]];
        gr.indices.push_back(i); gr.bbox.expandBy(partMap[i].bbox);
    }
    for (std::map<int, GroupInfo>::iterator it = subGroupMap.begin();
         it != subGroupMap.end(); ++it) subGroups.push_back(it->second);

    // Check to see if result part is really isolated
    std::map<size_t, int> groupMap; int currentGroup = 0;
    for (size_t i = 0; i < subGroups.size(); ++i)
    {
        std::set<int> mergeGroups; GroupInfo& gA = subGroups[i];
        for (size_t j = 0; j < i; ++j)
        {
            GroupInfo& gB = subGroups[j];
            if (gA.bbox.intersects(gB.bbox)) mergeGroups.insert(groupMap[j]);
        }

        if (!mergeGroups.empty())
        {
            int targetGroup = *mergeGroups.begin(); groupMap[i] = targetGroup;
            if (mergeGroups.size() > 1)
            {
                for (auto& pair : groupMap)
                {
                    if (mergeGroups.find(pair.second) != mergeGroups.end())
                        pair.second = targetGroup;
                }
            }
        }
        else
            groupMap[i] = currentGroup++;
    }

    // Get final results and divide the geometry
    std::map<int, std::vector<size_t>> resultMap;
    for (auto& pair : groupMap) resultMap[pair.second].push_back(pair.first);
    if (resultMap.size() < 2) return {};
    OSG_NOTICE << "[GaussianGeometry] Find " << subGroups.size() << " chunks and finally divided into "
               << resultMap.size() << " sub-gaussians\n";

    std::vector<osg::ref_ptr<osgVerse::GaussianGeometry>> geomList;
    for (std::map<int, std::vector<size_t>>::iterator r = resultMap.begin();
         r != resultMap.end(); ++r)
    {
        osg::ref_ptr<osgVerse::GaussianGeometry> geom = new osgVerse::GaussianGeometry(_method);
        for (size_t i = 0; i < r->second.size(); ++i)
        {
            GroupInfo& gr = subGroups[r->second[i]];
            for (size_t j = 0; j < gr.indices.size(); ++j)
            {
                PartInfo& part = partMap[gr.indices[j]];
                for (size_t k = 0; k < part.indices.size(); ++k)
                {
                    unsigned int idx = off + part.indices[k];
                    for (auto itr = _preDataMap.begin(); itr != _preDataMap.end(); ++itr)
                    {
                        std::vector<osg::Vec4>& dst = geom->_preDataMap[itr->first];
                        const std::vector<osg::Vec4>& s = itr->second; dst.push_back(s[idx]);
                    }
                    for (auto itr = _preDataMap2.begin(); itr != _preDataMap2.end(); ++itr)
                    {
                        std::vector<osg::Vec3>& dst = geom->_preDataMap2[itr->first];
                        const std::vector<osg::Vec3>& s = itr->second; dst.push_back(s[idx]);
                    }
                }
            }
        }
        geom->_numSplats = geom->_preDataMap["Layer0"].size(); geom->setShDegrees(_degrees);
        geom->finalize(); geomList.push_back(geom);
    }
    return geomList;
}

void GaussianGeometry::setPosition(osg::Vec3Array* v)
{
    if (v) _numSplats = v->size(); else return;
    if (_method != GEOMETRY_SHADER)
    {
        std::vector<osg::Vec4>& dst = _preDataMap["Layer0"]; dst.resize(v->size());
        for (size_t i = 0; i < v->size(); ++i)
            dst[i] = osg::Vec4((*v)[i].x(), (*v)[i].y(), (*v)[i].z(), dst[i].a());
    }
    else
        setVertexArray(v);
}

void GaussianGeometry::setScaleAndRotation(osg::Vec3Array* vArray, osg::Vec4Array* qArray,
                                           osg::FloatArray* alphas)
{
    if (!vArray || !qArray) return; if (vArray->size() != qArray->size()) return;
    osg::ref_ptr<osg::Vec4Array> cov0 = new osg::Vec4Array(vArray->size());
    osg::ref_ptr<osg::Vec4Array> cov1 = new osg::Vec4Array(vArray->size());
    osg::ref_ptr<osg::Vec4Array> cov2 = new osg::Vec4Array(vArray->size());

    for (size_t i = 0; i < vArray->size(); ++i)
    {
        float a = (alphas == NULL) ? 1.0f : alphas->at(i);
        const osg::Vec3& scale = (*vArray)[i]; osg::Quat quat((*qArray)[i]);
        if (!quat.zeroRotation()) { double l = quat.length(); if (l > 0.0) quat = quat / l; }
        
#if false
        osg::Matrix R(quat), S = osg::Matrix::scale(scale);
        osg::Matrix cov = transpose(R) * S * S * R;
        (*cov0)[i] = osg::Vec4(cov(0, 0), cov(1, 0), cov(2, 0), a);
        (*cov1)[i] = osg::Vec4(cov(0, 1), cov(1, 1), cov(2, 1), 1.0f);
        (*cov2)[i] = osg::Vec4(cov(0, 2), cov(1, 2), cov(2, 2), 1.0f);
#else
        (*cov0)[i] = osg::Vec4(scale[0], scale[1], scale[2], a);
        if (_method != GEOMETRY_SHADER)
        {
            (*cov1)[i] = osg::Vec4(quat[0], quat[1], quat[2], 1.0f);
            (*cov2)[i] = osg::Vec4(quat[3], 1.0f, 1.0f, 1.0f);
        }
        else
            (*cov1)[i] = quat.asVec4();
#endif
    }

    if (_method != GEOMETRY_SHADER)
    {
        std::vector<osg::Vec4>& dst0 = _preDataMap["Layer0"]; dst0.resize(vArray->size());
        std::vector<osg::Vec4>& dst1 = _preDataMap["Layer1"]; dst1.resize(vArray->size());
        std::vector<osg::Vec4>& dst2 = _preDataMap["Layer2"]; dst2.resize(vArray->size());
        std::vector<osg::Vec4>& dst3 = _preDataMap["Layer3"]; dst3.resize(vArray->size());
        for (size_t i = 0; i < vArray->size(); ++i)
        {
            dst0[i].a() = (*cov0)[i].a();
            dst1[i] = osg::Vec4((*cov0)[i].x(), (*cov0)[i].y(), (*cov0)[i].z(), dst1[i].a());
            dst2[i] = osg::Vec4((*cov1)[i].x(), (*cov1)[i].y(), (*cov1)[i].z(), dst2[i].a());
            dst3[i] = osg::Vec4((*cov2)[i].x(), (*cov2)[i].y(), (*cov2)[i].z(), dst3[i].a());
        }
    }
    else
    {
        setVertexAttribArray(1, cov0.get()); setVertexAttribBinding(1, osg::Geometry::BIND_PER_VERTEX);
        setVertexAttribArray(2, cov1.get()); setVertexAttribBinding(2, osg::Geometry::BIND_PER_VERTEX);
        //setVertexAttribArray(3, cov2.get()); setVertexAttribBinding(3, osg::Geometry::BIND_PER_VERTEX);
    }
}

#define SET_SHCOEF_DATA(col, pos, i, v) \
    std::vector<osg::Vec3>& dst1 = _preDataMap2["Layer" + std::to_string(i * 4 + 1)]; dst1.resize(v->size()); \
    std::vector<osg::Vec3>& dst2 = _preDataMap2["Layer" + std::to_string(i * 4 + 2)]; dst2.resize(v->size()); \
    std::vector<osg::Vec3>& dst3 = _preDataMap2["Layer" + std::to_string(i * 4 + 3)]; dst3.resize(v->size()); \
    if (i == 0) { \
        std::vector<osg::Vec4>& dstR = _preDataMap["Layer" #col]; dstR.resize(v->size()); \
        for (size_t i = 0; i < v->size(); ++i) { \
            dstR[i][3] = (*v)[i].x(); dst1[i][pos] = (*v)[i].y(); dst2[i][pos] = (*v)[i].z(); dst3[i][pos] = (*v)[i].w(); \
        } \
    } else { \
        std::vector<osg::Vec3>& dst0 = _preDataMap2["Layer" + std::to_string(i * 4 + 0)]; dst0.resize(v->size()); \
        for (size_t i = 0; i < v->size(); ++i) { \
            dst0[i][pos] = (*v)[i].x(); dst1[i][pos] = (*v)[i].y(); dst2[i][pos] = (*v)[i].z(); dst3[i][pos] = (*v)[i].w(); \
        } }

void GaussianGeometry::setShRed(int i, osg::Vec4Array* v)
{
    if (_method != GEOMETRY_SHADER)
        { SET_SHCOEF_DATA(1, 0, i, v); }
    else
        { setVertexAttribArray(4 + i * 3, v); setVertexAttribBinding(4 + i * 3, osg::Geometry::BIND_PER_VERTEX); }
}

void GaussianGeometry::setShGreen(int i, osg::Vec4Array* v)
{
    if (_method != GEOMETRY_SHADER)
        { SET_SHCOEF_DATA(2, 1, i, v); }
    else
        { setVertexAttribArray(5 + i * 3, v); setVertexAttribBinding(5 + i * 3, osg::Geometry::BIND_PER_VERTEX); }
}

void GaussianGeometry::setShBlue(int i, osg::Vec4Array* v)
{
    if (_method != GEOMETRY_SHADER)
        { SET_SHCOEF_DATA(3, 2, i, v); }
    else
        { setVertexAttribArray(6 + i * 3, v); setVertexAttribBinding(6 + i * 3, osg::Geometry::BIND_PER_VERTEX); }
}

osg::Vec3* GaussianGeometry::getPosition3()
{
    if (_method != GEOMETRY_SHADER) return NULL;  // not supported
    else return (osg::Vec3*)getVertexArray()->getDataPointer();
}

osg::Vec4* GaussianGeometry::getPosition4()
{
    if (_method != GEOMETRY_SHADER)
    {
        if (!_preDataMap.empty())
        {
            std::vector<osg::Vec4>& dst = _preDataMap["Layer0"];
            if (!dst.empty()) return dst.data();
        }
        else if (_coreBuffer.valid())
            return (osg::Vec4*)_coreBuffer->getDataPointer();
        else if (_coreTex[0].valid())
            return TextureLookUpTable::getFloat4(_coreTex[0].get(), 0);
    }
    return NULL;
}

osg::ref_ptr<osg::Vec3Array> GaussianGeometry::getScale()
{
    osg::ref_ptr<osg::Vec3Array> v = new osg::Vec3Array(_numSplats);
    std::vector<osg::Vec4> tempV; osg::Vec4* ptr = NULL;
    if (_method != GEOMETRY_SHADER)
    {
        if (!_preDataMap.empty())
        {
            std::vector<osg::Vec4>& dst = _preDataMap["Layer1"];
            if (!dst.empty()) ptr = dst.data();
        }
        else if (_coreAttrBuffer.valid())
        {
            unsigned short* raw = (unsigned short*)((char*)_coreAttrBuffer->getDataPointer());
            if (HalfFloat::convert<osg::Vec4>(raw, 4, _numSplats, tempV)) ptr = tempV.data();
        }
        else if (_coreTex[1].valid())
            ptr = TextureLookUpTable::getFloat4(_coreTex[1].get(), 0);
    }
    else
        ptr = (osg::Vec4*)getVertexAttribArray(1)->getDataPointer();
    if (!ptr) return NULL;

#pragma omp parallel for
    for (int i = 0; i < _numSplats; ++i)
    { const osg::Vec4& v0 = *(ptr + i); (*v)[i] = osg::Vec3(v0.x(), v0.y(), v0.z()); }
    return v;
}

osg::ref_ptr<osg::Vec4Array> GaussianGeometry::getRotation()
{
    osg::ref_ptr<osg::Vec4Array> v = new osg::Vec4Array(_numSplats);
    std::vector<osg::Vec4> tempV0, tempV1;
    osg::Vec4 *ptr0 = NULL, *ptr1 = NULL;  // ptr0 = (x, y, z), ptr1 = (w)
    if (_method != GEOMETRY_SHADER)
    {
        if (!_preDataMap.empty())
        {
            std::vector<osg::Vec4>& dst0 = _preDataMap["Layer2"];
            std::vector<osg::Vec4>& dst1 = _preDataMap["Layer3"];
            if (!dst0.empty()) ptr0 = dst0.data(); if (!dst1.empty()) ptr1 = dst1.data();
        }
        else if (_coreAttrBuffer.valid())
        {
            size_t blockSize = _numSplats * sizeof(short) * 4;
            blockSize = ((blockSize + SSBO_ALIGNMENT - 1) / SSBO_ALIGNMENT) * SSBO_ALIGNMENT;
            unsigned short* raw0 = (unsigned short*)((char*)_coreAttrBuffer->getDataPointer() + blockSize);
            unsigned short* raw1 = (unsigned short*)((char*)_coreAttrBuffer->getDataPointer() + blockSize * 2);
            if (HalfFloat::convert<osg::Vec4>(raw0, 4, _numSplats, tempV0)) ptr0 = tempV0.data();
            if (HalfFloat::convert<osg::Vec4>(raw1, 4, _numSplats, tempV1)) ptr1 = tempV1.data();
        }
        else if (_coreTex[2].valid() && _coreTex[3].valid())
        {
            ptr0 = TextureLookUpTable::getFloat4(_coreTex[2].get(), 0);
            ptr1 = TextureLookUpTable::getFloat4(_coreTex[3].get(), 0);
        }

        if (!ptr0 || !ptr1) return NULL;
#pragma omp parallel for
        for (int i = 0; i < _numSplats; ++i)
        {
            const osg::Vec4 &v0 = *(ptr0 + i), &v1 = *(ptr1 + i);
            (*v)[i] = osg::Vec4(v1.x(), v0.x(), v0.y(), v0.z());  // to fit GaussForge
        }
    }
    else
    {
        ptr0 = (osg::Vec4*)getVertexAttribArray(2)->getDataPointer();
        if (ptr0) v->assign(ptr0, ptr0 + _numSplats); else return NULL;
    }
    return v;
}

osg::ref_ptr<osg::FloatArray> GaussianGeometry::getAlpha()
{
    osg::ref_ptr<osg::FloatArray> v = new osg::FloatArray(_numSplats); osg::Vec4* ptr = NULL;
    if (_method != GEOMETRY_SHADER)
    {
        if (!_preDataMap.empty())
        {
            std::vector<osg::Vec4>& dst = _preDataMap["Layer0"];
            if (!dst.empty()) ptr = dst.data();
        }
        else if (_coreBuffer.valid())
            ptr = (osg::Vec4*)_coreBuffer->getDataPointer();
        else if (_coreTex[0].valid())
            ptr = TextureLookUpTable::getFloat4(_coreTex[0].get(), 0);
    }
    else
        ptr = (osg::Vec4*)getVertexAttribArray(1)->getDataPointer();
    if (!ptr) return NULL;

#pragma omp parallel for
    for (int i = 0; i < _numSplats; ++i) (*v)[i] = ptr[i].w();
    return v;
}

#define GET_SHCOEF_DATA(ra, col, pos, i) \
    const std::vector<osg::Vec3>& src1 = _preDataMap2["Layer" + std::to_string(i * 4 + 1)]; \
    const std::vector<osg::Vec3>& src2 = _preDataMap2["Layer" + std::to_string(i * 4 + 2)]; \
    const std::vector<osg::Vec3>& src3 = _preDataMap2["Layer" + std::to_string(i * 4 + 3)]; \
    if (i == 0) { \
        const std::vector<osg::Vec4>& srcR = _preDataMap["Layer" #col]; \
        ra = new osg::Vec4Array(srcR.size()); \
        for (size_t i = 0; i < srcR.size(); ++i) \
            (*ra)[i] = osg::Vec4(srcR[i][3], src1[i][pos], src2[i][pos], src3[i][pos]); \
    } else { \
        const std::vector<osg::Vec3>& src0 = _preDataMap2["Layer" + std::to_string(i * 4 + 0)]; \
        ra = new osg::Vec4Array(src0.size()); \
        for (size_t i = 0; i < src0.size(); ++i) \
            (*ra)[i] = osg::Vec4(src0[i][pos], src1[i][pos], src2[i][pos], src3[i][pos]); \
    }

osg::ref_ptr<osg::Vec4Array> GaussianGeometry::getShRed(int index)
{
    if (_method != GEOMETRY_SHADER)
    {
        osg::ref_ptr<osg::Vec4Array> ra; std::vector<osg::Vec4> tempV;
        if (!_preDataMap.empty())
            { GET_SHCOEF_DATA(ra, 1, 0, index); }
        else
        {
            ra = new osg::Vec4Array; ra->assign(_numSplats, osg::Vec4(0.0f, 0.0f, 0.0f, 0.0f));
            osg::Vec4* ptr = NULL;
            if (index == 0)
            {
                if (_coreAttrBuffer.valid())
                {
                    unsigned short* raw = (unsigned short*)((char*)_coreAttrBuffer->getDataPointer());
                    if (HalfFloat::convert<osg::Vec4>(raw, 4, _numSplats, tempV)) ptr = tempV.data();
                }
                else if (_coreTex[1].valid())
                    ptr = TextureLookUpTable::getFloat4(_coreTex[1].get(), 0); if (!ptr) return NULL;
#pragma omp parallel for
                for (int i = 0; i < _numSplats; ++i) (*ra)[i] = osg::Vec4(ptr[i].w(), 0.0f, 0.0f, 0.0f);
            }

            if (_shcoefBuffer.valid() && _shcoefBuffer->size() > 0)
            {   // Each splat owns 15 half4 entries and entry k is the k-th higher-band
                // coefficient with (R, G, B) stored in its xyz components
                const unsigned short* raw = (const unsigned short*)_shcoefBuffer->getDataPointer();
                int sh = index * 4 - 1, maxEntry = (int)(_shcoefBuffer->size() / 4 / 15);
#pragma omp parallel for
                for (int i = 0; i < _numSplats; ++i)
                {
                    osg::Vec4& v = (*ra)[i];
                    for (int k = 0; k < 4; ++k)
                    {
                        int entry = sh + k;
                        if (entry >= 0 && entry < 15 && i < maxEntry)
                            v[k] = HalfFloat(raw[(i * 15 + entry) * 4]).get();
                    }
                }
            }
        }
        return ra;
    }
    else
        return static_cast<osg::Vec4Array*>(getVertexAttribArray(4 + index * 3));
}

osg::ref_ptr<osg::Vec4Array> GaussianGeometry::getShGreen(int index)
{
    if (_method != GEOMETRY_SHADER)
    {
        osg::ref_ptr<osg::Vec4Array> ra; std::vector<osg::Vec4> tempV;
        if (!_preDataMap.empty())
            { GET_SHCOEF_DATA(ra, 2, 1, index); }
        else
        {
            ra = new osg::Vec4Array; ra->assign(_numSplats, osg::Vec4(0.0f, 0.0f, 0.0f, 0.0f));
            osg::Vec4* ptr = NULL;
            if (index == 0)
            {
                size_t blockSize = _numSplats * sizeof(short) * 4;
                blockSize = ((blockSize + SSBO_ALIGNMENT - 1) / SSBO_ALIGNMENT) * SSBO_ALIGNMENT;
                if (_coreAttrBuffer.valid())
                {
                    unsigned short* raw = (unsigned short*)((char*)_coreAttrBuffer->getDataPointer() + blockSize);
                    if (HalfFloat::convert<osg::Vec4>(raw, 4, _numSplats, tempV)) ptr = tempV.data();
                }
                else if (_coreTex[2].valid())
                    ptr = TextureLookUpTable::getFloat4(_coreTex[2].get(), 0); if (!ptr) return NULL;
#pragma omp parallel for
                for (int i = 0; i < _numSplats; ++i) (*ra)[i] = osg::Vec4(ptr[i].w(), 0.0f, 0.0f, 0.0f);
            }

            if (_shcoefBuffer.valid() && _shcoefBuffer->size() > 0)
            {
                const unsigned short* raw = (const unsigned short*)_shcoefBuffer->getDataPointer();
                int sh = index * 4 - 1, maxEntry = (int)(_shcoefBuffer->size() / 4 / 15);
#pragma omp parallel for
                for (int i = 0; i < _numSplats; ++i)
                {
                    osg::Vec4& v = (*ra)[i];
                    for (int k = 0; k < 4; ++k)
                    {
                        int entry = sh + k;
                        if (entry >= 0 && entry < 15 && i < maxEntry)
                            v[k] = HalfFloat(raw[(i * 15 + entry) * 4 + 1]).get();
                    }
                }
            }
        }
        return ra;
    }
    else
        return static_cast<osg::Vec4Array*>(getVertexAttribArray(5 + index * 3));
}

osg::ref_ptr<osg::Vec4Array> GaussianGeometry::getShBlue(int index)
{
    if (_method != GEOMETRY_SHADER)
    {
        osg::ref_ptr<osg::Vec4Array> ra; std::vector<osg::Vec4> tempV;
        if (!_preDataMap.empty())
            { GET_SHCOEF_DATA(ra, 3, 2, index); }
        else
        {
            ra = new osg::Vec4Array; ra->assign(_numSplats, osg::Vec4(0.0f, 0.0f, 0.0f, 0.0f));
            osg::Vec4* ptr = NULL;
            if (index == 0)
            {
                size_t blockSize = _numSplats * sizeof(short) * 4;
                blockSize = ((blockSize + SSBO_ALIGNMENT - 1) / SSBO_ALIGNMENT) * SSBO_ALIGNMENT;
                if (_coreAttrBuffer.valid())
                {
                    unsigned short* raw = (unsigned short*)((char*)_coreAttrBuffer->getDataPointer() + blockSize * 2);
                    if (HalfFloat::convert<osg::Vec4>(raw, 4, _numSplats, tempV)) ptr = tempV.data();
                }
                else if (_coreTex[3].valid())
                    ptr = TextureLookUpTable::getFloat4(_coreTex[3].get(), 0); if (!ptr) return NULL;
#pragma omp parallel for
                for (int i = 0; i < _numSplats; ++i) (*ra)[i] = osg::Vec4(ptr[i].w(), 0.0f, 0.0f, 0.0f);
            }

            if (_shcoefBuffer.valid() && _shcoefBuffer->size() > 0)
            {
                const unsigned short* raw = (const unsigned short*)_shcoefBuffer->getDataPointer();
                int sh = index * 4 - 1, maxEntry = (int)(_shcoefBuffer->size() / 4 / 15);
#pragma omp parallel for
                for (int i = 0; i < _numSplats; ++i)
                {
                    osg::Vec4& v = (*ra)[i];
                    for (int k = 0; k < 4; ++k)
                    {
                        int entry = sh + k;
                        if (entry >= 0 && entry < 15 && i < maxEntry)
                            v[k] = HalfFloat(raw[(i * 15 + entry) * 4 + 2]).get();
                    }
                }
            }
        }
        return ra;
    }
    else
        return static_cast<osg::Vec4Array*>(getVertexAttribArray(6 + index * 3));
}

///////////////////////// GaussianSorter /////////////////////////
namespace
{
    class GaussianSortThread : public OpenThreads::Thread
    {
    public:
        virtual int cancel()
        { _running = false; return OpenThreads::Thread::cancel(); }

        virtual void run()
        {
            _running = true;
            while (_running)
            {
                std::map<osg::VectorGLuint*, Task> tempTasks;
                _taskLock.lock();
                tempTasks.swap(_sortTasks);
                _taskLock.unlock();

                for (std::map<osg::VectorGLuint*, Task>::iterator it = tempTasks.begin();
                    it != tempTasks.end(); ++it)
                {
                    Task& task = it->second; size_t numCulled = 0;
                    if (task.indices.empty()) continue;

                    std::vector<GLuint> keys(task.indices.size());
                    if (task.positions3)
                    {
                        for (size_t i = 0; i < task.indices.size(); ++i)
                        {   // comparing floating-point numbers as integers
                            float d = (task.positions3[task.indices[i]] * task.localToEye).z();
                            union { float f; uint32_t u; } un = { (d > 0.0f ? 0.0f : (-d)) };
                            keys[i] = (GLuint)un.u; if (d > 0.0f) numCulled++;
                        }
                    }
                    else if (task.positions4)
                    {
                        for (size_t i = 0; i < task.indices.size(); ++i)
                        {   // comparing floating-point numbers as integers
                            const osg::Vec4& v = task.positions4[task.indices[i]];
                            float d = (osg::Vec3(v[0], v[1], v[2]) * task.localToEye).z();
                            union { float f; uint32_t u; } un = { (d > 0.0f ? 0.0f : (-d)) };
                            keys[i] = (GLuint)un.u; if (d > 0.0f) numCulled++;
                        }
                    }

                    OpenThreads::Thread::YieldCurrentThread();
                    parallel_radix_sort::SortPairs(&keys[0], &(task.indices)[0], keys.size());

                    _resultLock.lock();
                    ResultIndices& ri = _sortResults[it->first]; ri.second = numCulled;
                    ri.first.assign(task.indices.rbegin(), task.indices.rend());
                    _resultLock.unlock();

                    _taskLock.lock();
                    _sortTaskFlags.erase(it->first);
                    _taskLock.unlock();
                }
                OpenThreads::Thread::YieldCurrentThread();
            }
        }

        static size_t sortSync(osg::Vec3* va3, osg::Vec4* va4, osg::VectorGLuint* de, const osg::Matrix& localToEye)
        {
            std::vector<GLuint> indices(de->begin(), de->end()), values;
            std::vector<GLuint> keys(indices.size()); size_t numCulled = 0;
            if (va3)
            {
                for (size_t i = 0; i < indices.size(); ++i)
                {   // comparing floating-point numbers as integers
                    float d = (va3[indices[i]] * localToEye).z();
                    union { float f; uint32_t u; } un = { (d > 0.0f ? 0.0f : (-d)) };
                    keys[i] = (GLuint)un.u; if (d > 0.0f) numCulled++;
                }
            }
            else if (va4)
            {
                for (size_t i = 0; i < indices.size(); ++i)
                {   // comparing floating-point numbers as integers
                    const osg::Vec4& v = va4[indices[i]];
                    float d = (osg::Vec3(v[0], v[1], v[2]) * localToEye).z();
                    union { float f; uint32_t u; } un = { (d > 0.0f ? 0.0f : (-d)) };
                    keys[i] = (GLuint)un.u; if (d > 0.0f) numCulled++;
                }
            }

            parallel_radix_sort::SortPairs(&keys[0], &(indices)[0], keys.size());
            de->assign(indices.rbegin(), indices.rend()); return numCulled;
        }

        size_t addTask(osg::Vec3* va, osg::Vec4* va2, osg::VectorGLuint* de, const osg::Matrix& matrix)
        {
            size_t num = 0; _taskLock.lock();
            if (_sortTaskFlags.find(de) == _sortTaskFlags.end())
            {
                _sortTasks[de] = Task{ va, va2, std::vector<GLuint>(de->begin(), de->end()), matrix };
                _sortTaskFlags.insert(de);
            }
            num = _sortTasks.size();
            _taskLock.unlock(); return num;
        }

        bool applyResult(osg::VectorGLuint* de, size_t& numCulled)
        {
            bool taskDone = false; _resultLock.lock();
            std::map<osg::VectorGLuint*, ResultIndices>::iterator it = _sortResults.find(de);
            if (it != _sortResults.end()) { numCulled = it->second.second; de->swap(it->second.first);
                                            _sortResults.erase(it); taskDone = true; }
            _resultLock.unlock(); return taskDone;
        }

    protected:
        struct Task
        {
            osg::Vec3* positions3;
            osg::Vec4* positions4;
            std::vector<GLuint> indices;
            osg::Matrix localToEye;
        };

        typedef std::pair<std::vector<GLuint>, size_t> ResultIndices;
        std::map<osg::VectorGLuint*, ResultIndices> _sortResults;
        std::set<osg::VectorGLuint*> _sortTaskFlags;
        std::map<osg::VectorGLuint*, Task> _sortTasks;
        OpenThreads::Mutex _taskLock, _resultLock;
        bool _running;
    };
}

std::pair<osg::VectorGLuint*, osg::BufferData*> GaussianGeometry::getIndexArrayAndBuffer()
{
    osg::VectorGLuint* indices = NULL;
    if (_method == GaussianGeometry::GEOMETRY_SHADER)
    {
        osg::DrawElementsUInt* de = (getNumPrimitiveSets() > 0)
            ? static_cast<osg::DrawElementsUInt*>(getPrimitiveSet(0)) : NULL;
        if (!de) { OSG_NOTICE << "[GaussianSoGaussianGeometryrter] No primitive-sets for sorting " << getName() << "\n"; }
        else return std::pair<osg::VectorGLuint*, osg::BufferData*>(de, de);
    }
    else
    {
#if defined(OSG_GLES2_AVAILABLE)
        if (!_sortIndices.valid()) { OSG_NOTICE << "[GaussianGeometry] No index array for sorting " << getName() << "\n"; }
        else return std::pair<osg::VectorGLuint*, osg::BufferData*>(_sortIndices.get(), _sortIndices.get());
#else
        osg::UIntArray* vaa = static_cast<osg::UIntArray*>(getVertexAttribArray(GLOBAL_3DGS_INDEX));
        if (!vaa) { OSG_NOTICE << "[GaussianGeometry] No index array for sorting " << getName() << "\n"; }
        else return std::pair<osg::VectorGLuint*, osg::BufferData*>(vaa, vaa);
#endif
    }
    return {NULL, NULL};
}

void GaussianGeometry::compileGLObjects(osg::RenderInfo& renderInfo) const
{
    if (renderInfo.getCurrentCamera())
    {
        const osg::Matrix& view = renderInfo.getCurrentCamera()->getViewMatrix();
        osg::MatrixList matrices = getWorldMatrices();
        if (!matrices.empty())
        {
            osg::Matrix localToEye = matrices[0] * view;
            GaussianGeometry* nonconst = const_cast<GaussianGeometry*>(this);
            std::pair<osg::VectorGLuint*, osg::BufferData*> pair = nonconst->getIndexArrayAndBuffer();
            osg::Vec3* pos = nonconst->getPosition3(); osg::Vec4* pos2 = nonconst->getPosition4();
            if (pair.first && pair.second && (pos || pos2))
                { GaussianSortThread::sortSync(pos, pos2, pair.first, localToEye); pair.second->dirty(); }
        }
    }
    osg::Geometry::compileGLObjects(renderInfo);
}

void GaussianSorter::configureThreads(int numThreads)
{
    size_t currentNum = _sortThreads.size();
    if (numThreads < currentNum)
    {
        for (size_t i = numThreads; i < currentNum; ++i)
        {
            OpenThreads::Thread* thread = _sortThreads[i]; thread->cancel();
            while (thread->isRunning()) OpenThreads::Thread::YieldCurrentThread();
            thread->join(); delete thread; _sortThreads[i] = NULL;
        }
    }

    if (numThreads > 0) _sortThreads.resize(numThreads); else _sortThreads.clear();
    for (size_t i = currentNum; i < numThreads; ++i)
    {
        GaussianSortThread* thread = new GaussianSortThread;
        thread->start(); _sortThreads[i] = thread;
    }
}

void GaussianSorter::addGeometry(GaussianGeometry* geom)
{ _geometries.insert(geom); }

void GaussianSorter::removeGeometry(GaussianGeometry* geom)
{
    std::set<osg::ref_ptr<GaussianGeometry>>::iterator it = _geometries.find(geom);
    if (it != _geometries.end())
    {
        std::map<GaussianGeometry*, osg::Matrix>::iterator it2 = _geometryMatrices.find(geom);
        if (it2 != _geometryMatrices.end()) _geometryMatrices.erase(it2);
        _geometries.erase(it);
    }
}

void GaussianSorter::cull(osg::RenderInfo& renderInfo)
{
    if (!renderInfo.getCurrentCamera() || _geometries.empty()) return;
    const osg::Matrix& view = renderInfo.getCurrentCamera()->getViewMatrix();

    std::vector<osg::ref_ptr<GaussianGeometry>> _geometriesToSort;
    for (std::set<osg::ref_ptr<GaussianGeometry>>::iterator it = _geometries.begin();
         it != _geometries.end();)
    {
        GaussianGeometry* gs = (*it).get();  // remove those only ref-ed by the sorter
        if (!gs || (gs && gs->referenceCount() < 2)) { it = _geometries.erase(it); continue; }

        osg::MatrixList matrices = gs->getWorldMatrices();
        if (matrices.empty()) { it = _geometries.erase(it); continue; }
        cull(renderInfo.getState(), gs, matrices[0], view); ++it;
    }
}

void GaussianSorter::cull(osg::State* state, GaussianGeometry* geom, const osg::Matrix& model, const osg::Matrix& view)
{
    osg::Vec3* pos = geom->getPosition3(); osg::Vec4* pos2 = geom->getPosition4(); int numSplats = geom->getNumSplats();
    std::pair<osg::VectorGLuint*, osg::BufferData*> pair = geom->getIndexArrayAndBuffer();
    osg::VectorGLuint* indices = pair.first; osg::BufferData* indexBuffer = pair.second;
    if ((!pos && !pos2) || !numSplats || !indices || !indexBuffer) return;

    osg::Matrix localToEye = model * view; size_t numCulled = 0;
    bool toSort = true, sortDone = false, shouldDirty = false;
    if (_onDemand)
    {
        osg::Matrix& matrix = _geometryMatrices[geom];
        if (isEqual(matrix, localToEye)) toSort = false; else matrix = localToEye;
    }

    switch (_method)
    {
    case CPU_SORT:
        if (!_sortThreads.empty())
        {
            // FIXME: use different threads to share the burden
            GaussianSortThread* thread = static_cast<GaussianSortThread*>(_sortThreads[0]);
            if (toSort) thread->addTask(pos, pos2, indices, localToEye);
            if (thread->applyResult(indices, numCulled)) sortDone = true;
        } break;
    /*case GL46_RADIX_SORT:
        if (toSort && pos && !indices->empty())
        {
            std::vector<GLuint> values(indices->begin(), indices->end());
            std::vector<GLuint> keys(values.size());
            for (size_t i = 0; i < indices->size(); ++i)
            {
                float d = (pos[(*indices)[i]] * localToEye).z();
                union { float f; uint32_t u; } un = { (d > 0.0f ? 0.0f : (-d)) };
                keys[i] = (GLuint)un.u;  // comparing floating-point numbers as integers
            }

            if (_firstFrame) { glewInit(); _firstFrame = false; }
            glu::ShaderStorageBuffer val_buffer(values);
            glu::ShaderStorageBuffer key_buffer(keys);
            glu::RadixSort radix_sort;
            radix_sort(key_buffer.handle(), val_buffer.handle(), keys.size());
            //val_buffer.write_data(indices->getDataPointer(), indices->size() * sizeof(GLuint));

            std::vector<GLuint> sorted_vals = val_buffer.get_data<GLuint>();
            indices->assign(sorted_vals.rbegin(), sorted_vals.rend()); indexBuffer->dirty();
        } break;*/
    default:
        if (toSort && _sortCallback.valid())
        {
            if (pos && _sortCallback->sort(indices, pos, numSplats, model, view)) sortDone = true;
            else if (pos2 && _sortCallback->sort(indices, pos2, numSplats, model, view)) sortDone = true;
        } break;
    }

    if (sortDone)
    {
        if (geom->getRenderMethod() != GaussianGeometry::GEOMETRY_SHADER)
        {
            osg::DrawElementsUShort* de = (geom->getNumPrimitiveSets() > 0)
                ? static_cast<osg::DrawElementsUShort*>(geom->getPrimitiveSet(0)) : NULL;
            //if (numCulled > 0) { de->setNumInstances(numSplats - numCulled); de->dirty(); }
            shouldDirty = true;
        }
        indexBuffer->dirty();
#if defined(OSG_GLES2_AVAILABLE)
        geom->syncGpuIndices();
#endif
    }

#if defined(OSG_GLES2_AVAILABLE) || defined(OSG_GLES3_AVAILABLE) || defined(OSG_GL3_AVAILABLE)
    unsigned int contextID = state ? state->getContextID() : 0;
    osg::VertexArrayStateList& vas = geom->getVertexArrayStateList();
    if (shouldDirty && contextID < vas.size())
    {
        osg::VertexArrayState* state = vas[contextID].get();
        if (state) state->dirty();  // must dirty; otherwise index attribute won't update..
    }
#endif
}

namespace
{
    class FrameFenceSync : public osg::Referenced
    {
    public:
        typedef GLsync (GL_APIENTRY* PFNGLFENCESYNCPROC)(GLenum condition, GLbitfield flags);
        typedef void (GL_APIENTRY* PFNGLDELETESYNCPROC)(GLsync sync);
        typedef GLenum (GL_APIENTRY* PFNGLCLIENTWAITSYNCPROC)(GLsync sync, GLbitfield flags, GLuint64 timeout);

        FrameFenceSync(osg::State* state)
        {
#if OSG_VERSION_GREATER_THAN(3, 3, 2)
            osg::GLExtensions* ext = state->get<osg::GLExtensions>();
            if (ext->isFrameBufferObjectSupported)
#else
            osg::FBOExtensions* ext = osg::FBOExtensions::instance(state->getContextID(), true);
            if (ext->isSupported())
#endif
            {
                osg::setGLExtensionFuncPtr(_glFenceSync, "glFenceSync", "glFenceSyncEXT");
                osg::setGLExtensionFuncPtr(_glDeleteSync, "glDeleteSync", "glDeleteSyncEXT");
                osg::setGLExtensionFuncPtr(_glClientWaitSync, "glClientWaitSync", "glClientWaitSyncEXT");
                _fenceObject = _glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0); _syncValid = true;
            }
            else
            {
                _glFenceSync = NULL; _glDeleteSync = NULL;
                _glClientWaitSync = NULL; _fenceObject = NULL; _syncValid = false;
            }
        }

        void wait()
        {
            if (_syncValid && _fenceObject)
            {
                GLenum result = _glClientWaitSync(_fenceObject, GL_SYNC_FLUSH_COMMANDS_BIT, 0);
                if (result == GL_ALREADY_SIGNALED || result == GL_CONDITION_SATISFIED)
                    { _glDeleteSync(_fenceObject); _fenceObject = NULL; }
                else
                {
                    int syncCount = 100;
                    while (syncCount > 0)
                    {
                        result = _glClientWaitSync(_fenceObject, GL_SYNC_FLUSH_COMMANDS_BIT, 1000000);  // 1ms
                        if (result == GL_ALREADY_SIGNALED || result == GL_CONDITION_SATISFIED)
                            { _glDeleteSync(_fenceObject); _fenceObject = NULL; }
                        else
                            { syncCount--; std::this_thread::yield(); }
                    }
                }
            }
            else
                glFinish();
        }

        void newFence()
        {
            if (_syncValid)
            {
                if (_fenceObject != NULL) _glDeleteSync(_fenceObject);
                _fenceObject = _glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
            }
        }

    protected:
        virtual ~FrameFenceSync()
        { if (_fenceObject != NULL) _glDeleteSync(_fenceObject); }

        PFNGLFENCESYNCPROC _glFenceSync;
        PFNGLDELETESYNCPROC _glDeleteSync;
        PFNGLCLIENTWAITSYNCPROC _glClientWaitSync;
        GLsync _fenceObject; bool _syncValid;
    };
}

void GaussianSortCallback::operator()(osg::RenderInfo& renderInfo) const
{
    if (renderInfo.getView() && renderInfo.getView()->getFrameStamp())
    {
        unsigned int frame = renderInfo.getView()->getFrameStamp()->getFrameNumber();
        if (frame <= _lastFrame) return; else _lastFrame = frame;
    }

#if !defined(VERSE_ENABLE_MTT)  // FIXME: MTT driver must use frame fence to avoid congestion?
    if (_useFrameFence)
#endif
    {
        GaussianSortCallback* nonconst = const_cast<GaussianSortCallback*>(this);
        if (!_fence) nonconst->_fence = new FrameFenceSync(renderInfo.getState());
        static_cast<FrameFenceSync*>(_fence.get())->wait();
    }

    if (_sorter.valid())
    {
        if (_sorter->numThreads() == 0) _sorter->configureThreads(1);
        _sorter->cull(renderInfo);
    }

#if !defined(VERSE_ENABLE_MTT)
    if (_useFrameFence)
#endif
    {
        if (_fence.valid())
            static_cast<FrameFenceSync*>(_fence.get())->newFence();
    }
}

void GaussianSortCallback::releaseGLObjects(osg::State* state) const
{
    GaussianSortCallback* non_const = const_cast<GaussianSortCallback*>(this);
    if (non_const->_fence.valid()) non_const->_fence = NULL;
    if (non_const->_sorter.valid()) non_const->_sorter->configureThreads(0);
    non_const->_sorter = NULL;   // to release threads
}
