#include "VirtualShadowModule.h"
#include "VirtualShadowPageRenderer.h"
#include "../LightModule.h"
#include "../LightDrawable.h"
#include <osg/Camera>
#include <osg/FrameStamp>
#include <osg/ValueObject>
#include <osg/BoundingBox>
#include <osg/Math>
#include <osg/io_utils>
#include <cmath>
#include <iostream>

namespace osgVerse
{
    VirtualShadowModule::VirtualShadowModule(const std::string& name, Pipeline* pipeline)
    :   _pipeline(pipeline), _casterMask(0), _maxDistance(-1.0), _bias(0.0015f),
        _regionMinX(0.0), _regionMinY(0.0), _regionSize(1.0), _near(1.0), _far(2.0),
        _frame(0), _ready(false), _enabled(false)
    {}

    VirtualShadowModule::~VirtualShadowModule()
    {
        clearTaggedLight();
    }

    bool VirtualShadowModule::initialize(osgViewer::View* view)
    {
        if (!_pipeline.valid() || view == NULL) return false;

        int glVer = _pipeline->getContextTargetVersion();
        int glslVer = _pipeline->getGlslTargetVersion();
        if (!VirtualShadowMap::isSupported(glVer, glslVer))
        {
            OSG_NOTICE << "[VirtualShadowModule] Virtual shadow maps need samplerBuffer and "
                       << "sampler2DArray (desktop GL3 / GLES3.1); keeping the cascade path"
                       << std::endl;
            return false;
        }
        if (_pipeline->getContext() == NULL) return false;

        VirtualShadowSettings settings;
        settings.maxLights = 1;
        _vsm = new VirtualShadowMap;
        _vsm->configure(settings, 1);

        _renderer = new VirtualShadowPageRenderer;
        if (!_renderer->configure(
                _pipeline->getContext(), _scene.get(), _casterMask,
                settings.maxPageRequestsPerFrame, settings, _vsm->getAtlasTexture(),
                glVer, glslVer))
        {
            OSG_WARN << "[VirtualShadowModule] Failed to create the page renderer" << std::endl;
            _vsm = NULL; _renderer = NULL;
            return false;
        }

        // Page cameras are added as view slaves. They are inserted here (before the pipeline
        // stages are added by applyStagesToView), so each page is rasterised before the
        // Lighting stage reads the atlas in the same frame
        _renderer->addToView(view);

        _worldToLightU = new osg::Uniform("VsmWorldToLight", osg::Matrixf());
        _regionU = new osg::Uniform("VsmRegion", osg::Vec4());
        _depthRangeU = new osg::Uniform("VsmLightDepthRange", osg::Vec4());
        _biasU = new osg::Uniform("VsmBias", _bias);
        OSG_NOTICE << "[VirtualShadowModule] Virtual shadow maps enabled ("
                   << settings.pageTableSize << "^2 pages, " << settings.maxLevels
                   << " levels, " << settings.tileResolution << "px tiles)" << std::endl;
        return true;
    }

    int VirtualShadowModule::applyToStateSet(osg::StateSet* ss, int startUnit)
    {
        if (!_vsm.valid() || ss == NULL) return startUnit;
        _vsm->applyToStateSet(ss, startUnit);
        if (ss->getUniform("VsmWorldToLight") == NULL) ss->addUniform(_worldToLightU.get());
        if (ss->getUniform("VsmRegion") == NULL) ss->addUniform(_regionU.get());
        if (ss->getUniform("VsmLightDepthRange") == NULL) ss->addUniform(_depthRangeU.get());
        if (ss->getUniform("VsmBias") == NULL) ss->addUniform(_biasU.get());
        return startUnit + 3;
    }

    void VirtualShadowModule::clearTaggedLight()
    {
        if (_taggedLight.valid()) _taggedLight->setUserValue("VsmFlags", 0);
        _taggedLight = NULL;
    }

    void VirtualShadowModule::tagMainLight(LightDrawable* light)
    {
        if (light == NULL) return;
        if (_taggedLight.get() != light) clearTaggedLight();
        light->setUserValue("VsmLayer", 0);
        light->setUserValue("VsmFlags", 1);
        light->setUserValue("VsmMaxLevel", (int)(_vsm->getSettings().maxLevels - 1));
        light->setUserValue("VsmSoftness", 0.0f);
        _taggedLight = light;
    }

