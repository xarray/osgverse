#include "valdrada_water.h"
#include <pipeline/Pipeline.h>
#include <osg/Geode>
#include <osg/Geometry>
#include <osg/Depth>
#include <osg/Program>
#include <osg/Shader>
#include <osg/StateSet>
#include <osgDB/ReadFile>

osg::Group* createValdradaWater(osgVerse::Pipeline* pipeline,
                                const std::string& shaderDir, const osg::Vec3& sunDirToSun,
                                osg::Uniform*& timeUniform, osg::Uniform*& eyeUniform)
{
    osg::Shader* vs = osgDB::readShaderFile(osg::Shader::VERTEX, shaderDir + "water.vert.glsl");
    osg::Shader* fs = osgDB::readShaderFile(osg::Shader::FRAGMENT, shaderDir + "water.frag.glsl");
    if (!vs || !fs) return NULL;
    osgVerse::Pipeline::createShaderDefinitions(vs, pipeline->getContextTargetVersion(),
                                                pipeline->getGlslTargetVersion());
    osgVerse::Pipeline::createShaderDefinitions(fs, pipeline->getContextTargetVersion(),
                                                pipeline->getGlslTargetVersion());
    osg::ref_ptr<osg::Program> prog = new osg::Program;
    prog->addShader(vs); prog->addShader(fs);

    // 138 km x 138 km plane at z=0.05 (above sea level, avoids z-fighting with
    // ground at z=0). Z-up world, planar coords are X,Y.
    osg::ref_ptr<osg::Geometry> quad = osg::createTexturedQuadGeometry(
        osg::Vec3(-69000.0f, -69000.0f, 0.05f), osg::Vec3(138000.0f, 0, 0),
        osg::Vec3(0, 138000.0f, 0));
    osg::ref_ptr<osg::Geode> geode = new osg::Geode;
    geode->addDrawable(quad.get());
    geode->setName("valdrada_water");
    geode->setCullingActive(false);

    osg::StateSet* ss = geode->getOrCreateStateSet();
    ss->setAttributeAndModes(prog.get(), osg::StateAttribute::ON);
    ss->setMode(GL_LIGHTING, osg::StateAttribute::OFF);
    ss->setMode(GL_CULL_FACE, osg::StateAttribute::OFF);
    osg::Depth* depth = new osg::Depth(osg::Depth::LESS, 0.0, 1.0, true);
    ss->setAttributeAndModes(depth, osg::StateAttribute::ON);
    ss->setRenderBinDetails(1, "RenderBin");

    timeUniform = new osg::Uniform("time", 0.0f);
    timeUniform->setDataVariance(osg::Object::DYNAMIC);
    ss->addUniform(timeUniform);
    ss->addUniform(new osg::Uniform("night", 0.0f));
    ss->addUniform(new osg::Uniform("fogDensity", 0.00011f));
    ss->addUniform(new osg::Uniform("rv35", 1.0f));
    ss->addUniform(new osg::Uniform("fogColor", osg::Vec3(0.72f, 0.70f, 0.66f)));
    ss->addUniform(new osg::Uniform("sunDir", sunDirToSun));
    ss->addUniform(new osg::Uniform("sunColor", osg::Vec3(1.0f, 0.95f, 0.85f)));
    ss->addUniform(new osg::Uniform("skyAmbient", osg::Vec3(0.20f, 0.30f, 0.38f)));
    eyeUniform = new osg::Uniform("eyeWorld", osg::Vec3(0.0f, 0.0f, 0.0f));
    eyeUniform->setDataVariance(osg::Object::DYNAMIC);
    ss->addUniform(eyeUniform);

    osg::Group* group = new osg::Group;
    group->setName("WaterGroup");
    group->addChild(geode.get());
    osgVerse::Pipeline::setPipelineMask(*group, FORWARD_SCENE_MASK);
    return group;
}
