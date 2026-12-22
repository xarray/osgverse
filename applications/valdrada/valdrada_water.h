#ifndef VALDRADA_WATER_H
#define VALDRADA_WATER_H

#include <osg/Group>
#include <osg/Uniform>
#include <string>
#include <vector>

namespace osgVerse { class Pipeline; }

// Creates the programmatic water surface (plane at z=0, custom WS36 shader,
// forward-scene mask, depth-tested against the deferred city). Returns the
// group to attach to the scene; the time uniform is returned for per-frame
// updates via a FRAME handler. sunDirToSun points from the water towards the
// sun (Z up) and must agree with the scene light.
/** `holes` are world (x, y) boxes the plane must leave out, so a layer that dug
    below the water level (Bethesda's terrace, 2.3 m down) is not flooded: the
    plane is built as the ring of quads around them. */
osg::Group* createValdradaWater(osgVerse::Pipeline* pipeline,
                                const std::string& shaderDir, const osg::Vec3& sunDirToSun,
                                osg::Uniform*& timeUniform, osg::Uniform*& eyeUniform,
                                osg::Uniform*& nightUniform,
                                const std::vector<osg::Vec4>& holes = std::vector<osg::Vec4>());

#endif
