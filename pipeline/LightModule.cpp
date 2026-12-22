#include <osg/Version>
#include <osg/io_utils>
#include <osg/ValueObject>
#include <osgDB/ReadFile>
#include <osgUtil/UpdateVisitor>
#include <iostream>
#include <cmath>
#include <cstring>
#include "LightModule.h"
#include "ShadowModule.h"
#include "Utilities.h"

namespace
{
    // IEEE-754 binary32 -> binary16 (round to nearest even). The light table is uploaded as
    // already-converted half floats on the WebGPU path, where the driver copies a GL_FLOAT image
    // verbatim into the GL_RGBA16F texture instead of converting it (see LightModule::LightModule).
    inline unsigned short floatToHalf(float value)
    {
        unsigned int bits = 0; memcpy(&bits, &value, sizeof(bits));
        unsigned int sign = (bits >> 16) & 0x8000u;
        int exponent = (int)((bits >> 23) & 0xFFu) - 127;
        unsigned int mantissa = bits & 0x7FFFFFu;

        if (exponent > 15) return (unsigned short)(sign | 0x7C00u);        // overflow -> Inf
        if (exponent < -14)                                                // subnormal or zero
        {
            if (exponent < -24) return (unsigned short)sign;               // too small -> 0
            mantissa |= 0x800000u;
            unsigned int shift = (unsigned int)(-14 - exponent) + 13;
            unsigned int half = mantissa >> shift;
            unsigned int rest = mantissa & ((1u << shift) - 1u);
            unsigned int midway = 1u << (shift - 1u);
            if (rest > midway || (rest == midway && (half & 1u))) ++half;
            return (unsigned short)(sign | half);
        }
        unsigned int half = mantissa >> 13;                                // 10-bit mantissa
        unsigned int rest = mantissa & 0x1FFFu;
        if (rest > 0x1000u || (rest == 0x1000u && (half & 1u)))
        {
            ++half;
            if (half == 0x400u)
            {
                half = 0u; ++exponent;
                if (exponent > 15) return (unsigned short)(sign | 0x7C00u);
            }
        }
        return (unsigned short)(sign | ((unsigned int)(exponent + 15) << 10) | half);
    }
}

