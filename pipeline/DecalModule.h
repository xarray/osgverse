#ifndef MANA_PP_DECAL_MODULE_HPP
#define MANA_PP_DECAL_MODULE_HPP

#include <osg/Camera>
#include <osg/RenderInfo>
#include <osg/Texture2D>
#include <osg/Uniform>
#include <osg/Version>
#include <map>
#include "Pipeline.h"

namespace osgVerse
{
    /** Screen-space decal / camera-aligned overlay module (first version).

        The module renders a user-supplied "decal scene" from the same view and projection as
        the main camera into:
        - an RGBA color texture,
        - a normalized depth texture,
        - an R_FLOAT32 linear view-space distance texture.

        In standalone mode getStandaloneRoot() returns a group containing the decal RTT camera,
        a full-screen pass linearizing the depth into the float distance texture, and a
        POST_RENDER composite camera. Before compositing, the main framebuffer depth is copied
        into a scene depth texture (or an external depth texture can be supplied, e.g. from the
        deferred pipeline). The composite pass compares/reconstructs against that scene depth
        and blends the decal over the main framebuffer, without writing gl_FragDepth or relying
        on the hardware depth test.

        Two projection modes are supported:
        - Overlay: the decal camera matches the main camera; the overlay color is compared per
          pixel against the scene depth (with an optional world-unit bias). This is the
          camera-aligned overlay used for line/vector overlays.
        - Projector: a deferred-decal style projector volume. The decal scene is rendered from
          the projector view/projection into the decal map; the composite reconstructs the scene
          world position from the main depth, maps it through the projector view-projection and
          samples the decal map inside the projector volume. This paints the decal on the scene
          surface below/around the projector instead of looking like the object body itself.
          An existing 2D texture can be used directly as the decal map with setDecalColorMap(),
          skipping the decal RTT camera (e.g. for pasting an image or WMS tile).

        Usage (standalone, with a plain osgViewer):
          osg::ref_ptr<osgVerse::DecalModule> decal = new osgVerse::DecalModule("Decal", NULL);
          decal->setMainCamera(viewer.getCamera());
          decal->setDecalScene(contentNode);
          decal->setDepthBias(0.01f);   // Overlay mode: world units toward the eye
          root->addChild(decal->getStandaloneRoot());
        For Projector mode additionally call setMode(Projector) and setProjectorMatrices()
        every frame before viewer.frame().

        The main camera should use DO_NOT_COMPUTE_NEAR_FAR (with a projection already set, or
        recomputed in a Viewer::updateTraversal() override) so the decal camera can copy exactly
        the same matrices during cull traversal. A plain osgViewer should also use
        SingleThreaded (viewer.setThreadingModel(osgViewer::Viewer::SingleThreaded)): the sync
        node updates the decal cameras while the main camera is being culled, which must not run
        concurrently with a separate draw thread using the previous frame's camera state.

        For pipeline integration the module is also a RenderingModuleBase: the decal textures,
        projector matrices and parameters can be bound to a custom shader with
        applyTextureAndUniforms().
    */
    class DecalModule : public RenderingModuleBase
    {
    public:
        enum Mode
        {
            Overlay = 0,   // overlay camera matches the main camera, screen-space projection
            Projector = 1  // world-space decal projector, sampled by reconstructed scene position
        };

        DecalModule(const std::string& name, Pipeline* pipeline = NULL);
        virtual DecalModule* asDecalModule() { return this; }

        /** Select the decal projection mode. Overlay is the original camera-aligned mode;
            Projector follows a deferred-decal style projector volume. */
        void setMode(Mode mode);
        Mode getMode() const { return _mode; }

        /** Projector matrix setup (Projector mode). The decal scene is rendered with this
            view/projection into the decal map, and scene world positions are transformed by
            (view * projection) to sample it. */
        void setProjectorMatrices(const osg::Matrix& view, const osg::Matrix& projection);
        void setProjectorViewMatrix(const osg::Matrix& view);
        void setProjectorProjectionMatrix(const osg::Matrix& projection);
        const osg::Matrix& getProjectorViewMatrix() const { return _projectorView; }
        const osg::Matrix& getProjectorProjectionMatrix() const { return _projectorProjection; }

