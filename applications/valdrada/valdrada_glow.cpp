#include "valdrada_glow.h"
#include <pipeline/Pipeline.h>
#include <osg/Array>
#include <osg/BlendFunc>
#include <osg/Depth>
#include <osg/Geode>
#include <osg/Program>
#include <osg/Shader>
#include <osg/StateSet>

namespace
{
    static osg::ref_ptr<osg::StateSet> s_glowStateSet;
    static osg::ref_ptr<osg::Uniform> s_glowIntensity;

    static const char* GLOW_VS =
        "VERSE_VS_OUT vec4 glowColor;\n"
        "VERSE_VS_OUT vec2 glowUV;\n"
        "void main()\n"
        "{\n"
        "    glowColor = osg_Color;\n"
        "    glowUV = osg_MultiTexCoord0.xy;\n"
        "    gl_Position = VERSE_MATRIX_MVP * osg_Vertex;\n"
        "}\n";
    static const char* GLOW_FS =
        "uniform float glowIntensity;\n"
        "VERSE_FS_IN vec4 glowColor;\n"
        "VERSE_FS_IN vec2 glowUV;\n"
        "VERSE_FS_OUT vec4 fragData;\n"
        "void main()\n"
        "{\n"
        "    float d = length(glowUV);\n"
        "    float fall = 1.0 - smoothstep(0.0, 1.0, d);\n"
        "    fall = fall * fall;\n"
        "    fragData = vec4(glowColor.rgb * glowColor.a * fall * glowIntensity, 0.0);\n"
        "}\n";
}

void initValdradaGlow(osgVerse::Pipeline* pipeline)
{
    if (s_glowStateSet.valid()) return;
    osg::ref_ptr<osg::Shader> vs = new osg::Shader(osg::Shader::VERTEX, GLOW_VS);
    osg::ref_ptr<osg::Shader> fs = new osg::Shader(osg::Shader::FRAGMENT, GLOW_FS);
    if (pipeline)
    {
        osgVerse::Pipeline::createShaderDefinitions(vs.get(), pipeline->getContextTargetVersion(),
                                                    pipeline->getGlslTargetVersion());
        osgVerse::Pipeline::createShaderDefinitions(fs.get(), pipeline->getContextTargetVersion(),
                                                    pipeline->getGlslTargetVersion());
    }
    osg::ref_ptr<osg::Program> prog = new osg::Program;
    prog->setName("ValdradaGlow_PROGRAM");
    prog->addShader(vs.get()); prog->addShader(fs.get());

    osg::ref_ptr<osg::StateSet> ss = new osg::StateSet;
    ss->setAttributeAndModes(prog.get(), osg::StateAttribute::ON | osg::StateAttribute::OVERRIDE);
    ss->setMode(GL_LIGHTING, osg::StateAttribute::OFF);
    ss->setMode(GL_CULL_FACE, osg::StateAttribute::OFF);
    ss->setMode(GL_BLEND, osg::StateAttribute::ON);
    osg::ref_ptr<osg::BlendFunc> blend = new osg::BlendFunc(GL_ONE, GL_ONE);
    ss->setAttributeAndModes(blend.get(), osg::StateAttribute::ON | osg::StateAttribute::OVERRIDE);
    osg::ref_ptr<osg::Depth> depth = new osg::Depth(osg::Depth::LESS, 0.0, 1.0, false);
    ss->setAttributeAndModes(depth.get(), osg::StateAttribute::ON | osg::StateAttribute::OVERRIDE);
    s_glowIntensity = new osg::Uniform("glowIntensity", 0.0f);
    ss->addUniform(s_glowIntensity.get());
    s_glowStateSet = ss;
}

bool valdradaGlowReady() { return s_glowStateSet.valid() && s_glowIntensity.valid(); }

osg::StateSet* getValdradaGlowStateSet() { return s_glowStateSet.get(); }

osg::Uniform* getValdradaGlowUniform() { return s_glowIntensity.get(); }

void setValdradaGlowIntensity(float v)
{
    if (s_glowIntensity.valid()) s_glowIntensity->set(v);
}

osg::Geometry* makeValdradaGlowGeometry(const std::vector<osg::Vec3>& positions,
                                        const std::vector<osg::Vec4>& colors, float size,
                                        int crossedQuads)
{
    if (positions.empty() || positions.size() != colors.size()) return NULL;
    osg::ref_ptr<osg::Vec3Array> verts = new osg::Vec3Array;
    osg::ref_ptr<osg::Vec4Array> cols = new osg::Vec4Array;
    osg::ref_ptr<osg::Vec2Array> uvs = new osg::Vec2Array;
    verts->reserve(positions.size() * (size_t)crossedQuads * 6);
    cols->reserve(positions.size() * (size_t)crossedQuads * 6);
    uvs->reserve(positions.size() * (size_t)crossedQuads * 6);
    float h = size * 0.5f;
    auto quad = [&](const osg::Vec3& c, const osg::Vec3& u, const osg::Vec3& v, const osg::Vec4& col)
    {
        osg::Vec3 p0 = c - u * h - v * h, p1 = c + u * h - v * h;
        osg::Vec3 p2 = c + u * h + v * h, p3 = c - u * h + v * h;
        verts->push_back(p0); verts->push_back(p1); verts->push_back(p2);
        verts->push_back(p0); verts->push_back(p2); verts->push_back(p3);
        uvs->push_back(osg::Vec2(-1, -1)); uvs->push_back(osg::Vec2(1, -1)); uvs->push_back(osg::Vec2(1, 1));
        uvs->push_back(osg::Vec2(-1, -1)); uvs->push_back(osg::Vec2(1, 1)); uvs->push_back(osg::Vec2(-1, 1));
        for (int k = 0; k < 6; ++k) cols->push_back(col);
    };
    for (size_t i = 0; i < positions.size(); ++i)
    {
        const osg::Vec3& c = positions[i];
        const osg::Vec4& col = colors[i];
        quad(c, osg::Vec3(1, 0, 0), osg::Vec3(0, 1, 0), col);
        if (crossedQuads > 1) quad(c, osg::Vec3(1, 0, 0), osg::Vec3(0, 0, 1), col);
        if (crossedQuads > 2) quad(c, osg::Vec3(0, 1, 0), osg::Vec3(0, 0, 1), col);
    }
    osg::Geometry* geom = new osg::Geometry;
    geom->setVertexArray(verts.get());
    geom->setTexCoordArray(0, uvs.get(), osg::Array::BIND_PER_VERTEX);
    geom->setColorArray(cols.get(), osg::Array::BIND_PER_VERTEX);
    geom->addPrimitiveSet(new osg::DrawArrays(GL_TRIANGLES, 0, (GLsizei)verts->size()));
    geom->setDataVariance(osg::Object::STATIC);
    return geom;
}