namespace osgVerse
{
    LightModule::LightModule(const std::string& name, Pipeline* pipeline, int maxLightsInPass)
        : _pipeline(pipeline), _maxLightsInPass(maxLightsInPass), _clusterSupported(false),
          _shadowMaxDistance(-1.0)
    {
        // The texture buffer object (TBO) is the default way to upload the light table. Whether
        // samplerBuffer can be used is decided from the runtime GL & GLSL versions, which is the
        // very same test the shaders use to define VERSE_LIGHT_BUFFER (see
        // ShaderLibrary::createShaderDefinitions), so the CPU and GPU sides always agree: a
        // compatibility profile context on a modern driver gets the TBO path as well, while
        // GLES2/WebGL1 keeps the Texture2D one. setUseTextureBuffer() can override the default
        bool useCluster = false;
        if (pipeline)
        {
            const int glVer = pipeline->getContextTargetVersion();
            const int glslVer = pipeline->getGlslTargetVersion();
            _useTextureBuffer = isTextureBufferSupported(glVer, glslVer);
            useCluster = isLightClusterSupported(glVer, glslVer);
        }
        else
            _useTextureBuffer = false;

        // Whether the lighting shader was built with VERSE_LIGHT_CLUSTER, i.e. whether it declares
        // the cluster samplers unconditionally. It is the same test ShaderLibrary uses for the
        // macro, so this flag and the shader always agree. The samplers then have to be bound on
        // every lighting draw, even when LightClusterEnabled ends up 0 (clustering disabled or no
        // successful build) - see the note in applyTextureAndUniforms
        _clusterSupported = useCluster;

        _parameterImage = new osg::Image;
        _parameterImage->allocateImage(1024, 4, 1, GL_RGBA, GL_FLOAT);
#if defined(VERSE_EMBEDDED_GLES2)
        _parameterImage->setInternalTextureFormat(GL_RGBA);
#else
        _parameterImage->setInternalTextureFormat(GL_RGBA32F_ARB);
#endif
        // Row 3 is reserved for future use, so keep it clean from the very beginning
        memset(_parameterImage->data(), 0, _parameterImage->getTotalSizeInBytes());

        // The WebGPU backend cannot sample rgba32float through an ordinary sampler2D (the format
        // is not filterable in WebGPU, and samplerBuffer / the TBO path is unavailable there), so
        // the table has to be 16F. It also uploads a GL_FLOAT image with a raw byte copy instead
        // of converting it to half (the Load32FTo16F step is not run), which would leave the 16F
        // texture holding reinterpreted float bits: colours, positions and ranges would all be
        // garbage. Convert to half on the CPU and upload the table as GL_HALF_FLOAT instead - the
        // backend's byte copy is then exact, whatever it does
        _parameterTex = new osg::Texture2D;
#if defined(__EMSCRIPTEN__)
        if (g_disableTextureBuffer)
        {
            _parameterImageHalf = new osg::Image;
            _parameterImageHalf->allocateImage(1024, 4, 1, GL_RGBA, GL_HALF_FLOAT);
            _parameterImageHalf->setInternalTextureFormat(GL_RGBA16F_ARB);
            memset(_parameterImageHalf->data(), 0, _parameterImageHalf->getTotalSizeInBytes());
        }
#endif
        _parameterTex->setImage(_parameterImageHalf.valid() ? _parameterImageHalf.get()
                                                            : _parameterImage.get());
        _parameterTex->setFilter(osg::Texture::MIN_FILTER, osg::Texture::NEAREST);
        _parameterTex->setFilter(osg::Texture::MAG_FILTER, osg::Texture::NEAREST);
        _parameterTex->setWrap(osg::Texture::WRAP_S, osg::Texture::CLAMP_TO_BORDER);
        _parameterTex->setWrap(osg::Texture::WRAP_T, osg::Texture::CLAMP_TO_BORDER);
        _parameterTex->setBorderColor(osg::Vec4(0.0f, 0.0f, 0.0f, 0.0f));

        // The TBO shares the very same image data with the Texture2D above (the flat index of
        // element (i, row) is then row * 1024 + i), so only one of them ever has to be uploaded
        if (_useTextureBuffer)
        {
            _parameterBuffer = new osg::TextureBuffer;
            _parameterBuffer->setImage(_parameterImage.get());
            _parameterBuffer->setFilter(osg::Texture::MIN_FILTER, osg::Texture::NEAREST);
            _parameterBuffer->setFilter(osg::Texture::MAG_FILTER, osg::Texture::NEAREST);
        }

        _lightNumber = new osg::Uniform("LightNumber", osg::Vec2(0.0f, (float)maxLightsInPass));
        _lightCluster = new LightCluster;
        _lightCluster->setUseTextureBuffer(_useTextureBuffer);
        _lightCluster->setEnabled(useCluster);
        _clusterEnabled = new osg::Uniform("LightClusterEnabled", 0);
        _clusterGrid = new osg::Uniform("LightClusterGrid", osg::Vec3(0.0f, 0.0f, 0.0f));
        _clusterTile = new osg::Uniform("LightClusterTile", osg::Vec2(64.0f, 64.0f));
        _clusterDepth = new osg::Uniform("LightClusterDepth", osg::Vec2(0.1f, 1000.0f));
        if (pipeline) pipeline->addModule(name, this);
    }

    bool LightModule::getClusterEnabled() const
    {
        return _lightCluster.valid() && _lightCluster->getEnabled() &&
               _lightCluster->getUseTextureBuffer() == _useTextureBuffer;
    }

    void LightModule::setClusterEnabled(bool b)
    { if (_lightCluster.valid()) _lightCluster->setEnabled(b); }

    LightModule::~LightModule()
    {
        if (_pipeline.valid()) _pipeline->removeModule(this);
    }

