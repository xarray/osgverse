#include "valdrada_sky.h"
#include <pipeline/Pipeline.h>
#include <osg/Depth>
#include <osg/Geode>
#include <osg/Geometry>
#include <osg/Program>
#include <osg/Shader>
#include <osg/StateSet>
#include <osgDB/ReadFile>
#include <osg/Image>
#include <cmath>

namespace
{
    // Unit sphere with the poles on Z, so a vertex direction is directly the
    // world direction (the osgVerse world is Z-up).
    osg::Geometry* makeDomeGeometry(int slices = 48, int stacks = 24)
    {
        osg::ref_ptr<osg::Vec3Array> va = new osg::Vec3Array;
        for (int j = 0; j <= stacks; ++j)
        {
            double phi = osg::PI * 0.5 - osg::PI * j / stacks;  // +PI/2 .. -PI/2
            double cz = sin(phi), r = cos(phi);
            for (int i = 0; i <= slices; ++i)
            {
                double theta = 2.0 * osg::PI * i / slices;
                va->push_back(osg::Vec3((float)(r * cos(theta)), (float)(r * sin(theta)), (float)cz));
            }
        }
        osg::ref_ptr<osg::DrawElementsUInt> de = new osg::DrawElementsUInt(GL_TRIANGLES);
        for (int j = 0; j < stacks; ++j)
        {
            for (int i = 0; i < slices; ++i)
            {
                unsigned int a = j * (slices + 1) + i, b = a + 1;
                unsigned int c = a + (slices + 1), d = c + 1;
                de->push_back(a); de->push_back(c); de->push_back(b);
                de->push_back(b); de->push_back(c); de->push_back(d);
            }
        }
        osg::Geometry* geom = new osg::Geometry;
        geom->setVertexArray(va.get());
        geom->setNormalArray(va.get(), osg::Array::BIND_PER_VERTEX);
        geom->addPrimitiveSet(de.get());
        geom->setUseVertexBufferObjects(true);
        return geom;
    }
}

ValdradaSky createValdradaSky(osgVerse::Pipeline* pipeline, const std::string& shaderDir,
                              const osg::Vec3& sunDirToSun, float skyGain, float radius,
                              float night, const osg::Vec3& glowLow, const osg::Vec3& glowHigh)
{
    ValdradaSky result;
    osg::Shader* vs = osgDB::readShaderFile(osg::Shader::VERTEX, shaderDir + "atmosphere_sky.vert.glsl");
    osg::Shader* fs = osgDB::readShaderFile(osg::Shader::FRAGMENT, shaderDir + "atmosphere_sky.frag.glsl");
    if (!vs || !fs) return result;

    osgVerse::Pipeline::createShaderDefinitions(vs, pipeline->getContextTargetVersion(),
                                                pipeline->getGlslTargetVersion());
    osgVerse::Pipeline::createShaderDefinitions(fs, pipeline->getContextTargetVersion(),
                                                pipeline->getGlslTargetVersion());
    osg::ref_ptr<osg::Program> prog = new osg::Program;
    prog->setName("ValdradaSky_PROGRAM");
    prog->addShader(vs); prog->addShader(fs);

    osg::ref_ptr<osg::Geode> geode = new osg::Geode;
    geode->setName("valdrada_sky_dome");
    geode->setCullingActive(false);
    geode->addDrawable(makeDomeGeometry());

    osg::StateSet* ss = geode->getOrCreateStateSet();
    ss->setAttributeAndModes(prog.get(), osg::StateAttribute::ON);
    ss->setMode(GL_LIGHTING, osg::StateAttribute::OFF);
    ss->setMode(GL_CULL_FACE, osg::StateAttribute::OFF);
    ss->setMode(GL_BLEND, osg::StateAttribute::OFF);
    // Drawn in the forward pass but never occluding the city: depth-tested
    // against the deferred G-Buffer depth, no depth writes.
    ss->setAttributeAndModes(new osg::Depth(osg::Depth::LESS, 0.0, 1.0, false),
                             osg::StateAttribute::ON);
    ss->setRenderBinDetails(-1000, "RenderBin");

    result.sunDir = new osg::Uniform("sunDir", sunDirToSun);
    ss->addUniform(result.sunDir.get());
    // Client day preset (client/src/world/sky.js): turbidity 5, rayleigh 2.5,
    // mie 0.004 with a strong forward lobe, plus the SH35 gain that keeps the
    // dome from clipping its blue channel.
    ss->addUniform(new osg::Uniform("turbidity", 6.0f));
    ss->addUniform(new osg::Uniform("rayleigh", 1.8f));
    ss->addUniform(new osg::Uniform("mieCoefficient", 0.0025f));
    ss->addUniform(new osg::Uniform("mieDirectionalG", 0.9f));
    ss->addUniform(new osg::Uniform("skyGain", skyGain));
    ss->addUniform(new osg::Uniform("groundColor", osg::Vec3(0.16f, 0.145f, 0.12f)));
    ss->addUniform(new osg::Uniform("night", night));
    ss->addUniform(new osg::Uniform("glowLow", glowLow));
    ss->addUniform(new osg::Uniform("glowHigh", glowHigh));

    osg::ref_ptr<osg::MatrixTransform> mt = new osg::MatrixTransform;
    mt->setName("valdrada_sky");
    mt->setMatrix(osg::Matrix::scale(radius, radius, radius));
    mt->addChild(geode.get());
    osgVerse::Pipeline::setPipelineMask(*mt, FORWARD_SCENE_MASK,
        osg::StateAttribute::ON | osg::StateAttribute::OVERRIDE);
    result.node = mt.get(); result.transform = mt.get();
    return result;
}

