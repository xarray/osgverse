#ifndef VALDRADA_WATER_H
#define VALDRADA_WATER_H

#include <osg/Group>
#include <osg/Uniform>
#include <string>

namespace osgVerse { class Pipeline; }

// Creates the programmatic water surface (plane at z=0, custom WS36 shader,
// forward-scene mask, depth-tested against the deferred city). Returns the
// group to attach to the scene; the time uniform is returned for per-frame
// updates via a FRAME handler.
osg::Group* createValdradaWater(osgVerse::Pipeline* pipeline,
                                const std::string& shaderDir,
                                osg::Uniform*& timeUniform, osg::Uniform*& eyeUniform);

#endif
