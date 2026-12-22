#ifndef VALDRADA_CROWD_H
#define VALDRADA_CROWD_H

// Photoreal walking crowd built from the upstream peds24 CARLA-derived assets:
//   - bodies/<body>.glb: LOD2 skinned mesh (positions, normals, UVs, 4 joints +
//     weights, _SLOT/_CLS/_PART per-vertex tags)
//   - manifest.json: skeleton bones/parents, per-body reference transforms and
//     inverse bind matrices, outfit variants mapping each mesh slot to a KTX2
//     texture-array layer
//   - clips.json + clips_gen2.bin: per-skeleton animation clips (quats + trans)
//   - tex/albedo.ktx2 + hair.ktx2: texture arrays decoded once and packed into
//     a per-template 2D atlas (DiffuseMap of the deferred GBuffer); the UVs of
//     each vertex are remapped into their layer's atlas cell, hair cards keep
//     their alpha so the GBuffer's alpha test gives strands
//
// CPU linear-blend skinning runs on LOD2 meshes (~3-5k triangles each) for a
// modest number of visible walkers; the gait clip is the upstream adult walk
// (s_neutral_walk) with the hips height rescaled to each body.

#include <osg/Geometry>
#include <osg/StateSet>
#include <osg/Texture2D>
#include <osg/Vec2>
#include <osg/Vec3>
#include <osg/Vec4>
#include <osg/ref_ptr>
#include <string>
#include <vector>

struct CrowdSkinVertex
{
    osg::Vec3 pos, norm;
    osg::Vec2 uv;                          // remapped into the template atlas
    float joints[4];
    float weights[4];
    CrowdSkinVertex()
    { joints[0] = joints[1] = joints[2] = joints[3] = 0.0f;
      weights[0] = weights[1] = weights[2] = weights[3] = 0.0f; }
};

struct CrowdSkeleton
{
    std::vector<int> parents;
    std::vector<osg::Vec3> refT;
    std::vector<osg::Vec4> refR;          // quaternion xyzw
    std::vector<float> ibm;               // 16 floats / bone, column-major
};

struct CrowdClip
{
    std::string name, kind, age;
    int skeleton;                          // 2 = gen2, 3 = gen3
    int row, frames, fps, nb;
    float speed, hipsH;
    bool loop;
    float meanHipX, meanHipY;             // loop horizontal centring (fixLoop)
    const std::vector<float>* data;       // nb * 8 floats per frame row
    CrowdClip() : skeleton(2), row(0), frames(0), fps(30), nb(0), speed(1.0f),
                  hipsH(1.0f), loop(true), meanHipX(0.0f), meanHipY(0.0f), data(NULL) {}
};

struct CrowdTemplate
{
    std::string name, bodyName, gender, age;
    float scale, height;
    int hips;
    float hipsH;
    int clip;
    bool frontPos;                         // model faces +Z in the glTF skin space
    CrowdSkeleton skel;
    std::vector<CrowdSkinVertex> verts;
    std::vector<unsigned int> indices;
    osg::ref_ptr<osg::Vec2Array> uvs;
    osg::ref_ptr<osg::Vec4Array> whiteColors;
    osg::ref_ptr<osg::Texture2D> atlas;
    osg::ref_ptr<osg::StateSet> stateSet;
    CrowdTemplate() : scale(1.0f), height(1.75f), hips(0), hipsH(1.0f), clip(-1), frontPos(true) {}
};

struct CrowdInstance
{
    int tmpl;
    float time;                            // clip frame cursor
    float phase;
    osg::ref_ptr<osg::Geometry> geom;
    osg::ref_ptr<osg::Vec3Array> pos, norm;
    CrowdInstance() : tmpl(-1), time(0.0f), phase(0.0f) {}
};

class ValdradaCrowdLibrary
{
public:
    static ValdradaCrowdLibrary& instance();

    /** Load templates from <modelsDir>/peds24. Returns false when the assets are
        absent/unreadable, in which case the caller keeps procedural walkers. */
    bool load(const std::string& modelsDir, int maxTemplates = 6);
    bool ready() const { return !_templates.empty(); }
    int templateCount() const { return (int)_templates.size(); }
    const CrowdTemplate* getTemplate(int i) const;
    const CrowdClip* getClip(int i) const;

    bool createInstance(int tmplIndex, CrowdInstance& out, unsigned int seed);
    void updateInstance(CrowdInstance& inst, float dt, float speed, float pace = 1.0f);

private:
    ValdradaCrowdLibrary();
    std::vector<CrowdTemplate> _templates;
    std::vector<CrowdClip> _clips;
    std::vector<float> _clipData2, _clipData3;
    std::vector<int> _parents2, _parents3;
    int _nb2, _nb3, _hips2, _hips3;
    bool _loaded;
};

#endif
