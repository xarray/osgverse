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
                                osg::Uniform*& timeUniform, osg::Uniform*& eyeUniform,
                                osg::Uniform*& nightUniform,
                                const std::vector<osg::Vec4>& holes)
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
    // The plane is built as the ring of quads round the holes: one big quad would
    // flood any ground a layer has dug below 0.05 m (Bethesda's terrace is 2.3 m
    // down and was filled with water up to the rim).
    const float Z = 0.05f, X0 = -69000.0f, X1 = 69000.0f;
    std::vector<osg::Vec4> cuts;
    if (!holes.empty())
    {
        // one merged bbox is enough: outside the pit the ground is above the water
        osg::Vec4 b(holes[0]);
        for (size_t i = 1; i < holes.size(); ++i)
        {
            b[0] = osg::minimum(b[0], holes[i][0]); b[1] = osg::minimum(b[1], holes[i][1]);
            b[2] = osg::maximum(b[2], holes[i][2]); b[3] = osg::maximum(b[3], holes[i][3]);
        }
        cuts.push_back(b);
    }
    osg::ref_ptr<osg::Vec3Array> verts = new osg::Vec3Array;
    osg::ref_ptr<osg::DrawElementsUInt> idx = new osg::DrawElementsUInt(GL_TRIANGLES);
    std::vector<osg::Vec4> rects;   // (x0, y0, x1, y1)
    if (cuts.empty()) rects.push_back(osg::Vec4(X0, X0, X1, X1));
    else
    {
        const osg::Vec4& h = cuts[0];
        rects.push_back(osg::Vec4(X0, X0, X1, h[1]));            // south
        rects.push_back(osg::Vec4(X0, h[3], X1, X1));            // north
        rects.push_back(osg::Vec4(X0, h[1], h[0], h[3]));        // west
        rects.push_back(osg::Vec4(h[2], h[1], X1, h[3]));        // east
    }
    for (size_t r = 0; r < rects.size(); ++r)
    {
        const osg::Vec4& q = rects[r];
        unsigned int base = (unsigned int)verts->size();
        verts->push_back(osg::Vec3(q[0], q[1], Z)); verts->push_back(osg::Vec3(q[2], q[1], Z));
        verts->push_back(osg::Vec3(q[2], q[3], Z)); verts->push_back(osg::Vec3(q[0], q[3], Z));
        idx->push_back(base); idx->push_back(base + 1); idx->push_back(base + 2);
        idx->push_back(base); idx->push_back(base + 2); idx->push_back(base + 3);
    }
    osg::ref_ptr<osg::Geometry> quad = new osg::Geometry;
    quad->setVertexArray(verts.get());
    quad->addPrimitiveSet(idx.get());
    osg::ref_ptr<osg::Vec2Array> uvs = new osg::Vec2Array(verts->size());
    for (size_t i = 0; i < verts->size(); ++i)
        (*uvs)[i] = osg::Vec2((*verts)[i].x() / 1000.0f, (*verts)[i].y() / 1000.0f);
    quad->setTexCoordArray(0, uvs.get());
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
    nightUniform = new osg::Uniform("night", 0.0f);
    nightUniform->setDataVariance(osg::Object::DYNAMIC);
    ss->addUniform(nightUniform);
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
