#ifndef OSGVERSE_PIPELINE_PATH_TRACING_MATERIAL_H
#define OSGVERSE_PIPELINE_PATH_TRACING_MATERIAL_H

#include <osg/StateAttribute>
#include <osg/Material>
#include <osg/Texture2D>

namespace osgVerse
{
    /** Material of the GPU path tracer (see PipelinePathTracing), attached to any StateSet of
        the traced scene graph. Objects without a PathTracingMaterial fall back to osg::Material
        (its diffuse/emission/shininess values are converted), and to a default gray one
        otherwise. This attribute is read by the scene extractor only, it never reaches GL
        state; it shares the MATERIAL attribute type slot of osg::Material, so set either
        one per StateSet (the last one set wins) */
    class PathTracingMaterial : public osg::StateAttribute
    {
    public:
        PathTracingMaterial();
        PathTracingMaterial(const PathTracingMaterial& m, const osg::CopyOp& op = osg::CopyOp::SHALLOW_COPY);

        META_StateAttribute(osgVerse, PathTracingMaterial, osg::StateAttribute::MATERIAL);

        virtual int compare(const osg::StateAttribute& sa) const;

        /** Base color (rgb) and opacity (a, 1 = fully opaque) */
        void setAlbedo(const osg::Vec4& c) { _albedo = c; }
        const osg::Vec4& getAlbedo() const { return _albedo; }

        /** Emissive light of the surface: rgb * intensity. Any positive value turns the object
            into an area light of the path tracer; the extractor collects such triangles into
            the light sampling list */
        void setEmission(const osg::Vec4& e) { _emission = e; }
        const osg::Vec4& getEmission() const { return _emission; }

        /** Oren-Nayar-ish diffuse / GGX specular blend of the standard path tracer model:
            metallic = 0 makes a pure dielectric (diffuse + weak specular), metallic = 1 a
            fully conducting surface colored by albedo */
        void setRoughness(float r) { _roughness = r; }
        float getRoughness() const { return _roughness; }
        void setMetallic(float m) { _metallic = m; }
        float getMetallic() const { return _metallic; }

        /** Dielectric refraction index (unused by the current shader, kept for glass support) */
        void setIor(float i) { _ior = i; }
        float getIor() const { return _ior; }

        /** Diffuse texture of the material (rgb modulates albedo; not implemented by the
            extractor yet, reserved for the texture-atlas pass) */
        void setDiffuseTexture(osg::Texture2D* tex) { _diffuseTex = tex; }
        osg::Texture2D* getDiffuseTexture() const { return _diffuseTex.get(); }

        /** Fill in the parameters from a classic osg::Material (diffuse -> albedo,
            emission -> emission, shininess -> roughness) */
        void fromOsgMaterial(const osg::Material* m);

    protected:
        virtual ~PathTracingMaterial() {}
        osg::Vec4 _albedo, _emission;
        float _roughness, _metallic, _ior;
        osg::ref_ptr<osg::Texture2D> _diffuseTex;
    };
}

#endif