    void LightModule::operator()(osg::Node* node, osg::NodeVisitor* nv)
    {
        osgUtil::UpdateVisitor* uv = static_cast<osgUtil::UpdateVisitor*>(nv);
        if (!uv) { traverse(node, nv); return; }

        // Update shadow module if main-light exists
        const float dirLength = 1000.0f;
        if (_pipeline.valid() && _mainLight.valid())
        {
            ShadowModule* shadow = static_cast<ShadowModule*>(_pipeline->getModule(_shadowModuleName));
            if (shadow != NULL)
            {
                // FIXME: what if main-light is not directional?
                osg::Matrix worldM = _mainLight->getWorldMatrices()[0];
                osg::Vec3d pos0 = _mainLight->getPosition() * worldM;
                osg::Vec3d pos1 = (_mainLight->getPosition() +
                                   _mainLight->getDirection() * dirLength) * worldM;
                shadow->setLightState(pos0, pos1 - pos0, _shadowMaxDistance);
            }
        }

        // Prune global light manager
        if (uv->getFrameStamp() && !(uv->getFrameStamp()->getFrameNumber() % 10))
            LightGlobalManager::instance()->prune(uv->getFrameStamp());

        // When a pipeline stage consumes the table, it is rebuilt by that stage's pre-draw callback
        // instead (see applyTextureAndUniforms), where the camera matrices of the frame being
        // rendered are already available. Only a forward-only setup, which never feeds a stage,
        // has to keep updating the table here
        if (!_tableCamera.valid() && LightGlobalManager::instance()->checkDirty())
            updateLightTable(node->asCamera());
        traverse(node, nv);
    }

    void LightModule::LightTableCallback::operator()(osg::RenderInfo&) const
    {
        LightModule* m = _module.get();
        if (m != NULL) m->updateLightTable(_camera.get());
    }