void updateValdradaSky(ValdradaSky& sky, const osg::Vec3d& eye)
{
    if (!sky.transform.valid()) return;
    double r = sky.transform->getMatrix().getScale().x();
    sky.transform->setMatrix(osg::Matrix::scale(r, r, r) * osg::Matrix::translate(eye));
}

namespace
{
    // Same Preetham evaluation as atmosphere_sky.frag.glsl, on the CPU, for the
    // IBL environment. Kept in sync by eye: both use the client's day preset.
    static void atmosphereColor(const osg::Vec3d& dir, const osg::Vec3d& sun, double turbidity,
                                double rayleigh, double mieCoefficient, double mieG,
                                double gain, const osg::Vec3d& ground, float out[3])
    {
        const double PI = 3.141592653589793;
        const double rayLen = 8.4E3, mieLen = 1.25E3;
        const double totalR[3] = { 5.804542996261093E-6, 1.3562911419845635E-5, 3.0265902468824876E-5 };
        const double mieConst[3] = { 1.8399918514433978E14, 2.7798023919660528E14, 4.0790479543861094E14 };
        const double cutoff = 1.6110731556870734, steep = 1.5, ee = 1000.0;

        double zenith = acos(osg::maximum(0.0, dir.z()));
        double inv = 1.0 / (cos(zenith) + 0.15 * pow(93.885 - (zenith * 180.0 / PI), -1.253));
        double sR = rayLen * inv, sM = mieLen * inv;
        double c = (0.2 * turbidity) * 10E-18;
        double betaM[3], Fex[3], betaR[3], ratio[3];
        for (int i = 0; i < 3; ++i)
        {
            betaR[i] = totalR[i] * rayleigh;
            betaM[i] = 0.434 * c * mieConst[i] * mieCoefficient;
            Fex[i] = exp(-(betaR[i] * sR + betaM[i] * sM));
        }
        double cosTheta = dir * sun;
        double rPhase = (3.0 / (16.0 * PI)) * (1.0 + pow(cosTheta * 0.5 + 0.5, 2.0));
        double g2 = mieG * mieG;
        double hg = (1.0 / (4.0 * PI)) * ((1.0 - g2) /
                    pow(osg::maximum(1.0 - 2.0 * mieG * cosTheta + g2, 0.0001), 1.5));
        double zenithSun = osg::maximum(-1.0, osg::minimum(1.0, sun.z()));
        double sunE = ee * osg::maximum(0.0, 1.0 - exp(-(cutoff - acos(zenithSun)) / steep));
        double mixF = pow(osg::maximum(0.0, 1.0 - sun.z()), 5.0);
        mixF = osg::maximum(0.0, osg::minimum(1.0, mixF));

        for (int i = 0; i < 3; ++i)
        {
            ratio[i] = (betaR[i] * rPhase + betaM[i] * hg) / osg::maximum(betaR[i] + betaM[i], 1e-12);
            double lin = pow(sunE * ratio[i] * (1.0 - Fex[i]), 1.5);
            double lin2 = pow(osg::maximum(sunE * ratio[i] * Fex[i], 0.0), 0.5);
            lin *= (1.0 - mixF) + lin2 * mixF;
            double l0 = 0.1 * Fex[i];
            double sundisk = cosTheta > 0.99995 ? 1.0 : 0.0;
            l0 += sunE * 19000.0 * Fex[i] * sundisk;
            double col = (lin + l0) * 0.04 + (i == 1 ? 0.0003 : (i == 2 ? 0.00075 : 0.0));
            col = pow(osg::maximum(col, 0.0), 1.0 / 1.2) * gain;
            if (dir.z() < 0.0)  // city bounce below the horizon
            {
                double k = osg::minimum(1.0, -dir.z() / 0.10);
                double gc = (i == 0) ? ground.x() : (i == 1 ? ground.y() : ground.z());
                col = col * (1.0 - k) + gc * k;
            }
            out[i] = (float)col;
        }
    }
}

