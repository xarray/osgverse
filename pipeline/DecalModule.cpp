#include <osg/io_utils>
#include <osg/ValueObject>
#include <osg/Depth>
#include <osg/BlendFunc>
#include <osg/CullFace>
#include <osg/RenderInfo>
#include <osg/State>
#include <osg/Group>
#include <osg/StateSet>
#include <osg/Program>
#include <osg/Shader>
#include <osgDB/ReadFile>
#include <algorithm>
#include <sstream>
#include "Utilities.h"
#include "Pipeline.h"
#include "DecalModule.h"

namespace
{
    const char* decalQuadVertCode = {
        "VERSE_VS_OUT vec4 texCoord0;\n"
        "void main()\n"
        "{\n"
        "    texCoord0 = osg_MultiTexCoord0;\n"
        "    gl_Position = VERSE_MATRIX_MVP * osg_Vertex;\n"
        "}\n"
    };

    const char* decalLinearDepthFragCode = {
        "uniform sampler2D DecalDepthMap;\n"
        "uniform vec2 NearFarPlanes;\n"
        "uniform float IsOrtho;\n"
        "VERSE_FS_IN vec4 texCoord0;\n"
        "VERSE_FS_OUT vec4 fragData;\n"
        "void main()\n"
        "{\n"
        "    float d = VERSE_TEX2D(DecalDepthMap, texCoord0.st).r;\n"
        "    float z = -1.0;\n"
        "    if (d < 0.999999)\n"
        "    {\n"
        "        if (IsOrtho > 0.5)\n"
        "            z = mix(NearFarPlanes.x, NearFarPlanes.y, d);\n"
        "        else\n"
        "        {\n"
        "            float ndc = d * 2.0 - 1.0;\n"
        "            float denom = NearFarPlanes.y + NearFarPlanes.x\n"
        "                        - ndc * (NearFarPlanes.y - NearFarPlanes.x);\n"
        "            z = 2.0 * NearFarPlanes.x * NearFarPlanes.y / max(denom, 1e-6);\n"
        "        }\n"
        "    }\n"
        "    fragData = vec4(z, 0.0, 0.0, 1.0);\n"
        "    VERSE_FS_FINAL(fragData);\n"
        "}\n"
    };

    const char* decalCompositeFragCode = {
        "uniform sampler2D DecalColorMap;\n"
        "uniform sampler2D DecalLinearDepthMap;\n"
        "uniform sampler2D SceneDepthMap;\n"
        "uniform vec2 NearFarPlanes;\n"
        "uniform float IsOrtho, DepthBias, Intensity;\n"
        "uniform int UseDepthTest, IsProjector, DecalMapFlipY;\n"
        "uniform mat4 MainInvViewProj, ProjectorVP;\n"
        "uniform mat4 MainInvProj, ViewToProjectorVP;\n"
        "uniform vec2 ProjectorDepthRange;\n"
        "VERSE_FS_IN vec4 texCoord0;\n"
        "VERSE_FS_OUT vec4 fragData;\n"
        "float linearizeSceneDepth(float d)\n"
        "{\n"
        "    if (d >= 0.999999) return -1.0;\n"
        "    if (IsOrtho > 0.5)\n"
        "        return mix(NearFarPlanes.x, NearFarPlanes.y, d);\n"
        "    float ndc = d * 2.0 - 1.0;\n"
        "    float denom = NearFarPlanes.y + NearFarPlanes.x\n"
        "                - ndc * (NearFarPlanes.y - NearFarPlanes.x);\n"
        "    return 2.0 * NearFarPlanes.x * NearFarPlanes.y / max(denom, 1e-6);\n"
        "}\n"
        "void main()\n"
        "{\n"
        "    vec2 uv = texCoord0.st;\n"
        "    if (IsProjector > 0.5)\n"
        "    {\n"
        "        // Reconstruct the visible scene point in camera-relative view space (keeps\n"
        "        // float precision at earth scale), then transform directly into projector\n"
        "        // clip space (deferred-decal style projection).\n"
        "        float sd = VERSE_TEX2D(SceneDepthMap, uv).r;\n"
        "        if (sd >= 0.999999) discard;\n"
        "        vec4 viewH = MainInvProj * vec4(uv * 2.0 - 1.0, sd * 2.0 - 1.0, 1.0);\n"
        "        if (abs(viewH.w) < 1e-8) discard;\n"
        "        vec3 viewPos = viewH.xyz / viewH.w;\n"
        "        vec4 clip = ViewToProjectorVP * vec4(viewPos, 1.0);\n"
        "        if (abs(clip.w) < 1e-8) discard;\n"
        "        vec3 pndc = clip.xyz / clip.w;\n"
        "        if (pndc.x < -1.0 || pndc.x > 1.0 || pndc.y < -1.0 || pndc.y > 1.0 ||\n"
        "            pndc.z < -1.0 || pndc.z > 1.0) discard;\n"
        "        float dt = pndc.z * 0.5 + 0.5;\n"
        "        if (dt < ProjectorDepthRange.x || dt > ProjectorDepthRange.y) discard;\n"
        "        vec2 duv = pndc.xy * 0.5 + 0.5;\n"
        "        if (DecalMapFlipY > 0) duv.y = 1.0 - duv.y;\n"
        "        vec4 color = VERSE_TEX2D(DecalColorMap, duv);\n"
        "        if (color.a <= 0.001) discard;\n"
        "        color.a *= Intensity;\n"
        "        if (color.a <= 0.001) discard;\n"
        "        fragData = color;\n"
        "        VERSE_FS_FINAL(fragData);\n"
        "        return;\n"
        "    }\n"
        "    vec4 color = VERSE_TEX2D(DecalColorMap, uv);\n"
        "    float z = VERSE_TEX2D(DecalLinearDepthMap, uv).r;\n"
        "    if (z < 0.0 || color.a <= 0.001) discard;\n"
        "    color.a *= Intensity;\n"
        "    if (color.a <= 0.001) discard;\n"
        "    if (UseDepthTest > 0)\n"
        "    {\n"
        "        float sceneZ = linearizeSceneDepth(VERSE_TEX2D(SceneDepthMap, uv).r);\n"
        "        if (sceneZ > 0.0 && z > sceneZ + DepthBias) discard;\n"
        "    }\n"
        "    fragData = color;\n"
        "    VERSE_FS_FINAL(fragData);\n"
        "}\n"
    };

