#ifndef MANA_PP_SHADOW_MODULE_HPP
#define MANA_PP_SHADOW_MODULE_HPP

#include <osg/CullFace>
#include <osg/PolygonOffset>
#include <osg/Texture2DArray>
#include <osg/Geometry>
#include "Pipeline.h"
#define MAX_SHADOWS 4

namespace osgVerse
{
    class ShadowModule : public RenderingModuleBase
    {
    public:
        struct ShadowData : public osg::Referenced  // will be set to camera's user-data
        {
            int index, smallPixels; osg::BoundingBoxd bound;
            osg::Matrix viewMatrix, projMatrix; osg::ref_ptr<osg::Viewport> _viewport;
            ShadowData() { index = -1; smallPixels = 0; }
        };

        ShadowModule(const std::string& name, Pipeline* pipeline, bool withDebugGeom);
        virtual ShadowModule* asShadowModule() { return this; }

        enum TechniqueItem
        {
            DefaultSM = 0, BandPCF = 0x2, PossionPCF = 0x4,
            VarianceSM = 0x8, ExponentialSM = 0x10, ExponentialVarianceSM = 0x20
        };
        typedef int Technique; // TechniqueItems

        /** Technique can only be set and applied before createStages() */
        void setTechnique(Technique t) { _technique = t; }
        Technique getTechnique() const { return _technique; }

        /** Apply definition macros to shadow related shaders */
        void applyTechniqueDefines(osg::StateSet* ss) const;

        /** Set small-pixels-culling-feature of shadow cameras after createStages() */
        void setSmallPixelsToCull(int cameraNum, int smallPixels);

        /** Create simplified caster geometries to improve shadow pass effectiveness */
        void createCasterGeometries(osg::Node* scene, unsigned int casterMask, float boundRatio = 0.1f,
                                    const std::set<std::string>& whitelist = std::set<std::string>());
        
        std::vector<Pipeline::Stage*> createStages(int shadowSize, int shadowNum, osg::Shader* vs, osg::Shader* fs,
                                                   unsigned int casterMask);
        void setLightState(const osg::Vec3& pos, const osg::Vec3& dir, double maxDistance = -1.0,
                           bool retainLightPos = false);

        void addReferenceBound(const osg::BoundingBoxd& bb, bool toReset);
        void addReferenceBound(const osg::BoundingBoxf& bb, bool toReset);
        void addReferencePoints(const std::vector<osg::Vec3d>& pt, bool toReset);

        /** Provide the scene-data root so the cascaded shadow maps can be fitted to the whole
            scene: the update callback used to collect reference points from the main camera's
            children only, but the scene is not a child of that camera (the slave cameras render
            the view's scene data instead), so the reference points collapsed onto whatever small
            helper node happened to hang under the camera -- the cascades then covered only a tiny
            world-space slab around it, making sun shadows pop in/out and flicker as the camera
            moves. The bound is the node's cached bounding sphere, so refreshing it per frame is
            free once the scene has computed its bound */
        void setSceneDataNode(osg::Node* node) { _sceneDataNode = node; }
        void clearReferencePoints() { _referencePoints.clear(); }

        int applyTextureAndUniforms(Pipeline::Stage* stage, const std::string& prefix, int startU);
        double getShadowMaxDistance() const { return _shadowMaxDistance; }
        int getShadowNumber() const { return _shadowNumber; }

        /** Set the receiver-side bias of the shadow lookup. Values are multiples of one
            shadow-map texel, so they stay meaningful when the cascade resolution or the cascade
            depth range changes. A bias given in normalized depth would instead scale with the
            cascade depth range and erase the small shadows of the far cascades:
            - constantBias: bias applied everywhere, enough to cover the depth quantization of
              the shadow map storage
            - slopeScale: extra bias per unit of depth slope, which is what fails first on
              grazing surfaces
            - normalOffsetScale: offset of the lookup position along the receiver normal
            See getShadowDepthBias() in shadowing.module.glsl for the exact formulation.

            All three default to 0, which keeps the plain hard comparison the shadow module has
            always used. This is deliberate: the bias removes as much shadow as it adds, since
            one texel is a world-space length and it is the current cascade range which decides
            how long that is. Measure the texel size first (a bias of 1 means 1 texel, so the
            shadow of anything thinner than it will disappear), and only enable the bias once
            the cascades actually cover the viewed area - limiting the shadow distance with
            setLightState() is usually what makes a texel small enough to be negligible */
        void setShadowBias(float constantBias, float slopeScale, float normalOffsetScale);

        /** Set the receiver-plane depth bias (method ported from DiligentFX Shadows.fxh): the
            light-space depth of the receiver is projected onto its surface plane at every
            filter tap, which removes the acne of grazing surfaces without the peter-panning
            a single large constant bias would add. See getReceiverPlaneBias() in
            shadowing.module.glsl for the exact formulation:
            - fixedDepthBias: constant part added to the compared depth, in the same units
              CompareDepth() uses; sized to the depth quantization of the shadow map storage
            - clampScale: limit of the per-texel plane bias, in multiples of one texel's depth
              delta, bounding it where the receiver is nearly parallel to the light

            The effect is enabled by default (5e-4, 10.0); set both values to 0 to disable it
            and keep the plain comparison configured by setShadowBias() */
        void setReceiverPlaneBias(float fixedDepthBias, float clampScale);