    void LightModule::updateLightTable(osg::Camera* cam)
    {
        // Get and sort lights by its importance (e.g., last frame number, distance to eye)
        std::vector<LightGlobalManager::LightData> resultLights;
        size_t numData = LightGlobalManager::instance()->getSortedResult(resultLights);
        if (numData > 1024) numData = 1024;

        // The lights are stored in their own local space (see LightCullCallback::cull), and the
        // shader expects them in the view space used to render the scene into the G-Buffer, which
        // is also the space the fragment positions are rebuilt in (see GBufferMatrices in
        // std_pbr_lighting.frag.glsl). The camera given to this function can not be used for it:
        // a screen-spaced stage (the lighting pass is one) is an absolute-reference camera with an
        // identity view matrix. The G-Buffer stage camera is the one whose matrices become
        // GBufferMatrices (see Pipeline::requireDepthBlit), and its view matrix is the current
        // frame's one by the time the consuming stage is drawn. Building the table earlier, in the
        // update traversal, would be one frame late (both the camera manipulator and the slave
        // camera matrices are only updated after it): the lights would keep the previous view
        // matrix and swim over the surfaces as soon as the camera moves, while a still camera
        // would hide the error
        osg::Camera* viewCam = cam;
        if (_pipeline.valid())
        {
            Pipeline::Stage* gb = _pipeline->getStage("GBuffer");
            if (gb != NULL && gb->camera.valid()) viewCam = gb->camera.get();
        }
        osg::Matrix view = (viewCam != NULL) ? viewCam->getViewMatrix() : osg::Matrix::identity();
        const float dirLength = 1000.0f;

        // Save all lights to a parameter texture to use in deferred shader.
        // The layout must match getLightAttributes() in std_pbr_lighting.frag.glsl and
        // std_forward_render.frag.glsl:
        //   row0: light color (vec3) + type (float)
        //   row1: eye-space position (vec3) + attenuation range (float)
        //   row2: eye-space direction (vec3) + spot cutoff as cosine (float)
        osg::Vec4f* paramPtr = (osg::Vec4f*)_parameterImage->data();
        std::vector<osg::Matrix> localToEye(numData);
        for (size_t i = 0; i < numData; ++i)
        {
            LightGlobalManager::LightData& ld = resultLights[i];
            if (!ld.light) continue; bool unlimited = false;
            LightDrawable::Type t = ld.light->getType(unlimited);
            const osg::Vec3& color = ld.light->getColor();

            // An eye-space light (see LightDrawable::setEyeSpace) already follows the viewer, so
            // its position is used as is and no view transform is applied to it
            osg::Matrix& localToEyeM = localToEye[i];
            if (ld.light->getEyeSpace()) localToEyeM = osg::Matrix::identity();
            else
            {
                osg::MatrixList worldM = ld.light->getWorldMatrices();
                localToEyeM = worldM.empty() ? osg::Matrix::identity() : worldM.front();
                localToEyeM.postMult(view);
            }

            osg::Vec3 pos0 = ld.light->getPosition() * localToEyeM;
            osg::Vec3 pos1 = (ld.light->getPosition() +
                              ld.light->getDirection() * dirLength) * localToEyeM;
            osg::Vec3 dir = pos1 - pos0; dir.normalize();

            // The shader compares the spot cutoff with dot(spot_dir, light_dir), so a cosine
            // is expected here; LightDrawable::getSpotCutoff() stores the half-angle in radians
            float spotCosine = cosf(ld.light->getSpotCutoff());
            *(paramPtr + 1024 * 0 + i)/*light color, type*/ =
                osg::Vec4f(color[0], color[1], color[2], (float)t);
            *(paramPtr + 1024 * 1 + i)/*eye-space position, range*/ =
                osg::Vec4f(pos0[0], pos0[1], pos0[2], ld.light->getRange());
            *(paramPtr + 1024 * 2 + i)/*eye-space direction, spot cutoff*/ =
                osg::Vec4f(dir[0], dir[1], dir[2], spotCosine);

            // row3: virtual shadow map parameters of this light, supplied by VirtualShadowModule
            // through user values on the LightDrawable (0 / 0 when the light does not use VSM):
            //   .x layer (page-table index), .y flags (bit0 = VSM enabled),
            //   .z max level, .w PCSS softness
            int vsmLayer = 0, vsmFlags = 0, vsmMaxLevel = 0; float vsmSoftness = 0.0f;
            ld.light->getUserValue("VsmLayer", vsmLayer);
            ld.light->getUserValue("VsmFlags", vsmFlags);
            ld.light->getUserValue("VsmMaxLevel", vsmMaxLevel);
            ld.light->getUserValue("VsmSoftness", vsmSoftness);
            *(paramPtr + 1024 * 3 + i)/*VSM layer, flags, max level, softness*/ =
                osg::Vec4f((float)vsmLayer, (float)vsmFlags, (float)vsmMaxLevel, vsmSoftness);
        }
        _lightNumber->set(osg::Vec2((float)numData, (float)_maxLightsInPass));

        _parameterImage->dirty();

        // The half-precision copy uploaded on the WebGPU path is rebuilt from the table every
        // frame (see LightModule::LightModule): the backend expects data already in half, because
        // it copies a GL_FLOAT image into the GL_RGBA16F texture verbatim instead of converting it
        if (_parameterImageHalf.valid())
        {
            const float* src = (const float*)_parameterImage->data();
            unsigned short* dst = (unsigned short*)_parameterImageHalf->data();
            for (int k = 0; k < 1024 * 4 * 4; ++k) dst[k] = floatToHalf(src[k]);
            _parameterImageHalf->dirty();
        }

        // Build the CPU-side light clusters and update the shader uniforms. The eye-space positions
        // used here are exactly the ones written to the parameter table above, so the cluster
        // assignment and the lighting result describe the same lights
        if (getClusterEnabled())
        {
            // The cluster grid has to be built with the same projection shape, viewport and depth
            // range the shader uses for getClusterIndex(), all of them taken from the G-Buffer
            // camera (see the view matrix above): its projection gives the frustum shape, while
            // the near/far actually applied to it is the one calculated in the G-Buffer pre-draw
            osg::Matrix proj; osg::Vec2s vp(1920, 1080); float zn = 0.1f, zf = 1000.0f;
            if (_pipeline.valid())
            {
                // The cluster grid has to match the viewport the lighting shader runs with,
                // which is the (possibly scaled down) G-Buffer resolution
                vp = _pipeline->getStageSize();
                float rs = _pipeline->getRenderScale();
                if (rs < 1.0f && rs > 0.0f)
                    vp.set((short)osg::maximum(1, (int)(vp.x() * rs)),
                           (short)osg::maximum(1, (int)(vp.y() * rs)));
                if (_pipeline->getDeferredCallback() != NULL)
                {
                    osg::Vec2d nf = _pipeline->getDeferredCallback()->getCalculatedNearFar();
                    if (nf.x() > 0.0 && nf.y() > nf.x()) { zn = (float)nf.x(); zf = (float)nf.y(); }
                }
            }

            if (viewCam != NULL) proj = viewCam->getProjectionMatrix();
            if (vp.x() <= 0 || vp.y() <= 0)
            {
                const osg::Viewport* viewport = (cam != NULL) ? cam->getViewport() : NULL;
                if (viewport != NULL) vp.set((short)viewport->width(), (short)viewport->height());
            }

            std::vector<LightCluster::Light> clusterLights;
            clusterLights.reserve(numData);
            for (size_t i = 0; i < numData; ++i)
            {
                LightGlobalManager::LightData& ld = resultLights[i];
                if (!ld.light) continue;
                bool unlimited = false;
                LightDrawable::Type t = ld.light->getType(unlimited);
                osg::Vec3 eyePos = ld.light->getPosition() * localToEye[i];
                clusterLights.push_back(LightCluster::Light(
                    (int)i, eyePos, ld.light->getRange(), t == LightDrawable::Directional));
            }

            if (_lightCluster->build(proj, vp, zn, zf, clusterLights))
            {
                const osg::Vec3i& gridSize = _lightCluster->getGridSize();
                _clusterEnabled->set(1);
                _clusterGrid->set(osg::Vec3((float)gridSize.x(), (float)gridSize.y(),
                                            (float)gridSize.z()));
                _clusterTile->set(_lightCluster->getTilePixels());
                _clusterDepth->set(_lightCluster->getNearFar());
            }
            else
                _clusterEnabled->set(0);
        }
        else
            _clusterEnabled->set(0);
    }