        /** Normalized depth range [min, max] of the projector volume that accepts decal
            fragments (0 = projector near plane, 1 = projector far plane). Default: [0, 1]. */
        void setProjectorDepthRange(float minT, float maxT);
        osg::Vec2 getProjectorDepthRange() const { return _projectorDepthRange; }

        /** Supply an existing main-scene depth texture (e.g. from the deferred pipeline).
            Passing NULL or copyFromFramebuffer=true restores the standalone default, which
            copies the main framebuffer depth into an internal texture before compositing. */
        void setSceneDepthTexture(osg::Texture2D* tex, bool copyFromFramebuffer = false);

        /** Decal content rendered by the decal camera. It can be any OSG sub-scene. */
        void setDecalScene(osg::Node* scene);
        osg::Node* getDecalScene() const { return _decalScene.get(); }

        /** Use an existing 2D texture directly as the decal color map (Projector mode), skipping
            the internal decal RTT camera. Useful for pasting an image or WMS/WFS tile onto a
            projector volume. Pass NULL to restore the internal decal RTT map. */
        void setDecalColorMap(osg::Texture2D* tex, bool flipY = false);
        osg::Texture2D* getDecalColorMap() const
        { return _externalColorMap.valid() ? _externalColorMap.get() : _colorTexture.get(); }

        /** Main camera whose view / projection / viewport the decal camera follows. */
        void setMainCamera(osg::Camera* cam) { _mainCamera = cam; }
        osg::Camera* getMainCamera() const { return _mainCamera.get(); }

        /** Decal map resolution. A width or height <= 0 means "follow the main viewport"
            multiplied by the resolution scale (the default). */
        void setDecalResolution(int width, int height);
        void setResolutionScale(float scale);
        osg::Vec2s getDecalResolution() const { return _size; }

        /** Linear depth bias in view-space world units. Positive values move the decal toward
            the eye so coplanar decal content passes the depth test; larger values also let
            vectors drape over raised terrain. Default: 0.01 */
        void setDepthBias(float worldBias);
        float getDepthBias() const { return _depthBias; }

        /** Alpha multiplier of the composite result. Default: 1.0 */
        void setIntensity(float intensity);
        float getIntensity() const { return _intensity; }

        /** Enable/disable the hardware depth test of the standalone composite pass.
            Enabled by default. */
        void setDepthTestEnabled(bool on);
        bool getDepthTestEnabled() const { return _depthTestEnabled; }

        /** Clear color of the decal RTT camera (alpha 0 by default = transparent background). */
        void setDecalClearColor(const osg::Vec4& c);
        const osg::Vec4& getDecalClearColor() const { return _clearColor; }

        /** Enable/disable rendering of the standalone composite camera. Default: enabled. */
        void setCompositeEnabled(bool on);

        /** Render order of the standalone composite camera when multiple decal layers are used.
            Default: 10000 (POST_RENDER). */
        void setCompositeRenderOrder(int order);

        /** Optional graphics context for the internal RTT cameras. In a plain viewer they can
            inherit the viewer's context, so this is mainly useful with the pipeline. */
        void setGraphicsContext(osg::GraphicsContext* gc);

        /** Accessors for pipeline / custom shader integration. */
        osg::Texture2D* getColorTexture() { return _colorTexture.get(); }
        const osg::Texture2D* getColorTexture() const { return _colorTexture.get(); }
        osg::Texture2D* getDepthTexture() { return _depthTexture.get(); }
        const osg::Texture2D* getDepthTexture() const { return _depthTexture.get(); }
        osg::Texture2D* getLinearDepthTexture() { return _linearDepthTexture.get(); }
        const osg::Texture2D* getLinearDepthTexture() const { return _linearDepthTexture.get(); }

        osg::Camera* getDecalCamera() { return _decalCamera.get(); }
        osg::Camera* getLinearDepthCamera() { return _linearDepthCamera.get(); }
        osg::Camera* getCompositeCamera() { return _compositeCamera.get(); }
        osg::Node* getSyncNode() { return _syncNode.get(); }

        /** Group containing sync node + decal camera + linear depth camera + composite camera.
            Add it to the scene root after the main scene for standalone use. */
        osg::Node* getStandaloneRoot();

