#include <osg/GLExtensions>
#include <osg/Viewport>
#include <osgDB/ReadFile>
#include <osgDB/FileNameUtils>
#include <fstream>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include "VRSImageModule.h"

namespace
{
    typedef void (GL_APIENTRY * BindShadingRateImageNVProc)(GLuint texture);
    typedef void (GL_APIENTRY * ShadingRateImagePaletteNVProc)(GLuint viewport, GLuint first,
                                                               GLsizei count, const GLenum* rates);

    BindShadingRateImageNVProc s_bindShadingRateImageNV = NULL;
    ShadingRateImagePaletteNVProc s_shadingRateImagePaletteNV = NULL;
}

namespace osgVerse
{
    VRSImageModule::VRSImageModule(const std::string& name, Pipeline* pipeline)
        : _name(name), _pipeline(pipeline), _supported(false), _enabled(true),
          _imageDirty(false), _autoImage(true), _texelWidth(16), _texelHeight(16),
          _paletteSize(16), _autoImageWidth(0), _autoImageHeight(0)
    {
        setDefaultPalette();
    }

    VRSImageModule::~VRSImageModule()
    {
    }

    void VRSImageModule::operator()(osg::Node* node, osg::NodeVisitor* nv)
    {
        traverse(node, nv);
    }

    bool VRSImageModule::loadExtensions()
    {
        if (s_bindShadingRateImageNV && s_shadingRateImagePaletteNV) return true;
        s_bindShadingRateImageNV = osg::convertPointerType<BindShadingRateImageNVProc>(
            osg::getGLExtensionFuncPtr("glBindShadingRateImageNV"));
        s_shadingRateImagePaletteNV = osg::convertPointerType<ShadingRateImagePaletteNVProc>(
            osg::getGLExtensionFuncPtr("glShadingRateImagePaletteNV"));
        return s_bindShadingRateImageNV != NULL && s_shadingRateImagePaletteNV != NULL;
    }

    bool VRSImageModule::isSupported(osg::State* state)
    {
        if (!state) return false;
        if (!osg::isGLExtensionSupported(state->getContextID(), "GL_NV_shading_rate_image"))
            return false;
        if (!loadExtensions()) return false;

        _texelWidth = _texelHeight = _paletteSize = 0;
        glGetIntegerv(GL_SHADING_RATE_IMAGE_TEXEL_WIDTH_NV, &_texelWidth);
        glGetIntegerv(GL_SHADING_RATE_IMAGE_TEXEL_HEIGHT_NV, &_texelHeight);
        glGetIntegerv(GL_SHADING_RATE_IMAGE_PALETTE_SIZE_NV, &_paletteSize);
        if (_texelWidth <= 0) _texelWidth = 16;
        if (_texelHeight <= 0) _texelHeight = 16;
        if (_paletteSize <= 0) _paletteSize = 16;
        _supported = true;

        OSG_NOTICE << "[VRSImageModule] GL_NV_shading_rate_image available (texel "
                   << _texelWidth << "x" << _texelHeight << ", palette size " << _paletteSize
                   << ")" << std::endl;
        return true;
    }

    void VRSImageModule::setDefaultPalette()
    {
        _palette.assign((size_t)osg::maximum(_paletteSize, 16),
                        GL_SHADING_RATE_1_INVOCATION_PER_PIXEL_NV);
        _palette[0] = GL_SHADING_RATE_NO_INVOCATIONS_NV;
        _palette[1] = GL_SHADING_RATE_1_INVOCATION_PER_PIXEL_NV;
        _palette[2] = GL_SHADING_RATE_1_INVOCATION_PER_2X2_PIXELS_NV;
        _palette[3] = GL_SHADING_RATE_1_INVOCATION_PER_4X4_PIXELS_NV;
    }

    bool VRSImageModule::setPalette(const std::vector<GLenum>& rates, unsigned int viewport)
    {
        if (rates.empty()) return false;
        _palette = rates;
        if ((int)_palette.size() > _paletteSize) _palette.resize((size_t)_paletteSize);
        return true;
    }