    int LightModule::applyTextureAndUniforms(Pipeline::Stage* stage,
                                             const std::string& prefix, int startU)
    {
        // The stage fed here is the one consuming the table, so it is also the right place to keep
        // it up to date: refreshing it in its pre-draw callback (instead of in the update
        // traversal) is what makes the eye-space light data match the camera matrices the shader
        // is going to use (see LightModule::updateLightTable)
        osg::Camera* stageCam = (stage != NULL) ? stage->camera.get() : NULL;
        if (stageCam != NULL && !_tableCamera.valid())
        {
            _tableCamera = stageCam;
#if OSG_VERSION_GREATER_THAN(3, 5, 9)
            stageCam->addPreDrawCallback(new LightTableCallback(this, stageCam));
#else
            stageCam->setPreDrawCallback(new LightTableCallback(this, stageCam));
#endif
        }

        if (_useTextureBuffer && _parameterBuffer.valid())
            stage->applyTexture(_parameterBuffer.get(), "LightParameterBuffer", startU);
        else
            stage->applyTexture(_parameterTex.get(), prefix, startU);

        stage->applyUniform(getLightNumber());
        stage->applyUniform(_clusterEnabled.get());
        if (_clusterSupported && _lightCluster.valid())
        {
            // The shader declares the cluster samplers whenever it was built with VERSE_LIGHT_CLUSTER,
            // and a backend that requires every declared sampler to be bound (WebGPU) rejects the
            // lighting draw otherwise, which shows up as a black frame and no GL/Dawn error. That is
            // why they are bound even while LightClusterEnabled is 0 (clustering disabled or no
            // successful build yet), where the shader's flat loop never samples them; ensureBindable()
            // gives the buffers a valid, zero-filled placeholder image in that case
            _lightCluster->ensureBindable();
            const bool clusterTBO = _lightCluster->getUseTextureBuffer();
            stage->applyTexture(_lightCluster->getIndexBuffer(),
                                clusterTBO ? "LightIndexBuffer" : "LightIndexMap", startU + 1);
            stage->applyTexture(_lightCluster->getClusterBuffer(),
                                clusterTBO ? "LightClusterBuffer" : "LightClusterMap", startU + 2);
            stage->applyUniform(_clusterGrid.get());
            stage->applyUniform(_clusterTile.get());
            stage->applyUniform(_clusterDepth.get());
            return startU + 3;
        }
        return startU + 1;
    }