    osg::Program* createDecalProgram(const std::string& name, const char* vsCode,
                                     const char* fsCode)
    {
        int cxtVer = 0, glslVer = 0; osgVerse::guessOpenGLVersions(cxtVer, glslVer);
        osg::ref_ptr<osg::Program> prog = new osg::Program;
        osg::ref_ptr<osg::Shader> vs = new osg::Shader(osg::Shader::VERTEX, vsCode);
        osg::ref_ptr<osg::Shader> fs = new osg::Shader(osg::Shader::FRAGMENT, fsCode);
        vs->setName(name + "_VS"); fs->setName(name + "_FS");
        osgVerse::Pipeline::createShaderDefinitions(vs.get(), cxtVer, glslVer);
        osgVerse::Pipeline::createShaderDefinitions(fs.get(), cxtVer, glslVer);
        prog->addShader(vs.get()); prog->addShader(fs.get());
        prog->setName(name);
        return prog.release();
    }

    class DecalSyncCallback : public osg::NodeCallback
    {
    public:
        DecalSyncCallback(osgVerse::DecalModule* m) : _module(m) {}
        virtual void operator()(osg::Node* node, osg::NodeVisitor* nv)
        {
            osg::ref_ptr<osgVerse::DecalModule> module;
            if (_module.lock(module) && module.valid()) module->syncWithMainCamera();
            if (node && nv) traverse(node, nv);
        }

    protected:
        osg::observer_ptr<osgVerse::DecalModule> _module;
    };

    class SceneDepthCopyCallback : public osg::Camera::DrawCallback
    {
    public:
        SceneDepthCopyCallback(osgVerse::DecalModule* m) : _module(m) {}
        virtual void operator()(osg::RenderInfo& renderInfo) const
        {
            osg::ref_ptr<osgVerse::DecalModule> module;
            if (_module.lock(module) && module.valid()) module->copySceneDepth(renderInfo);
        }

    protected:
        osg::observer_ptr<osgVerse::DecalModule> _module;
    };
}

