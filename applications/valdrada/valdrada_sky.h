#ifndef VALDRADA_SKY_H
#define VALDRADA_SKY_H

#include <osg/MatrixTransform>
#include <osg/Node>
#include <osg/Texture2D>
#include <osg/Uniform>
#include <osg/Vec3>
#include <osg/ref_ptr>
#include <osg/observer_ptr>
#include <string>

namespace osgVerse { class Pipeline; }

/** Analytic Preetham sky dome (same model as the three.js client's day preset).
    The dome is a plain sphere drawn in the forward pass, depth-tested against
    the deferred city, so it needs no sky camera and no HDR panorama stretching
    a street-level photo over the horizon. The returned transform must be moved
    to the eye every frame (see updateValdradaSky).

    sunDirToSun is the unit vector TOWARDS the sun in the Z-up world. */
struct ValdradaSky
{
    osg::ref_ptr<osg::Node> node;
    osg::observer_ptr<osg::MatrixTransform> transform;
    osg::observer_ptr<osg::Uniform> sunDir;
};

ValdradaSky createValdradaSky(osgVerse::Pipeline* pipeline, const std::string& shaderDir,
                              const osg::Vec3& sunDirToSun, float skyGain, float radius = 15000.0f,
                              float night = 0.0f,
                              const osg::Vec3& glowLow = osg::Vec3(0.062f, 0.048f, 0.038f),
                              const osg::Vec3& glowHigh = osg::Vec3(0.0125f, 0.0135f, 0.0178f));

/** Keep the dome centred on the eye: an infinite sky has no parallax. */
void updateValdradaSky(ValdradaSky& sky, const osg::Vec3d& eye);

/** CPU-baked equirectangular version of the same atmosphere, for the pipeline's
    IBL (StandardPipelineParameters::skyboxMap). Without it the ambient light
    comes from the stock street-level HDR, whose blue sky turns every shaded
    surface blue. The image is float RGB in the pipeline's own equirect
    convention, so no extra registration is needed. */
osg::Texture2D* createValdradaSkyEnvironment(const osg::Vec3& sunDirToSun, float skyGain,
                                             int width = 256, float night = 0.0f,
                                             const osg::Vec3& glowLow = osg::Vec3(0.062f, 0.048f, 0.038f),
                                             const osg::Vec3& glowHigh = osg::Vec3(0.0125f, 0.0135f, 0.0178f));

#endif
