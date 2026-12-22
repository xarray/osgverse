#ifndef VALDRADA_GLOW_H
#define VALDRADA_GLOW_H

// Additive unlit glow sprites for the night layer: street lamp luminaires and
// vehicle head/tail lamps. All glow geometry shares one forward-pass program
// and one uniform (glowIntensity) so the day scene is completely unaffected.

#include <osg/Geometry>
#include <osg/StateSet>
#include <osg/Uniform>
#include <osg/Vec3>
#include <osg/Vec4>
#include <vector>

namespace osgVerse { class Pipeline; }

/** Build the shared glow material (call once after setupStandardPipeline). */
void initValdradaGlow(osgVerse::Pipeline* pipeline);
bool valdradaGlowReady();
osg::StateSet* getValdradaGlowStateSet();
osg::Uniform* getValdradaGlowUniform();
void setValdradaGlowIntensity(float v);

/** Crossed-quad sprite cloud: one additive blob per entry, `size` metres across.
    colors carry HDR radiance (rgb) and a per-point dimmer (a). */
osg::Geometry* makeValdradaGlowGeometry(const std::vector<osg::Vec3>& positions,
                                        const std::vector<osg::Vec4>& colors, float size,
                                        int crossedQuads = 3);

#endif
