#include "PathTracingMaterial.h"

using namespace osgVerse;

PathTracingMaterial::PathTracingMaterial()
    : osg::StateAttribute(), _albedo(0.8f, 0.8f, 0.8f, 1.0f), _emission(0.0f, 0.0f, 0.0f, 0.0f),
      _roughness(0.8f), _metallic(0.0f), _ior(1.5f)
{}

PathTracingMaterial::PathTracingMaterial(const PathTracingMaterial& m, const osg::CopyOp& op)
    : osg::StateAttribute(m, op), _albedo(m._albedo), _emission(m._emission),
      _roughness(m._roughness), _metallic(m._metallic), _ior(m._ior), _diffuseTex(m._diffuseTex)
{}

int PathTracingMaterial::compare(const osg::StateAttribute& sa) const
{
    COMPARE_StateAttribute_Types(PathTracingMaterial, sa)

    COMPARE_StateAttribute_Parameter(_albedo)
    COMPARE_StateAttribute_Parameter(_emission)
    COMPARE_StateAttribute_Parameter(_roughness)
    COMPARE_StateAttribute_Parameter(_metallic)
    COMPARE_StateAttribute_Parameter(_ior)
    return 0;  // passed all the above comparison macro tests
}

void PathTracingMaterial::fromOsgMaterial(const osg::Material* m)
{
    if (!m) return;
    osg::Vec4 diffuse = m->getDiffuse(osg::Material::FRONT);
    osg::Vec4 emission = m->getEmission(osg::Material::FRONT);
    _albedo = osg::Vec4(diffuse.x(), diffuse.y(), diffuse.z(), diffuse.w());
    float intensity = osg::maximum(emission.x(), osg::maximum(emission.y(), emission.z()));
    _emission = (intensity > 0.0f) ? osg::Vec4(emission.x() / intensity, emission.y() / intensity,
                                               emission.z() / intensity, intensity) : osg::Vec4(0, 0, 0, 0);
    _roughness = 1.0f - m->getShininess(osg::Material::FRONT);
}