namespace osgVerse
{
    DecalModule::DecalModule(const std::string& name, Pipeline* pipeline)
    :   _pipeline(pipeline), _clearColor(0.0f, 0.0f, 0.0f, 0.0f),
        _projectorView(osg::Matrix::identity()), _projectorProjection(osg::Matrix::identity()),
        _mainInvViewProj(osg::Matrix::identity()), _mainInvProj(osg::Matrix::identity()),
        _viewToProjectorVP(osg::Matrix::identity()), _projectorDepthRange(0.0f, 1.0f),
        _nearPlane(0.1), _farPlane(1000.0), _isOrtho(false),
        _resolutionScale(1.0f), _depthBias(0.01f), _intensity(1.0f),
        _explicitWidth(0), _explicitHeight(0),
        _sceneVpX(0), _sceneVpY(0), _sceneVpW(1), _sceneVpH(1),
        _depthTestEnabled(true), _compositeEnabled(true),
        _useSceneDepthCopy(true), _externalFlipY(false),
        _compositeRenderOrder(10000), _mode(Overlay)
    {
        _nearFarUniform = new osg::Uniform("NearFarPlanes", osg::Vec2(0.1f, 1000.0f));
        _orthoUniform = new osg::Uniform("IsOrtho", 0.0f);
        _biasUniform = new osg::Uniform("DepthBias", _depthBias);
        _intensityUniform = new osg::Uniform("Intensity", _intensity);
        _useDepthTestUniform = new osg::Uniform("UseDepthTest", 1);
        _sceneDepthUniform = new osg::Uniform("SceneDepthMap", 2);
        _isProjectorUniform = new osg::Uniform("IsProjector", 0);
        _mainInvViewProjUniform = new osg::Uniform("MainInvViewProj", osg::Matrixf::identity());
        _projectorVPUniform = new osg::Uniform("ProjectorVP", osg::Matrixf::identity());
        _mainInvProjUniform = new osg::Uniform("MainInvProj", osg::Matrixf::identity());
        _viewToProjectorVPUniform = new osg::Uniform("ViewToProjectorVP", osg::Matrixf::identity());
        _projectorDepthRangeUniform = new osg::Uniform("ProjectorDepthRange",
                                                       osg::Vec2(0.0f, 1.0f));
        _mapFlipYUniform = new osg::Uniform("DecalMapFlipY", 0);
        if (pipeline) pipeline->addModule(name, this);

        // ---- shader programs used by the internal linearize / composite passes ----
        _linearProgram = createDecalProgram("DecalLinearDepth",
                                            decalQuadVertCode, decalLinearDepthFragCode);
        _compositeProgram = createDecalProgram("DecalComposite",
                                               decalQuadVertCode, decalCompositeFragCode);

        // ---- decal RTT camera (renders user decal scene) ----
        _decalCamera = new osg::Camera;
        _decalCamera->setName("DecalRTT");
        _decalCamera->setClearColor(_clearColor);
        _decalCamera->setClearMask(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        _decalCamera->setRenderTargetImplementation(osg::Camera::FRAME_BUFFER_OBJECT);
        _decalCamera->setRenderOrder(osg::Camera::PRE_RENDER, 0);
        _decalCamera->setReferenceFrame(osg::Transform::ABSOLUTE_RF);
        _decalCamera->setComputeNearFarMode(osg::Camera::DO_NOT_COMPUTE_NEAR_FAR);
        _decalCamera->setAllowEventFocus(false);
        _decalCamera->setImplicitBufferAttachmentMask(0, 0);

        // ---- linear depth pass ----
        _linearDepthCamera = new osg::Camera;
        _linearDepthCamera->setName("DecalLinearDepth");
        _linearDepthCamera->setClearColor(osg::Vec4(0.0f, 0.0f, 0.0f, 0.0f));
        _linearDepthCamera->setClearMask(GL_COLOR_BUFFER_BIT);
        _linearDepthCamera->setRenderTargetImplementation(osg::Camera::FRAME_BUFFER_OBJECT);
        _linearDepthCamera->setRenderOrder(osg::Camera::PRE_RENDER, 1);
        _linearDepthCamera->setReferenceFrame(osg::Transform::ABSOLUTE_RF);
        _linearDepthCamera->setProjectionMatrix(osg::Matrix::ortho2D(0.0, 1.0, 0.0, 1.0));
        _linearDepthCamera->setViewMatrix(osg::Matrix::identity());
        _linearDepthCamera->setComputeNearFarMode(osg::Camera::DO_NOT_COMPUTE_NEAR_FAR);
        _linearDepthCamera->setAllowEventFocus(false);
        _linearDepthCamera->setImplicitBufferAttachmentMask(0, 0);
        _linearDepthCamera->addChild(createScreenQuad(
            osg::Vec3(0.0f, 0.0f, 0.0f), 1.0f, 1.0f, osg::Vec4(0.0f, 0.0f, 1.0f, 1.0f)));
        {
            osg::StateSet* ss = _linearDepthCamera->getOrCreateStateSet();
            ss->setAttributeAndModes(_linearProgram.get(),
                osg::StateAttribute::ON | osg::StateAttribute::OVERRIDE);
            ss->setMode(GL_DEPTH_TEST, osg::StateAttribute::OFF | osg::StateAttribute::OVERRIDE);
            ss->setMode(GL_BLEND, osg::StateAttribute::OFF | osg::StateAttribute::OVERRIDE);
            ss->setMode(GL_CULL_FACE, osg::StateAttribute::OFF | osg::StateAttribute::OVERRIDE);
            ss->addUniform(new osg::Uniform("DecalDepthMap", 0));
            ss->addUniform(_nearFarUniform.get());
            ss->addUniform(_orthoUniform.get());
        }

        // ---- composite pass (POST_RENDER, no clears, blends over the main framebuffer) ----
        _compositeCamera = new osg::Camera;
        _compositeCamera->setName("DecalComposite");
        _compositeCamera->setClearMask(0);
        _compositeCamera->setRenderOrder(osg::Camera::POST_RENDER, _compositeRenderOrder);
        _compositeCamera->setReferenceFrame(osg::Transform::ABSOLUTE_RF);
        _compositeCamera->setProjectionMatrix(osg::Matrix::ortho2D(0.0, 1.0, 0.0, 1.0));
        _compositeCamera->setViewMatrix(osg::Matrix::identity());
        _compositeCamera->setComputeNearFarMode(osg::Camera::DO_NOT_COMPUTE_NEAR_FAR);
        _compositeCamera->setAllowEventFocus(false);
        _compositeCamera->addChild(createScreenQuad(
            osg::Vec3(0.0f, 0.0f, 0.0f), 1.0f, 1.0f, osg::Vec4(0.0f, 0.0f, 1.0f, 1.0f)));
        {
            osg::StateSet* ss = _compositeCamera->getOrCreateStateSet();
            ss->setAttributeAndModes(_compositeProgram.get(),
                osg::StateAttribute::ON | osg::StateAttribute::OVERRIDE);
            ss->setAttributeAndModes(new osg::Depth(osg::Depth::ALWAYS, 0.0, 1.0, false),
                osg::StateAttribute::ON | osg::StateAttribute::OVERRIDE);
            ss->setMode(GL_DEPTH_TEST, osg::StateAttribute::OFF | osg::StateAttribute::OVERRIDE);
            ss->setMode(GL_BLEND, osg::StateAttribute::ON | osg::StateAttribute::OVERRIDE);
            ss->setAttributeAndModes(new osg::BlendFunc(
                GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA),
                osg::StateAttribute::ON | osg::StateAttribute::OVERRIDE);
            ss->setMode(GL_CULL_FACE, osg::StateAttribute::OFF | osg::StateAttribute::OVERRIDE);
            ss->addUniform(new osg::Uniform("DecalColorMap", 0));
            ss->addUniform(new osg::Uniform("DecalLinearDepthMap", 1));
            ss->addUniform(_sceneDepthUniform.get());
            ss->addUniform(_nearFarUniform.get());
            ss->addUniform(_orthoUniform.get());
            ss->addUniform(_biasUniform.get());
            ss->addUniform(_intensityUniform.get());
            ss->addUniform(_useDepthTestUniform.get());
            ss->addUniform(_isProjectorUniform.get());
            ss->addUniform(_mainInvViewProjUniform.get());
            ss->addUniform(_projectorVPUniform.get());
            ss->addUniform(_mainInvProjUniform.get());
            ss->addUniform(_viewToProjectorVPUniform.get());
            ss->addUniform(_projectorDepthRangeUniform.get());
            ss->addUniform(_mapFlipYUniform.get());
        }
        _depthCopyCallback = new SceneDepthCopyCallback(this);
        _compositeCamera->setPreDrawCallback(_depthCopyCallback.get());

        // ---- sync node: copies the main camera setup during main cull traversal ----
        _syncNode = new osg::Node;
        _syncNode->setName("DecalSync");
        _syncNode->setCullCallback(new DecalSyncCallback(this));

        // Create initial textures/cameras; syncWithMainCamera() will resize them to the viewport.
        initializeTextures(1024, 720);
        initializeSceneDepthTexture(1024, 720);
    }

    DecalModule::~DecalModule()
    {
        if (_pipeline.valid()) _pipeline->removeModule(this);
    }

    void DecalModule::setMode(Mode mode)
    {
        _mode = mode;
        if (_isProjectorUniform.valid())
            _isProjectorUniform->set((mode == Projector) ? 1 : 0);
        if (_decalCamera.valid())
            _decalCamera->setNodeMask(_externalColorMap.valid() ? 0u : ~0u);
        if (_linearDepthCamera.valid())
            _linearDepthCamera->setNodeMask(
                (mode == Overlay && !_externalColorMap.valid()) ? ~0u : 0u);
        updateUniforms();
    }

    void DecalModule::setProjectorMatrices(const osg::Matrix& view, const osg::Matrix& projection)
    {
        _projectorView = view; _projectorProjection = projection;
        if (_projectorVPUniform.valid())
            _projectorVPUniform->set(osg::Matrixf(_projectorView * _projectorProjection));
    }

    void DecalModule::setProjectorViewMatrix(const osg::Matrix& view)
    { setProjectorMatrices(view, _projectorProjection); }

    void DecalModule::setProjectorProjectionMatrix(const osg::Matrix& projection)
    { setProjectorMatrices(_projectorView, projection); }

    void DecalModule::setProjectorDepthRange(float minT, float maxT)
    {
        if (maxT < minT) std::swap(minT, maxT);
        _projectorDepthRange.set(osg::clampBetween(minT, 0.0f, 1.0f),
                                 osg::clampBetween(maxT, 0.0f, 1.0f));
        if (_projectorDepthRangeUniform.valid())
            _projectorDepthRangeUniform->set(_projectorDepthRange);
    }

    void DecalModule::setSceneDepthTexture(osg::Texture2D* tex, bool copyFromFramebuffer)
    {
        if (tex == NULL || copyFromFramebuffer)
        {
            _useSceneDepthCopy = true;
            return;
        }
        _useSceneDepthCopy = false;
        _sceneDepthTexture = tex;
        if (_compositeCamera.valid())
            applyTextureAttributeAndModes(_compositeCamera->getOrCreateStateSet(), 2,
                                          _sceneDepthTexture.get(), osg::StateAttribute::ON);
    }

    void DecalModule::setDecalScene(osg::Node* scene)
    {
        if (_decalCamera.valid())
        {
            for (unsigned int i = _decalCamera->getNumChildren(); i > 0; --i)
                _decalCamera->removeChild(i - 1);
        }
        _decalScene = scene;
        if (_decalCamera.valid() && scene) _decalCamera->addChild(scene);
    }

    void DecalModule::setDecalColorMap(osg::Texture2D* tex, bool flipY)
    {
        _externalColorMap = tex;
        _externalFlipY = flipY;
        if (_decalCamera.valid())
            _decalCamera->setNodeMask(tex ? 0u : ~0u);
        if (_linearDepthCamera.valid())
            _linearDepthCamera->setNodeMask(
                (_mode == Overlay && !tex) ? ~0u : 0u);
        if (_compositeCamera.valid())
        {
            osg::StateSet* ss = _compositeCamera->getOrCreateStateSet();
            applyTextureAttributeAndModes(ss, 0, getDecalColorMap(), osg::StateAttribute::ON);
        }
        updateUniforms();
    }

    void DecalModule::setCompositeRenderOrder(int order)
    {
        _compositeRenderOrder = order;
        if (_compositeCamera.valid())
            _compositeCamera->setRenderOrder(osg::Camera::POST_RENDER, order);
    }

    void DecalModule::setDecalResolution(int width, int height)
    {
        if (width > 0 && height > 0)
        {
            _explicitWidth = width; _explicitHeight = height;
            initializeTextures(width, height);
        }
        else
        {
            _explicitWidth = 0; _explicitHeight = 0;
        }
    }

    void DecalModule::setResolutionScale(float scale)
    {
        _resolutionScale = (scale > 0.05f) ? scale : 0.05f;
    }

    void DecalModule::setDepthBias(float worldBias)
    {
        _depthBias = worldBias;
        updateUniforms();
    }

    void DecalModule::setIntensity(float intensity)
    {
        _intensity = intensity;
        updateUniforms();
    }

    void DecalModule::setDepthTestEnabled(bool on)
    {
        _depthTestEnabled = on;
        updateUniforms();
    }

    void DecalModule::setDecalClearColor(const osg::Vec4& c)
    {
        _clearColor = c;
        if (_decalCamera.valid()) _decalCamera->setClearColor(c);
    }

    void DecalModule::setCompositeEnabled(bool on)
    {
        _compositeEnabled = on;
        if (_compositeCamera.valid()) _compositeCamera->setNodeMask(on ? ~0u : 0u);
    }

    void DecalModule::setGraphicsContext(osg::GraphicsContext* gc)
    {
        if (_decalCamera.valid()) _decalCamera->setGraphicsContext(gc);
        if (_linearDepthCamera.valid()) _linearDepthCamera->setGraphicsContext(gc);
        if (_compositeCamera.valid()) _compositeCamera->setGraphicsContext(gc);
    }

    osg::Node* DecalModule::getStandaloneRoot()
    {
        if (!_standaloneRoot.valid())
        {
            _standaloneRoot = new osg::Group;
            _standaloneRoot->setName("DecalStandaloneRoot");
            _standaloneRoot->addChild(_syncNode.get());
            _standaloneRoot->addChild(_decalCamera.get());
            _standaloneRoot->addChild(_linearDepthCamera.get());
            _standaloneRoot->addChild(_compositeCamera.get());
        }
        return _standaloneRoot.get();
    }

    void DecalModule::initializeTextures(int width, int height)
    {
        if (width < 1) width = 1; if (height < 1) height = 1;
        int glVer = 0, glslVer = 0; guessOpenGLVersions(glVer, glslVer);
        _size.set(width, height);

        _colorTexture = static_cast<osg::Texture2D*>(
            Pipeline::createTexture(Pipeline::RGBA_INT8, width, height, glVer));
        _colorTexture->setFilter(osg::Texture2D::MIN_FILTER, osg::Texture2D::LINEAR);
        _colorTexture->setFilter(osg::Texture2D::MAG_FILTER, osg::Texture2D::LINEAR);
        _colorTexture->setWrap(osg::Texture2D::WRAP_S, osg::Texture2D::CLAMP_TO_EDGE);
        _colorTexture->setWrap(osg::Texture2D::WRAP_T, osg::Texture2D::CLAMP_TO_EDGE);

        _depthTexture = static_cast<osg::Texture2D*>(
            Pipeline::createTexture(Pipeline::DEPTH32, width, height, glVer));
        _depthTexture->setFilter(osg::Texture2D::MIN_FILTER, osg::Texture2D::NEAREST);
        _depthTexture->setFilter(osg::Texture2D::MAG_FILTER, osg::Texture2D::NEAREST);
        _depthTexture->setWrap(osg::Texture2D::WRAP_S, osg::Texture2D::CLAMP_TO_EDGE);
        _depthTexture->setWrap(osg::Texture2D::WRAP_T, osg::Texture2D::CLAMP_TO_EDGE);

        _linearDepthTexture = static_cast<osg::Texture2D*>(
            Pipeline::createTexture(Pipeline::R_FLOAT32, width, height, glVer));
        _linearDepthTexture->setFilter(osg::Texture2D::MIN_FILTER, osg::Texture2D::NEAREST);
        _linearDepthTexture->setFilter(osg::Texture2D::MAG_FILTER, osg::Texture2D::NEAREST);
        _linearDepthTexture->setWrap(osg::Texture2D::WRAP_S, osg::Texture2D::CLAMP_TO_EDGE);
        _linearDepthTexture->setWrap(osg::Texture2D::WRAP_T, osg::Texture2D::CLAMP_TO_EDGE);

        if (_decalCamera.valid())
        {
            _decalCamera->detach(osg::Camera::COLOR_BUFFER0);
            _decalCamera->detach(osg::Camera::DEPTH_BUFFER);
            _decalCamera->attach(osg::Camera::COLOR_BUFFER0, _colorTexture.get());
            _decalCamera->attach(osg::Camera::DEPTH_BUFFER, _depthTexture.get());
            _decalCamera->setViewport(0, 0, width, height);
        }

        if (_linearDepthCamera.valid())
        {
            _linearDepthCamera->detach(osg::Camera::COLOR_BUFFER0);
            _linearDepthCamera->attach(osg::Camera::COLOR_BUFFER0, _linearDepthTexture.get());
            _linearDepthCamera->setViewport(0, 0, width, height);
            osg::StateSet* ss = _linearDepthCamera->getOrCreateStateSet();
            applyTextureAttributeAndModes(ss, 0, _depthTexture.get(), osg::StateAttribute::ON);
        }

        if (_compositeCamera.valid())
        {
            osg::StateSet* ss = _compositeCamera->getOrCreateStateSet();
            applyTextureAttributeAndModes(ss, 0, getDecalColorMap(), osg::StateAttribute::ON);
            applyTextureAttributeAndModes(ss, 1, _linearDepthTexture.get(), osg::StateAttribute::ON);
            if (_sceneDepthTexture.valid())
                applyTextureAttributeAndModes(ss, 2, _sceneDepthTexture.get(), osg::StateAttribute::ON);
        }
    }

    void DecalModule::initializeSceneDepthTexture(int width, int height)
    {
        if (!_useSceneDepthCopy) return;
        if (width < 1) width = 1; if (height < 1) height = 1;
        if (_sceneDepthTexture.valid() && _sceneDepthSize.x() == width &&
            _sceneDepthSize.y() == height) return;
        _sceneDepthSize.set(width, height);

        _sceneDepthTexture = new osg::Texture2D;
        _sceneDepthTexture->setTextureSize(width, height);
#if defined(OSG_GLES2_AVAILABLE) || defined(OSG_GLES3_AVAILABLE)
        _sceneDepthTexture->setInternalFormat(GL_DEPTH_COMPONENT);
#else
        _sceneDepthTexture->setInternalFormat(GL_DEPTH_COMPONENT24);
#endif
        _sceneDepthTexture->setSourceFormat(GL_DEPTH_COMPONENT);
        _sceneDepthTexture->setFilter(osg::Texture2D::MIN_FILTER, osg::Texture2D::NEAREST);
        _sceneDepthTexture->setFilter(osg::Texture2D::MAG_FILTER, osg::Texture2D::NEAREST);
        _sceneDepthTexture->setWrap(osg::Texture2D::WRAP_S, osg::Texture2D::CLAMP_TO_EDGE);
        _sceneDepthTexture->setWrap(osg::Texture2D::WRAP_T, osg::Texture2D::CLAMP_TO_EDGE);
        if (_compositeCamera.valid())
            applyTextureAttributeAndModes(_compositeCamera->getOrCreateStateSet(), 2,
                                          _sceneDepthTexture.get(), osg::StateAttribute::ON);
    }

    void DecalModule::copySceneDepth(osg::RenderInfo& renderInfo)
    {
        if (!_useSceneDepthCopy || !_sceneDepthTexture.valid()) return;
        osg::State* state = renderInfo.getState(); if (state == NULL) return;
        if (_sceneVpW < 1 || _sceneVpH < 1) return;

        unsigned int oldUnit = state->getActiveTextureUnit();
        state->setActiveTextureUnit(0);
        _sceneDepthTexture->copyTexSubImage2D(*state, 0, 0,
                                              _sceneVpX, _sceneVpY,
                                              _sceneVpW, _sceneVpH);
        state->setActiveTextureUnit(oldUnit);
    }

    void DecalModule::updateUniforms()
    {
        if (_nearFarUniform.valid())
            _nearFarUniform->set(osg::Vec2((float)_nearPlane, (float)_farPlane));
        if (_orthoUniform.valid()) _orthoUniform->set(_isOrtho ? 1.0f : 0.0f);
        if (_biasUniform.valid()) _biasUniform->set(_depthBias);
        if (_intensityUniform.valid()) _intensityUniform->set(_intensity);
        if (_useDepthTestUniform.valid()) _useDepthTestUniform->set(_depthTestEnabled ? 1 : 0);
        if (_isProjectorUniform.valid())
            _isProjectorUniform->set((_mode == Projector) ? 1 : 0);
        if (_mainInvViewProjUniform.valid())
            _mainInvViewProjUniform->set(osg::Matrixf(_mainInvViewProj));
        if (_projectorVPUniform.valid())
            _projectorVPUniform->set(osg::Matrixf(_projectorView * _projectorProjection));
        if (_mainInvProjUniform.valid())
            _mainInvProjUniform->set(osg::Matrixf(_mainInvProj));
        if (_viewToProjectorVPUniform.valid())
            _viewToProjectorVPUniform->set(osg::Matrixf(_viewToProjectorVP));
        if (_projectorDepthRangeUniform.valid())
            _projectorDepthRangeUniform->set(_projectorDepthRange);
        if (_mapFlipYUniform.valid())
            _mapFlipYUniform->set(_externalFlipY ? 1 : 0);

        for (std::map<std::string, BoundUniforms>::iterator itr = _boundUniforms.begin();
             itr != _boundUniforms.end(); ++itr)
        {
            BoundUniforms& b = itr->second;
            if (b.depthParams.valid())
                b.depthParams->set(osg::Vec2((float)_nearPlane, (float)_farPlane));
            if (b.isOrtho.valid()) b.isOrtho->set(_isOrtho ? 1.0f : 0.0f);
            if (b.depthBias.valid()) b.depthBias->set(_depthBias);
            if (b.intensity.valid()) b.intensity->set(_intensity);
            if (b.isProjector.valid())
                b.isProjector->set((_mode == Projector) ? 1 : 0);
            if (b.mainInvVP.valid()) b.mainInvVP->set(osg::Matrixf(_mainInvViewProj));
            if (b.projectorVP.valid())
                b.projectorVP->set(osg::Matrixf(_projectorView * _projectorProjection));
            if (b.mainInvProj.valid())
                b.mainInvProj->set(osg::Matrixf(_mainInvProj));
            if (b.viewToProjectorVP.valid())
                b.viewToProjectorVP->set(osg::Matrixf(_viewToProjectorVP));
            if (b.projectorDepthRange.valid())
                b.projectorDepthRange->set(_projectorDepthRange);
            if (b.mapFlipY.valid()) b.mapFlipY->set(_externalFlipY ? 1 : 0);
        }
    }

    void DecalModule::syncWithMainCamera()
    {
        osg::Camera* mainCam = _mainCamera.get();
        if (!mainCam || !_decalCamera.valid()) return;

        osg::Viewport* vp = mainCam->getViewport();
        int winW = vp ? (int)(vp->width() + 0.5) : 0;
        int winH = vp ? (int)(vp->height() + 0.5) : 0;
        if (winW <= 0 || winH <= 0)
        {
            osg::GraphicsContext* gc = mainCam->getGraphicsContext();
            if (gc && gc->getTraits())
            { winW = gc->getTraits()->width; winH = gc->getTraits()->height; }
        }
        if (winW <= 0 || winH <= 0) return;

        int decW = _explicitWidth, decH = _explicitHeight;
        if (decW <= 0 || decH <= 0)
        {
            decW = (int)(winW * _resolutionScale + 0.5f);
            decH = (int)(winH * _resolutionScale + 0.5f);
        }
        if (decW < 1) decW = 1; if (decH < 1) decH = 1;
        if (_size.x() != decW || _size.y() != decH) initializeTextures(decW, decH);
        if (_useSceneDepthCopy && (_sceneDepthSize.x() != winW || _sceneDepthSize.y() != winH))
            initializeSceneDepthTexture(winW, winH);

        osg::Matrixd view = mainCam->getViewMatrix();
        osg::Matrixd proj = mainCam->getProjectionMatrix();
        osg::Matrixd invVP = osg::Matrixd::inverse(view * proj);
        _mainInvViewProj = osg::Matrix(invVP);
        _mainInvProj = osg::Matrix(osg::Matrixd::inverse(proj));
        osg::Matrixd viewToProjectorVP = osg::Matrixd::inverse(view)
                                       * osg::Matrixd(_projectorView)
                                       * osg::Matrixd(_projectorProjection);
        _viewToProjectorVP = osg::Matrix(viewToProjectorVP);

        if (_mode == Projector)
        {
            _decalCamera->setViewMatrix(osg::Matrixd(_projectorView));
            _decalCamera->setProjectionMatrix(osg::Matrixd(_projectorProjection));
        }
        else
        {
            _decalCamera->setViewMatrix(view);
            _decalCamera->setProjectionMatrix(proj);
        }
        _decalCamera->setViewport(0, 0, decW, decH);
        _decalCamera->setNodeMask(_externalColorMap.valid() ? 0u : ~0u);

        if (_linearDepthCamera.valid())
        {
            _linearDepthCamera->setViewMatrix(osg::Matrix::identity());
            _linearDepthCamera->setProjectionMatrix(osg::Matrix::ortho2D(0.0, 1.0, 0.0, 1.0));
            _linearDepthCamera->setViewport(0, 0, decW, decH);
            _linearDepthCamera->setNodeMask(
                (_mode == Overlay && !_externalColorMap.valid()) ? ~0u : 0u);
        }
        if (_compositeCamera.valid())
        {
            if (_compositeEnabled) _compositeCamera->setNodeMask(~0u);
            else _compositeCamera->setNodeMask(0);
            if (vp) _compositeCamera->setViewport(vp->x(), vp->y(), vp->width(), vp->height());
            else _compositeCamera->setViewport(0, 0, winW, winH);
        }

        if (vp)
        {
            _sceneVpX = (int)(vp->x() + 0.5); _sceneVpY = (int)(vp->y() + 0.5);
        }
        else { _sceneVpX = 0; _sceneVpY = 0; }
        _sceneVpW = winW; _sceneVpH = winH;

        double fov = 0.0, aspect = 1.0, zn = 0.1, zf = 1000.0;
        double left = 0.0, right = 1.0, bottom = 0.0, top = 1.0;
        if (proj.getPerspective(fov, aspect, zn, zf))
            _isOrtho = false;
        else if (proj.getOrtho(left, right, bottom, top, zn, zf))
            _isOrtho = true;
        else { zn = 0.1; zf = 1000.0; _isOrtho = false; }
        if (!(zf > zn)) { zn = 0.1; zf = 1000.0; }
        _nearPlane = zn; _farPlane = zf;
        updateUniforms();
    }

    int DecalModule::applyTextureAndUniforms(osg::StateSet* ss, const std::string& prefix, int startU)
    {
        if (!ss) return startU;
        int unit = startU;
        if (getDecalColorMap())
        {
            applyTextureAttributeAndModes(ss, unit, getDecalColorMap(), osg::StateAttribute::ON);
            ss->addUniform(new osg::Uniform((prefix + "ColorMap").c_str(), unit));
            ++unit;
        }
        if (_linearDepthTexture.valid())
        {
            applyTextureAttributeAndModes(ss, unit, _linearDepthTexture.get(), osg::StateAttribute::ON);
            ss->addUniform(new osg::Uniform((prefix + "LinearDepthMap").c_str(), unit));
            ++unit;
        }
        if (_sceneDepthTexture.valid())
        {
            applyTextureAttributeAndModes(ss, unit, _sceneDepthTexture.get(), osg::StateAttribute::ON);
            ss->addUniform(new osg::Uniform((prefix + "SceneDepthMap").c_str(), unit));
            ++unit;
        }

        BoundUniforms& b = _boundUniforms[prefix];
        if (!b.depthParams.valid())
        {
            b.depthParams = new osg::Uniform((prefix + "DepthParams").c_str(), osg::Vec2(0.1f, 1000.0f));
            b.isOrtho = new osg::Uniform((prefix + "IsOrtho").c_str(), 0.0f);
            b.depthBias = new osg::Uniform((prefix + "DepthBias").c_str(), _depthBias);
            b.intensity = new osg::Uniform((prefix + "Intensity").c_str(), _intensity);
            b.isProjector = new osg::Uniform((prefix + "IsProjector").c_str(), 0);
            b.mainInvVP = new osg::Uniform((prefix + "MainInvViewProj").c_str(), osg::Matrixf::identity());
            b.projectorVP = new osg::Uniform((prefix + "ProjectorVP").c_str(), osg::Matrixf::identity());
            b.mainInvProj = new osg::Uniform((prefix + "MainInvProj").c_str(), osg::Matrixf::identity());
            b.viewToProjectorVP = new osg::Uniform((prefix + "ViewToProjectorVP").c_str(),
                                                   osg::Matrixf::identity());
            b.projectorDepthRange = new osg::Uniform((prefix + "ProjectorDepthRange").c_str(),
                                                     osg::Vec2(0.0f, 1.0f));
            b.mapFlipY = new osg::Uniform((prefix + "DecalMapFlipY").c_str(), 0);
        }
        osg::Uniform* uniforms[] = { b.depthParams.get(), b.isOrtho.get(),
                                     b.depthBias.get(), b.intensity.get(),
                                     b.isProjector.get(), b.mainInvVP.get(),
                                     b.projectorVP.get(), b.mainInvProj.get(),
                                     b.viewToProjectorVP.get(), b.projectorDepthRange.get(),
                                     b.mapFlipY.get() };
        for (size_t i = 0; i < sizeof(uniforms) / sizeof(uniforms[0]); ++i)
        {
            osg::Uniform* old = ss->getUniform(uniforms[i]->getName());
            if (old) ss->removeUniform(old);
            ss->addUniform(uniforms[i]);
        }
        updateUniforms();
        return unit;
    }

    void DecalModule::operator()(osg::Node* node, osg::NodeVisitor* nv)
    {
        syncWithMainCamera();
        if (node && nv) traverse(node, nv);
    }
}
