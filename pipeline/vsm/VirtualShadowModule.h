#ifndef OSGVERSE_VIRTUAL_SHADOW_MODULE_H
#define OSGVERSE_VIRTUAL_SHADOW_MODULE_H

#include "VirtualShadowMap.h"
#include "VirtualShadowPageRenderer.h"
#include "../Pipeline.h"
#include <osg/Uniform>
#include <osg/View>

namespace osgViewer { class View; }

namespace osgVerse
{
    class LightModule;
    class LightDrawable;

    /** Optional virtual shadow map component.

        setupStandardPipeline() creates it only when StandardPipelineParameters::
        enableVirtualShadowMap is set, so the cascade ShadowModule path and every existing
        pipeline stay untouched when the flag is off. When active it:
          - owns the world-anchored VirtualShadowMap and the page renderer, whose cameras are
            registered as view slaves before the pipeline stages (so pages are rasterised
            before the Lighting stage samples them);
          - tags the main directional LightDrawable with the page-table layer + flags that
            LightModule writes into row3 of the light table;
          - rebuilds the page table request set from the camera each frame and uploads the
            changed GPU data.

        The lighting shader reads row3 per light and multiplies the light contribution by the
        VSM visibility; the "Shadowing" combine stage skips its cascade lookup while the VSM
        component is present (see VERSE_NO_CSM_SHADOW). */
    class VirtualShadowModule : public RenderingModuleBase
    {
    public:
        VirtualShadowModule(const std::string& name, Pipeline* pipeline);
        virtual VirtualShadowModule* asVirtualShadowModule() { return this; }

        void setShadowCastingMask(unsigned int m) { _casterMask = m; }
        void setSceneData(osg::Node* n) { _scene = n; }
        void setLightModule(LightModule* m) { _lightModule = m; }
        void setMaxShadowDistance(double d) { _maxDistance = d; }
        void setBias(float b) { _bias = b; if (_biasU.valid()) _biasU->set(b); }

        /** Configure the VSM resources and register the page cameras as view slaves. Called
            during setupStandardPipeline(), i.e. before the view is realized. Returns false when
            the platform (or the scene) cannot use the virtual shadow map path. */
        bool initialize(osgViewer::View* view);

        /** Bind the atlas / page table and the per-light control uniforms to the Lighting
            stage. Returns the next free texture unit. */
        int applyToStateSet(osg::StateSet* ss, int startUnit);

        bool isSupported() const { return _vsm.valid(); }

        virtual void operator()(osg::Node* node, osg::NodeVisitor* nv);

    protected:
        virtual ~VirtualShadowModule();
        void updateRegion(LightDrawable* light, const osg::BoundingSphere& bound);
        void tagMainLight(LightDrawable* light);
        void clearTaggedLight();
        void updateFrame(osg::Camera* cam, std::uint64_t frame);

        osg::observer_ptr<Pipeline> _pipeline;
        osg::observer_ptr<LightModule> _lightModule;
        osg::observer_ptr<osg::Node> _scene;
        osg::observer_ptr<LightDrawable> _taggedLight;

        osg::ref_ptr<VirtualShadowMap> _vsm;
        osg::ref_ptr<VirtualShadowPageRenderer> _renderer;
        osg::ref_ptr<osg::Uniform> _worldToLightU, _regionU, _depthRangeU, _biasU;

        osg::Matrixd _lightView;
        double _regionMinX, _regionMinY, _regionSize, _near, _far;
        unsigned int _casterMask; double _maxDistance; float _bias;
        std::uint64_t _frame;
        bool _ready, _enabled;
    };
}

#endif