osg::Texture2D* createValdradaSkyEnvironment(const osg::Vec3& sunDirToSun, float skyGain, int width,
                                             float night, const osg::Vec3& glowLow, const osg::Vec3& glowHigh)
{
    if (width < 32) width = 32;
    int height = width / 2;
    osg::ref_ptr<osg::Image> image = new osg::Image;
    image->allocateImage(width, height, 1, GL_RGB, GL_FLOAT);
    float* data = (float*)image->data();
    osg::Vec3d sun = sunDirToSun; sun.normalize();
    osg::Vec3d ground(0.16, 0.145, 0.12);
    for (int y = 0; y < height; ++y)
    {
        // pipeline convention (std_pbr_lighting.frag.glsl): v = asin(d.z)/pi + 0.5,
        // u = atan2(-d.y, d.x)/(2*pi) + 0.5
        double elev = ((y + 0.5) / height - 0.5) * osg::PI;
        double ce = cos(elev), se = sin(elev);
        for (int x = 0; x < width; ++x)
        {
            double a = ((x + 0.5) / width - 0.5) * 2.0 * osg::PI;
            osg::Vec3d dir(cos(a) * ce, -sin(a) * ce, se); dir.normalize();
            float rgb[3];
            atmosphereColor(dir, sun, 6.0, 1.8, 0.0025, 0.9, skyGain * 0.5, ground, rgb);
            if (night > 0.0f)
            {
                double h = exp(-osg::maximum(dir.z(), 0.0) * 2.2);
                rgb[0] += (float)((glowHigh.x() * (1.0 - h) + glowLow.x() * h) * night);
                rgb[1] += (float)((glowHigh.y() * (1.0 - h) + glowLow.y() * h) * night);
                rgb[2] += (float)((glowHigh.z() * (1.0 - h) + glowLow.z() * h) * night);
            }
            float* p = data + ((size_t)y * width + x) * 3;
            p[0] = rgb[0]; p[1] = rgb[1]; p[2] = rgb[2];
        }
    }
    image->setInternalTextureFormat(GL_RGB32F_ARB);
    osg::Texture2D* tex = new osg::Texture2D(image.get());
    tex->setFilter(osg::Texture2D::MIN_FILTER, osg::Texture2D::LINEAR);
    tex->setFilter(osg::Texture2D::MAG_FILTER, osg::Texture2D::LINEAR);
    tex->setWrap(osg::Texture2D::WRAP_S, osg::Texture2D::MIRROR);
    tex->setWrap(osg::Texture2D::WRAP_T, osg::Texture2D::MIRROR);
    return tex;
}