        /** Enable a separable box blur on the shadow map and set its kernel size (in texels).
            When filterSize is 0 or 1 (default), the blur stages are not created and the
            combine shader reads the cast output directly. For VSM and EVSM, a kernel of 3 or
            more blurs the moments before they are used by ChebyshevUpperBound(), which is
            the missing step the original osgVerse implementation needed for VSM/EVSM to be
            useful (the hard comparison on unblurred moments has so much noise that the
            variance estimate is unreliable). Other techniques (PCF variants, ESM) ignore
            this setting: ESM because the cast output is non-linear in depth and blurring it
            is not a valid estimator, PCF variants because they already have their own
            fixed kernels. See std_shadow_blur.frag.glsl for the kernel formulation
            (DiligentFX ShadowConversions.fx GetSampleWeight, ported to GLSL) */
        void setShadowFilterSize(float worldRadius);

        /** Set the warp / shape parameters of the VSM / ESM / EVSM techniques (replaces the
            hardcoded constants 0.33 and 15.0 in std_shadow_cast.frag.glsl):
            - vsmEpsilon: minimum variance floor of ChebyshevUpperBound() for VSM/EVSM
              (default 0.0008, original osgVerse value)
            - esmOverDarkening: multiplier on the ESM receiver-side exp() result
              (default 0.33)
            - esmDepthScale: depth multiplier in the ESM exp() call
              (default 15.0)
            - evsmPositiveExponent: positive depth scale in WarpDepth() for EVSM
              (default 0.33); has to stay <= ~5.54 on half-float shadow maps
            - evsmNegativeExponent: negative depth scale in WarpDepth() for EVSM
              (default 15.0); same half-float limit applies */
        void setShadowESMExponents(float vsmEpsilon, float esmOverDarkening,
                                   float esmDepthScale, float evsmPositiveExponent,
                                   float evsmNegativeExponent);

        /** Set the polygon offset applied while rendering shadow casters (default 1.1, 4.0).
            It is deliberately small: the receiver-side bias and normal offset handle the
            acne, so a large caster-side offset would only add peter-panning */
        void setCasterPolygonOffset(float factor, float units);

        /** Enable screen-space contact shadows: a short ray marched towards the light, tested
            against the depth buffer, which recovers the occlusion a shadow map can not resolve
            where an object touches a surface (one of its texels is a length in world space, so
            the shadow always starts a few texels away from the contact point). rayLength is in
            world units and has to be sized to the details the shadow map misses - a few times
            the "units/texel" reported at startup is a good starting point. It is 0 by default,
            which keeps the effect off: the useful length is a property of the scene scale and
            not of the shadow map, so it can not be derived here. See
            getContactShadowValue() in shadowing.module.glsl */
        void setContactShadow(float rayLength, float strength = 1.0f);

        osg::Texture2D* getTexture(int i) { return _shadowMaps[i].get(); }
        const osg::Texture2D* getTexture(int i) const { return _shadowMaps[i].get(); }

        /** The texture that is actually sampled by the combine shader. When separable blur is
            enabled for VSM/EVSM, this is the output of the blur chain; otherwise it is the
            same texture getTexture(i) returns */
        osg::Texture2D* getFilterableTexture(int i) {
            return (_filterableShadowMaps[i].valid() ? _filterableShadowMaps[i].get()
                                                    : _shadowMaps[i].get()); }
        const osg::Texture2D* getFilterableTexture(int i) const {
            return (_filterableShadowMaps[i].valid() ? _filterableShadowMaps[i].get()
                                                    : _shadowMaps[i].get()); }

        float getShadowFilterSize() const { return _shadowFilterSize; }

        osg::Uniform* getLightMatrices() { return _lightMatrices.get(); }
        const osg::Uniform* getLightMatrices() const { return _lightMatrices.get(); }

        /** Set the relative size of the blending band between two cascades (0.0 ~ 1.0).
            Cascades are selected by view distance in shaders, and this band is used to
            smoothly fade from one cascade to the next one */
        void setCascadeBlendRatio(float r) { _cascadeBlendRatio = r; }
        float getCascadeBlendRatio() const { return _cascadeBlendRatio; }

        /** Uniforms used by shaders to select cascades:
            - CascadeInfo: (number of active cascades, blending ratio)
            - CascadeFarDepths: far view distance of each cascade */
        osg::Uniform* getCascadeInfo() { return _cascadeInfo.get(); }
        osg::Uniform* getCascadeDepths() { return _cascadeDepths.get(); }

        osg::Geode* getFrustumGeode() { return _shadowFrustum.get(); }
        const osg::Geode* getFrustumGeode() const { return _shadowFrustum.get(); }