    bool VRSImageModule::setupPalette(osg::State* state, unsigned int viewport)
    {
        if (!state || !s_shadingRateImagePaletteNV) return false;
        if (_palette.empty()) setDefaultPalette();
        if ((int)_palette.size() < _paletteSize)
            _palette.resize((size_t)_paletteSize, GL_SHADING_RATE_1_INVOCATION_PER_PIXEL_NV);
        s_shadingRateImagePaletteNV(viewport, 0, (GLsizei)_palette.size(), &_palette[0]);
        return true;
    }

    bool VRSImageModule::setRateImage(osg::Image* image)
    {
        if (!image || image->getPixelFormat() != GL_RED_INTEGER ||
            image->getDataType() != GL_UNSIGNED_BYTE)
        {
            OSG_WARN << "[VRSImageModule] Rate image must be GL_R8UI / GL_RED_INTEGER / "
                     << "GL_UNSIGNED_BYTE" << std::endl;
            return false;
        }
        _rateImage = image;
        _autoImage = false;
        _imageDirty = true;
        return true;
    }

    osg::Image* VRSImageModule::createRateImage(int fbWidth, int fbHeight) const
    {
        int tw = osg::maximum(_texelWidth, 1), th = osg::maximum(_texelHeight, 1);
        int w = osg::maximum(1, (fbWidth + tw - 1) / tw);
        int h = osg::maximum(1, (fbHeight + th - 1) / th);
        osg::ref_ptr<osg::Image> image = new osg::Image;
        image->allocateImage(w, h, 1, GL_RED_INTEGER, GL_UNSIGNED_BYTE);
        image->setInternalTextureFormat(GL_R8UI);
        std::memset(image->data(), 1, image->getTotalSizeInBytes());  // palette 1 = full rate
        return image.release();
    }

    bool VRSImageModule::fillFoveationImage(osg::Image* image, float centerX, float centerY,
                                            float innerRadius, float midRadius,
                                            float outerRadius)
    {
        if (!image || image->getPixelFormat() != GL_RED_INTEGER ||
            image->getDataType() != GL_UNSIGNED_BYTE) return false;

        unsigned char* data = image->data();
        int w = image->s(), h = image->t();
        for (int y = 0; y < h; ++y)
        {
            float fy = (h > 1) ? (float)y / (float)(h - 1) : 0.5f;
            for (int x = 0; x < w; ++x)
            {
                float fx = (w > 1) ? (float)x / (float)(w - 1) : 0.5f;
                float dx = fx - centerX, dy = fy - centerY;
                float d = std::sqrt(dx * dx + dy * dy);
                if (d < innerRadius) data[x + y * w] = 1;        // 1x1
                else if (d < midRadius) data[x + y * w] = 2;     // 1/2x2
                else if (d < outerRadius) data[x + y * w] = 3;   // 1/4x4
                else data[x + y * w] = 0;                        // no invocations
            }
        }
        _imageDirty = true;
        return true;
    }

    osg::Image* VRSImageModule::loadRateImage(const std::string& file)
    {
        std::string ext = osgDB::getFileExtension(file);
        std::transform(ext.begin(), ext.end(), ext.begin(), ::tolower);
        if (ext == "r8" || ext == "raw")
        {
            std::ifstream in(file.c_str(), std::ios::binary | std::ios::ate);
            if (!in) { OSG_WARN << "[VRSImageModule] Cannot open " << file << std::endl; return NULL; }
            std::streamsize size = in.tellg();
            in.seekg(0, std::ios::beg);
            char* bytes = new char[(size_t)size];
            if (!in.read(bytes, size))
            {
                delete[] bytes;
                OSG_WARN << "[VRSImageModule] Failed to read " << file << std::endl;
                return NULL;
            }
            osg::ref_ptr<osg::Image> image = new osg::Image;
            image->setImage((int)size, 1, 1, GL_R8UI, GL_RED_INTEGER, GL_UNSIGNED_BYTE,
                            (unsigned char*)bytes, osg::Image::USE_NEW_DELETE);
            return image.release();
        }

        osg::ref_ptr<osg::Image> src = osgDB::readRefImageFile(file);
        if (!src.valid())
        {
            OSG_WARN << "[VRSImageModule] Cannot read rate image " << file << std::endl;
            return NULL;
        }
        int w = src->s(), h = src->t();
        unsigned int bpp = src->getPixelSizeInBits() / 8;
        osg::ref_ptr<osg::Image> image = new osg::Image;
        image->allocateImage(w, h, 1, GL_RED_INTEGER, GL_UNSIGNED_BYTE);
        image->setInternalTextureFormat(GL_R8UI);
        unsigned char* dst = image->data();
        const unsigned char* raw = src->data();
        for (int i = 0; i < w * h; ++i)
            dst[i] = raw[i * bpp];  // red channel as palette index
        return image.release();
    }