    void VirtualShadowModule::updateRegion(LightDrawable* light, const osg::BoundingSphere& bound)
    {
        osg::Vec3d dir = light->getDirection();
        if (dir.length2() < 1e-12) dir.set(0.0, -1.0, 0.0);
        dir.normalize();

        const osg::Vec3d center = bound.center();
        const double radius = osg::maximum((double)bound.radius(), 1.0);
        _regionSize = radius * 2.5;
        _regionMinX = -_regionSize * 0.5;
        _regionMinY = -_regionSize * 0.5;

        osg::Vec3d up = (fabs(dir * osg::Y_AXIS) > 0.9)
                      ? osg::Vec3d(0.0, 0.0, 1.0) : osg::Vec3d(0.0, 1.0, 0.0);
        osg::Vec3d eye = center - dir * (radius * 3.0 + 1.0);
        _lightView = osg::Matrixd::lookAt(eye, center, up);

        const osg::Vec3d e(radius, radius, radius);
        VERSE_BOUNDINGBOX_TYPE bb(center - e, center + e), ls;
        for (int i = 0; i < 8; ++i) ls.expandBy(bb.corner(i) * _lightView);
        _near = osg::maximum(0.1, -ls.zMax() - 1.0);
        _far = osg::maximum(_near + 1.0, -ls.zMin() + 1.0);

        _worldToLightU->set(osg::Matrixf(_lightView));
        _regionU->set(osg::Vec4(_regionMinX, _regionMinY,
                                1.0 / _regionSize, 1.0 / _regionSize));
        _depthRangeU->set(osg::Vec4(_near, _far, 1.0 / (_far - _near), 0.0));
    }

    void VirtualShadowModule::updateFrame(osg::Camera* cam, std::uint64_t frame)
    {
        if (!_vsm.valid() || !_renderer.valid()) return;
        const VirtualShadowSettings& st = _vsm->getSettings();

        _vsm->beginFrame(frame);
        _renderer->beginFrame();
        _vsm->getScheduler()->clear();

        // Focus the page window on the camera position projected into light space. Pages are
        // world-anchored, so a page that stays in the window is reused instead of re-rendered
        osg::Vec3d camEye = cam->getInverseViewMatrix().getTrans();
        osg::Vec3d focusLS = camEye * _lightView;
        double fx = osg::clampBetween(focusLS.x(), _regionMinX + 0.001,
                                      _regionMinX + _regionSize - 0.001);
        double fy = osg::clampBetween(focusLS.y(), _regionMinY + 0.001,
                                      _regionMinY + _regionSize - 0.001);

        for (int level = 0; level < st.maxLevels; ++level)
        {
            int grid = st.pageTableSize >> level;
            if (grid < 1) grid = 1;

            double cell = _regionSize / (double)grid;
            int cx = (int)floor((fx - _regionMinX) / cell);
            int cy = (int)floor((fy - _regionMinY) / cell);
            cx = osg::clampBetween(cx, 0, grid - 1);
            cy = osg::clampBetween(cy, 0, grid - 1);

            for (int dy = -1; dy <= 1; ++dy)
            {
                for (int dx = -1; dx <= 1; ++dx)
                {
                    int x = cx + dx, y = cy + dy;
                    if (x < 0 || y < 0 || x >= grid || y >= grid) continue;

                    // Coarser pages stream in first: they give the whole region a fallback
                    // before the fine pages are rendered
                    _vsm->requestPage(VirtualShadowPageKey(0, 0, level, x, y),
                                      (float)level + 1.0f);
                }
            }
        }

        std::vector<VirtualShadowScheduler::Request> requests;
        _vsm->getScheduler()->take(st.maxPageRequestsPerFrame, requests);
        for (size_t i = 0; i < requests.size(); ++i)
        {
            const VirtualShadowPageKey& key = requests[i].key;
            int grid = st.pageTableSize >> key.level;
            if (grid < 1) grid = 1;

            double cell = _regionSize / (double)grid;
            double xMin = _regionMinX + key.x * cell;
            double yMin = _regionMinY + key.y * cell;
            osg::Matrixd projection = osg::Matrixd::ortho(
                xMin, xMin + cell, yMin, yMin + cell, _near, _far);
            osg::Matrixd bias = osg::Matrixd::translate(0.5, 0.5, 0.5) *
                                osg::Matrixd::scale(0.5, 0.5, 0.5);
            osg::Matrixd worldToShadow = bias * projection * _lightView;

            int tile = _renderer->renderPage(_vsm.get(), key, _lightView, projection,
                                             osg::Matrix(worldToShadow));
            if (tile < 0) _vsm->requestPage(key, requests[i].priority);
        }

        _vsm->updateGpuData();
        _renderer->finalize();
        _vsm->endFrame();
    }

    void VirtualShadowModule::operator()(osg::Node* node, osg::NodeVisitor* nv)
    {
        osg::Camera* cam = (node != NULL) ? node->asCamera() : NULL;
        if (cam == NULL || !_vsm.valid()) return;

        const osg::FrameStamp* fs = (nv != NULL) ? nv->getFrameStamp() : NULL;
        _frame = fs ? (std::uint64_t)fs->getFrameNumber() : (_frame + 1);

        LightDrawable* main = _lightModule.valid() ? _lightModule->getMainLight() : NULL;
        bool directional = false;
        if (main != NULL)
        {
            bool unlimited = false;
            directional = (main->getType(unlimited) == LightDrawable::Directional);
        }

        if (directional)
        {
            if (!_ready)
            {
                osg::BoundingSphere bound = _scene.valid()
                    ? _scene->getBound() : osg::BoundingSphere(osg::Vec3(), 100.0f);
                updateRegion(main, bound); _ready = true;
            }
            tagMainLight(main); _enabled = true;
            updateFrame(cam, _frame);
        }
        else
        {
            if (_enabled) clearTaggedLight();
            _enabled = false;
        }
    }
}