    int LightModule::applyToStateSet(osg::StateSet* ss, osg::Camera* refreshCam,
                                     const std::string& prefix, int startU)
    {
        // Same registration rule as applyTextureAndUniforms(): only the first consumer gets the
        // pre-draw refresh callback; later ones (the deferred lighting stage and a forward state
        // set, for instance) share the same uniform objects and the table refreshed by it
        if (ss == NULL) return startU;
        if (refreshCam != NULL && !_tableCamera.valid())
        {
            _tableCamera = refreshCam;
#if OSG_VERSION_GREATER_THAN(3, 5, 9)
            refreshCam->addPreDrawCallback(new LightTableCallback(this, refreshCam));
#else
            refreshCam->setPreDrawCallback(new LightTableCallback(this, refreshCam));
#endif
        }

        if (_useTextureBuffer && _parameterBuffer.valid())
        {
            applyTextureAttributeAndModes(ss, startU, _parameterBuffer.get());
            ss->addUniform(new osg::Uniform("LightParameterBuffer", startU));
        }
        else
        {
            applyTextureAttributeAndModes(ss, startU, _parameterTex.get());
            ss->addUniform(new osg::Uniform(prefix.data(), startU));
        }
        ss->addUniform(getLightNumber());
        ss->addUniform(_clusterEnabled.get());
        if (_clusterSupported && _lightCluster.valid())
        {
            // Same rule as applyTextureAndUniforms(): the shader declares the cluster samplers when
            // built with VERSE_LIGHT_CLUSTER, so they have to be bound even while the flat loop runs
            _lightCluster->ensureBindable();
            const bool clusterTBO = _lightCluster->getUseTextureBuffer();
            applyTextureAttributeAndModes(ss, startU + 1, _lightCluster->getIndexBuffer());
            ss->addUniform(new osg::Uniform(clusterTBO ? "LightIndexBuffer" : "LightIndexMap",
                                            startU + 1));
            applyTextureAttributeAndModes(ss, startU + 2, _lightCluster->getClusterBuffer());
            ss->addUniform(new osg::Uniform(clusterTBO ? "LightClusterBuffer" : "LightClusterMap",
                                            startU + 2));
            ss->addUniform(_clusterGrid.get());
            ss->addUniform(_clusterTile.get());
            ss->addUniform(_clusterDepth.get());
            return startU + 3;
        }
        return startU + 1;
    }

    LightGlobalManager* LightGlobalManager::instance()
    {
        static osg::ref_ptr<LightGlobalManager> s_instance = new LightGlobalManager;
        return s_instance.get();
    }

    LightGlobalManager::LightGlobalManager()
    { _callback = new LightCullCallback; _dirty = false; }

    size_t LightGlobalManager::getSortedResult(std::vector<LightData>& result)
    {
        for (std::map<LightDrawable*, LightData>::iterator itr = _lights.begin();
             itr != _lights.end(); ++itr)
        { result.push_back(itr->second); }

        std::sort(result.begin(), result.end(),
                  [](const LightData& l, const LightData& r) {
            // TODO: more sort comparers, like distance-to-eye?
            return l.frameNo > r.frameNo;
        });
        return result.size();
    }

    void LightGlobalManager::remove(LightDrawable* light)
    {
        if (_lights.find(light) != _lights.end())
        { _lights.erase(_lights.find(light)); _dirty = true; }
    }

    void LightGlobalManager::prune(const osg::FrameStamp* fs, int outdatedFrames)
    {
        unsigned int frameNo = fs->getFrameNumber();
        for (std::map<LightDrawable*, LightData>::iterator itr = _lights.begin();
             itr != _lights.end();)
        {
            if ((itr->second.frameNo + outdatedFrames) >= frameNo) itr++;
            else { itr = _lights.erase(itr); _dirty = true; }
        }
    }
}