    bool VRSImageModule::ensureAutoRateImage(osg::State* state, osg::Camera* camera)
    {
        if (!_autoImage && _rateImage.valid()) return true;
        int w = 0, h = 0;
        const osg::Viewport* vp = camera ? camera->getViewport() : NULL;
        if (!vp && state) vp = state->getCurrentViewport();
        if (vp) { w = (int)vp->width(); h = (int)vp->height(); }
        if ((w <= 0 || h <= 0) && _pipeline.valid())
        {
            float scale = _pipeline->getRenderScale();
            w = (int)(_pipeline->getStageSize()[0] * scale);
            h = (int)(_pipeline->getStageSize()[1] * scale);
        }
        if (w <= 0 || h <= 0) return false;

        if (!_rateImage.valid() || _autoImageWidth != w || _autoImageHeight != h)
        {
            _rateImage = createRateImage(w, h);
            fillFoveationImage(_rateImage.get());
            _autoImageWidth = w; _autoImageHeight = h;
            _autoImage = true;
            _imageDirty = true;
        }
        return true;
    }

    bool VRSImageModule::uploadRateImage(osg::State* state)
    {
        if (!_rateImage.valid()) return false;
        unsigned int ctx = state->getContextID();
        GLuint& tex = _rateTextures[ctx];
        std::pair<int, int>& size = _rateTextureSizes[ctx];
        int w = _rateImage->s(), h = _rateImage->t();
        if (tex != 0 && size.first == w && size.second == h && !_imageDirty) return true;
        if (w <= 0 || h <= 0) return false;

        osg::GLExtensions* ext = state->get<osg::GLExtensions>();
        if (!ext || !ext->glTexStorage2D)
        {
            OSG_WARN << "[VRSImageModule] glTexStorage2D is required for immutable R8UI "
                     << "shading rate images" << std::endl;
            return false;
        }

        GLint prevAlignment = GL_UNPACK_ALIGNMENT, prevTex = 0;
        glGetIntegerv(GL_UNPACK_ALIGNMENT, &prevAlignment);
        glGetIntegerv(GL_TEXTURE_BINDING_2D, &prevTex);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        if (tex != 0 && (size.first != w || size.second != h))
        {
            glDeleteTextures(1, &tex);
            tex = 0;
        }
        if (tex == 0)
        {
            glGenTextures(1, &tex);
            glBindTexture(GL_TEXTURE_2D, tex);
            ext->glTexStorage2D(GL_TEXTURE_2D, 1, GL_R8UI, w, h);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            size = std::make_pair(w, h);
        }
        else glBindTexture(GL_TEXTURE_2D, tex);
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, w, h, GL_RED_INTEGER, GL_UNSIGNED_BYTE,
                        _rateImage->data());
        glBindTexture(GL_TEXTURE_2D, (GLuint)prevTex);
        glPixelStorei(GL_UNPACK_ALIGNMENT, prevAlignment);
        _imageDirty = false;
        return true;
    }

    void VRSImageModule::beginRate(osg::State* state, osg::Camera* camera)
    {
        if (!_enabled || !state) return;
        if (!_supported && !isSupported(state))
        {
            static bool s_warned = false;
            if (!s_warned)
            {
                OSG_NOTICE << "[VRSImageModule] GL_NV_shading_rate_image not supported by "
                           << "this GPU/driver; VRS disabled" << std::endl;
                s_warned = true;
            }
            _enabled = false;
            return;
        }
        if (!ensureAutoRateImage(state, camera) || !uploadRateImage(state)) return;
        setupPalette(state, 0);

        unsigned int ctx = state->getContextID();
        SavedState saved;
        saved.enabled = (glIsEnabled(GL_SHADING_RATE_IMAGE_NV) == GL_TRUE);
        glGetIntegerv(GL_SHADING_RATE_IMAGE_BINDING_NV, &saved.binding);
        _savedStates[ctx] = saved;
        s_bindShadingRateImageNV(_rateTextures[ctx]);
        glEnable(GL_SHADING_RATE_IMAGE_NV);
    }

    void VRSImageModule::endRate(osg::State* state)
    {
        if (!_enabled || !state || !s_bindShadingRateImageNV) return;
        unsigned int ctx = state->getContextID();
        std::map<unsigned int, SavedState>::iterator it = _savedStates.find(ctx);
        if (it != _savedStates.end())
        {
            if (it->second.enabled) glEnable(GL_SHADING_RATE_IMAGE_NV);
            else glDisable(GL_SHADING_RATE_IMAGE_NV);
            s_bindShadingRateImageNV((GLuint)it->second.binding);
            _savedStates.erase(it);
        }
        else
        {
            glDisable(GL_SHADING_RATE_IMAGE_NV);
            s_bindShadingRateImageNV(0);
        }
    }

    void VRSImageModule::releaseGLObjects(osg::State* state)
    {
        std::vector<unsigned int> contexts;
        if (state) contexts.push_back(state->getContextID());
        else for (std::map<unsigned int, GLuint>::iterator it = _rateTextures.begin();
                  it != _rateTextures.end(); ++it) contexts.push_back(it->first);

        for (size_t i = 0; i < contexts.size(); ++i)
        {
            std::map<unsigned int, GLuint>::iterator it = _rateTextures.find(contexts[i]);
            if (it != _rateTextures.end() && it->second != 0)
            {
                glDeleteTextures(1, &it->second);
                _rateTextures.erase(it);
                _rateTextureSizes.erase(contexts[i]);
            }
        }
    }

    bool VRSImageModule::attach(osg::Camera* camera)
    {
        if (!camera || _preCallback.valid()) return false;
        _preCallback = new DrawCallback(this, true, camera->getPreDrawCallback());
        _postCallback = new DrawCallback(this, false, camera->getPostDrawCallback());
        camera->setPreDrawCallback(_preCallback.get());
        camera->setPostDrawCallback(_postCallback.get());
        _attachedCameras.push_back(camera);
        return true;
    }

    void VRSImageModule::detach(osg::Camera* camera)
    {
        if (!camera) return;
        if (_preCallback.valid() && camera->getPreDrawCallback() == _preCallback.get())
            camera->setPreDrawCallback(_preCallback->getSubCallback()); // see note below
        if (_postCallback.valid() && camera->getPostDrawCallback() == _postCallback.get())
            camera->setPostDrawCallback(_postCallback->getSubCallback());
        for (size_t i = 0; i < _attachedCameras.size(); ++i)
        {
            if (_attachedCameras[i] == camera)
            { _attachedCameras.erase(_attachedCameras.begin() + i); break; }
        }
    }

    bool VRSImageModule::createStages(Pipeline::Stage* gbuffer, osg::Camera* forwardCam)
    {
        if (!_pipeline.valid()) return false;
        if (gbuffer && gbuffer->camera.valid()) attach(gbuffer->camera.get());
        if (forwardCam) attach(forwardCam);
        _pipeline->addModule(_name, this);
        return _enabled;
    }

    void VRSImageModule::DrawCallback::operator()(osg::RenderInfo& renderInfo) const
    {
        if (_module.valid())
        {
            if (_preDraw) _module->beginRate(renderInfo.getState(), renderInfo.getCurrentCamera());
            else _module->endRate(renderInfo.getState());
        }
        if (_subCallback.valid()) _subCallback->operator()(renderInfo);
    }

    void VRSImageModule::DrawCallback::releaseGLObjects(osg::State* state) const
    {
        osg::Camera::DrawCallback::releaseGLObjects(state);
        if (_module.valid()) _module->releaseGLObjects(state);
        if (_subCallback.valid()) _subCallback->releaseGLObjects(state);
    }
}