        void updateInDraw(osg::RenderInfo& renderInfo);
        virtual void operator()(osg::Node* node, osg::NodeVisitor* nv);

    protected:
        virtual ~ShadowModule();
        struct BlurPair
        {
            // The ShadowFilterAttribs uniform of the H and V passes for one cascade. The x
            // component (kernel radius in shadow-map texels) is updated every draw from the
            // world-space radius * setShadowFilterSize(), divided by the per-cascade texel
            // size; the y component (direction flag) stays 1.0 / 0.0. Two separate uniforms
            // because the H and V passes live on different StateSets and each needs its own
            // uniform slot
            osg::ref_ptr<osg::Uniform> attribsH, attribsV;
        };
        Pipeline::Stage* createShadowCaster(int id, osg::Program* prog, unsigned int casterMask);
        Pipeline::Stage* createShadowBlur(int id, osg::Texture2D* srcMap, osg::Texture2D* dstMap,
                                          bool horizontal, BlurPair* pair);
        void updateFrustumGeometry(int id, osg::Camera* shadowCam);
        bool isFilterable() const;

        osg::observer_ptr<Pipeline> _pipeline;
        osg::observer_ptr<osg::Camera> _updatedCamera;
        osg::observer_ptr<osg::Node> _sceneDataNode;  // reference points source, see setter
        osg::ref_ptr<osg::Geode> _shadowFrustum;
        osg::ref_ptr<osg::CullFace> _cullFace;
        osg::ref_ptr<osg::PolygonOffset> _polygonOffset;
        osg::ref_ptr<osg::Texture2D> _shadowMaps[MAX_SHADOWS];  // written by the cast pass
        osg::ref_ptr<osg::Texture2D> _filterableShadowMaps[MAX_SHADOWS];  // sampled by combine
        osg::ref_ptr<osg::Uniform> _lightMatrices;  // matrixf[]
        osg::ref_ptr<osg::Uniform> _invTextureSize;  // vec2
        osg::ref_ptr<osg::Uniform> _cascadeInfo;  // vec2: (num, blendRatio)
        osg::ref_ptr<osg::Uniform> _cascadeDepths;  // vec4: far distance of each cascade
        osg::ref_ptr<osg::Uniform> _cascadeZNear;  // float: light-space near plane, world units
        osg::ref_ptr<osg::Uniform> _cascadeZRanges;  // vec4: light-space depth range per cascade
        osg::ref_ptr<osg::Uniform> _biasParams;  // vec4: (constNDC, slope, normalOffset, -)
        osg::ref_ptr<osg::Uniform> _biasScales;  // vec4: depth delta of one texel, per cascade
        osg::ref_ptr<osg::Uniform> _texelSizes;  // vec4: world size of one texel, per cascade
        osg::ref_ptr<osg::Uniform> _planeBiasParams;  // vec4: (fixed, clamp, -, -)
        osg::ref_ptr<osg::Uniform> _mainLightDir;  // vec3: world-space dir to the main light
        osg::ref_ptr<osg::Uniform> _poissonRadius;  // float: Poisson-PCF disk radius, world units
        osg::ref_ptr<osg::Uniform> _contactShadow;  // vec4: (length, thickness, bias, strength)
        osg::ref_ptr<osg::Uniform> _esmExponents;  // vec4: (vsm eps, esm beta, esm alpha, -)
        osg::ref_ptr<osg::Uniform> _evsmExponents;  // vec2: (positive, negative)
        osg::ref_ptr<osg::Program> _blurProgram;  // shared by all blur stages
        int _blurSize, _blurDownsample;  // blur runs at _blurSize = castSize / _blurDownsample
        std::vector<BlurPair> _blurAttribs;
        std::vector<osg::observer_ptr<osg::Camera>> _shadowCameras;

        osg::Matrix _lightMatrix, _lightInputMatrix;
        osg::Vec3 _lightDirectionWorld;  // unit, world space, from a surface to the light
        std::vector<osg::Vec3d> _referencePoints;
        Technique _technique;
        double _shadowMaxDistance; int _shadowNumber;
        float _cascadeBlendRatio;
        float _biasConstant, _biasSlopeScale, _biasNormalOffset;
        float _planeFixedBias, _planeBiasClamp;
        float _shadowFilterSize;  // 0: no blur; >0: separable box blur, kernel radius in world units
                                   // (per-cascade texel radius = worldRadius / cascadeTexelSize, so a
                                   // single world-space value stays meaningful across shadow resolutions)
        bool _retainLightPos, _dirtyReference;
        bool _infoPrinted, _blurClamped;
    };

    class ShadowDrawCallback : public CameraDrawCallback
    {
    public:
        ShadowDrawCallback(ShadowModule* m) : _module(m) {}
        virtual void operator()(osg::RenderInfo& renderInfo) const
        {
            if (_module.valid()) _module->updateInDraw(renderInfo);
            if (_subCallback.valid()) _subCallback.get()->run(renderInfo);
        }

    protected:
        osg::observer_ptr<ShadowModule> _module;
    };
}

#endif