        /** Bind decal textures and uniforms for custom shaders:
            - textures at consecutive units with samplers <prefix>ColorMap,
              <prefix>LinearDepthMap and <prefix>SceneDepthMap
            - uniforms <prefix>DepthParams (vec2 near, far), <prefix>IsOrtho,
              <prefix>DepthBias, <prefix>Intensity, <prefix>IsProjector,
              <prefix>MainInvViewProj, <prefix>ProjectorVP, <prefix>MainInvProj,
              <prefix>ViewToProjectorVP, <prefix>ProjectorDepthRange,
              <prefix>DecalMapFlipY
            Returns the first unused texture unit after binding. */
        int applyTextureAndUniforms(osg::StateSet* ss, const std::string& prefix, int startU);

        /** Sync the decal camera matrices/resolution from the main camera. Usually invoked
            automatically from the sync node's cull callback; can also be called by a pipeline. */
        void syncWithMainCamera();

        /** Copy the current main framebuffer depth into the internal scene depth texture.
            Called automatically from the composite camera's pre-draw callback in standalone
            mode; exposed for custom pass ordering. */
        void copySceneDepth(osg::RenderInfo& renderInfo);

        virtual void operator()(osg::Node* node, osg::NodeVisitor* nv);

    protected:
        virtual ~DecalModule();
        void initializeTextures(int width, int height);
        void initializeSceneDepthTexture(int width, int height);
        void updateUniforms();
        void applyCompositeState();

        struct BoundUniforms
        {
            osg::ref_ptr<osg::Uniform> depthParams, isOrtho, depthBias, intensity;
            osg::ref_ptr<osg::Uniform> isProjector, mainInvVP, projectorVP, projectorDepthRange;
            osg::ref_ptr<osg::Uniform> mainInvProj, viewToProjectorVP, mapFlipY;
        };

        osg::observer_ptr<Pipeline> _pipeline;
        osg::observer_ptr<osg::Camera> _mainCamera;
        osg::observer_ptr<osg::Node> _decalScene;

        osg::ref_ptr<osg::Camera> _decalCamera, _linearDepthCamera, _compositeCamera;
        osg::ref_ptr<osg::Node> _syncNode;
        osg::ref_ptr<osg::Group> _standaloneRoot;
        osg::ref_ptr<osg::Texture2D> _colorTexture, _depthTexture, _linearDepthTexture;
        osg::ref_ptr<osg::Texture2D> _sceneDepthTexture, _externalColorMap;
        osg::ref_ptr<osg::Program> _linearProgram, _compositeProgram;
        osg::observer_ptr<osg::Camera::DrawCallback> _depthCopyCallback;

        osg::ref_ptr<osg::Uniform> _nearFarUniform, _orthoUniform, _biasUniform;
        osg::ref_ptr<osg::Uniform> _intensityUniform, _useDepthTestUniform;
        osg::ref_ptr<osg::Uniform> _sceneDepthUniform, _isProjectorUniform;
        osg::ref_ptr<osg::Uniform> _mainInvViewProjUniform, _projectorVPUniform;
        osg::ref_ptr<osg::Uniform> _mainInvProjUniform, _viewToProjectorVPUniform;
        osg::ref_ptr<osg::Uniform> _projectorDepthRangeUniform, _mapFlipYUniform;
        std::map<std::string, BoundUniforms> _boundUniforms;

        osg::Vec2s _size, _sceneDepthSize;
        osg::Vec4 _clearColor;
        osg::Matrix _projectorView, _projectorProjection, _mainInvViewProj;
        osg::Matrix _mainInvProj, _viewToProjectorVP;
        osg::Vec2 _projectorDepthRange;
        double _nearPlane, _farPlane;
        bool _isOrtho;
        float _resolutionScale, _depthBias, _intensity;
        int _explicitWidth, _explicitHeight;
        int _sceneVpX, _sceneVpY, _sceneVpW, _sceneVpH;
        bool _depthTestEnabled, _compositeEnabled;
        bool _useSceneDepthCopy, _externalFlipY;
        int _compositeRenderOrder;
        Mode _mode;
    };
}

#endif
