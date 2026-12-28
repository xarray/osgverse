#ifndef MANA_READERWRITER_LOADSCENE_FBX_HPP
#define MANA_READERWRITER_LOADSCENE_FBX_HPP

#include <osg/Texture2D>
#include <osg/Geode>
#include <osg/MatrixTransform>
#include <iterator>
#include <fstream>
#include <iostream>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include <animation/PlayerAnimation.h>
#include "3rdparty/ufbx.h"
#include "Export.h"
struct ufbx_skin_deformer;

namespace osgVerse
{
    class LoaderFBX : public osg::Referenced
    {
    public:
        // usingPBR: 0 - disabled, 1: enabled, 2: forced; skinning: false loads a static mesh
        // only (no PlayerAnimation / OZZ skinning data)
        LoaderFBX(std::istream& in, const std::string& d, int usingPBR = 1, bool skinning = true);

        osg::MatrixTransform* getRoot() { return _root.get(); }
        ufbx_scene* getFbxScene() { return _scene; }

    protected:
        virtual ~LoaderFBX();
        void createNode(osg::Group* parent, osg::MatrixTransform* node, ufbx_node* srcNode);
        void createAnimation(ufbx_anim_layer* layer, const std::string& group, double t0, double t1,
                             std::map<osg::Transform*, PlayerAnimation::AnimationData>& boneAnimMap);
        void createAnimation(PlayerAnimation::AnimationData& anim, ufbx_anim_layer* layer,
                             const ufbx_anim_prop& prop, int order);

        osg::Node* createMesh(const osg::Matrix& matrix, ufbx_mesh* srcMesh);
        osg::StateSet* createMaterial(ufbx_material* mtl);
        osg::Texture* applyMaterialData(ufbx_material_map* color, ufbx_material_map* factor);

        inline osg::Vec2 toVec2(const ufbx_vec2& v) const { return osg::Vec2(v.x, v.y); }
        inline osg::Vec3 toVec3(const ufbx_vec3& v) const { return osg::Vec3(v.x, v.y, v.z); }
        inline osg::Vec4 toVec4(const ufbx_vec4& v) const { return osg::Vec4(v.x, v.y, v.z, v.w); }
        inline osg::Quat toQuat(const ufbx_quat& v) const { return osg::Quat(v.x, v.y, v.z, v.w); }
        inline osg::Matrix toMatrix(const ufbx_matrix& m) const
        {
            return osg::Matrix(m.m00, m.m10, m.m20, 0.0,
                               m.m01, m.m11, m.m21, 0.0,
                               m.m02, m.m12, m.m22, 0.0,
                               m.m03, m.m13, m.m23, 1.0);
        }

        inline osg::Vec4 toColorValue(ufbx_material_map& map) const
        {
            switch (map.value_components)
            {
            case 4: return toVec4(map.value_vec4);
            case 3: return osg::Vec4(toVec3(map.value_vec3), 1.0f);
            case 1: return osg::Vec4(map.value_real, map.value_real, map.value_real, 1.0f);
            }
            return osg::Vec4(1.0f, 1.0f, 1.0f, 1.0f);
        }

        struct SkinningData
        {
            typedef std::vector<std::pair<unsigned int, float>> JointWeights;
            std::map<osg::Geometry*, std::vector<JointWeights>> skinningDataList;
            std::vector<std::pair<int, osg::Matrix>> boneIndexAndMatrices;
            ufbx_skin_deformer* deformer;
        };
        std::map<osg::Geode*, SkinningData> _skinningDataMap;
        
        struct BlendShapeTarget
        {
            BlendShapeAnimation* callback;
            unsigned int shapeIndex;
            BlendShapeTarget(BlendShapeAnimation* cb = NULL, unsigned int idx = 0)
                : callback(cb), shapeIndex(idx) {}
        };
        void collectBlendShapeAnimation(ufbx_anim_layer* layer, double t0, double t1,
                                        std::vector<PlayerAnimation::BlendShapeAnimationTrack>& tracks);

        std::map<unsigned int, osg::observer_ptr<osg::MatrixTransform>> _boneToNodeMap;
        std::map<unsigned int, osg::ref_ptr<osg::MatrixTransform>> _nodes;
        std::map<unsigned int, osg::ref_ptr<osg::Image>> _images;
        std::map<ufbx_material*, osg::ref_ptr<osg::StateSet>> _materials;
        std::map<ufbx_material*, osg::ref_ptr<osg::Texture>> _ormTextureMap;
        std::map<ufbx_blend_channel*, std::vector<BlendShapeTarget>> _blendShapeTargets;
        std::set<std::string> _blendShapeNames;
        std::map<osg::Transform*, PlayerAnimation::AnimationData> _animations;
        std::map<osg::Transform*, std::pair<int, osg::Vec3d>> _animationStates;

        osg::ref_ptr<osg::MatrixTransform> _root;
        ufbx_scene* _scene;
        std::string _workingDir;
        int _usingMaterialPBR; bool _enableSkinning;
    };

    OSGVERSE_RW_EXPORT osg::ref_ptr<osg::Group> loadFbx(const std::string& file, int usingPBR,
                                                        bool skinning = true);
    OSGVERSE_RW_EXPORT osg::ref_ptr<osg::Group> loadFbx2(std::istream& in, const std::string& dir,
                                                         int usingPBR, bool skinning = true);

    /** Result of matching an animation-only FBX clip against an existing player skeleton. */
    struct FbxAnimationLoadReport
    {
        std::vector<std::string> unmatchedBones;     // animated in the FBX but absent in skeleton
        std::vector<std::string> parentMismatches;   // same bone name but different parent bone
        std::vector<std::string> unanimatedJoints;   // skeleton joints without tracks (rest pose used)
        int numTracks, numMatchedTracks;             // animated node tracks / matched to skeleton
        FbxAnimationLoadReport() : numTracks(0), numMatchedTracks(0) {}

        bool hasMismatch() const
        { return !unmatchedBones.empty() || !parentMismatches.empty(); }

        std::string toString() const
        {
            std::ostringstream ss;
            ss << "tracks = " << numMatchedTracks << "/" << numTracks;
            if (!unmatchedBones.empty())
            {
                ss << "\n  Unmatched animated bones (" << unmatchedBones.size() << "): ";
                for (size_t i = 0; i < unmatchedBones.size(); ++i)
                    ss << (i == 0 ? "" : ", ") << unmatchedBones[i];
            }
            if (!parentMismatches.empty())
            {
                ss << "\n  Parent mismatches (" << parentMismatches.size() << "): ";
                for (size_t i = 0; i < parentMismatches.size(); ++i)
                    ss << (i == 0 ? "" : "; ") << parentMismatches[i];
            }
            if (!unanimatedJoints.empty())
            {
                ss << "\n  Skeleton joints without tracks (" << unanimatedJoints.size() << "): ";
                for (size_t i = 0; i < unanimatedJoints.size(); ++i)
                    ss << (i == 0 ? "" : ", ") << unanimatedJoints[i];
            }
            return ss.str();
        }
    };

    /** Load an animation-only FBX (skeleton + take, no mesh or skin) onto an existing player.
        Tracks are matched to skeleton joints by bone name and parent hierarchy, so the clip
        does not need to be the FBX that created the player. When the skeleton does not match,
        a warning is printed, the report is filled and loading is skipped (unless allowPartial
        is true, in which case only the matched bones are used). */
    OSGVERSE_RW_EXPORT bool loadFbxAnimation(const std::string& file, PlayerAnimation& player,
                                             const std::string& key,
                                             FbxAnimationLoadReport* report = NULL,
                                             bool allowPartial = false);

    /** Options for retargeting an FBX clip onto a differently named / differently
        proportioned skeleton (for example Mixamo clips onto the MHR rig). */
    struct FbxAnimationRetargetOptions
    {
        // target joint name -> source FBX node/bone name
        std::map<std::string, std::string> boneMap;
        std::string rootJoint;             // target joint receiving root translation ("root")
        osg::Matrix sourceToTarget;        // source world -> target character space
        bool includeHorizontalRootMotion;  // keep X/Z root motion (default false: in-place)
        bool includeVerticalRootMotion;    // keep Y (up) root motion (default true)
        float rootMotionScale;             // <= 0: automatic (target root height / source height)
        double sampleRate;                 // resampling rate of the retargeted clip (Hz)
        osg::Vec3 sourceAimAxis;           // source bone local aim axis (Mixamo bones point +Y)
        // Optional rest-pose alignment chains: (target chain root joint, target child joint).
        // Each chain root (and its descendants) is re-oriented so that its reference direction
        // to the child matches the source bone's rest aim direction. This compensates for
        // T-pose vs A-pose rest differences before the animation deltas are applied.
        std::vector<std::pair<std::string, std::string>> alignmentChains;

        FbxAnimationRetargetOptions()
            : rootJoint("root"), sourceToTarget(osg::Matrix::identity()),
              includeHorizontalRootMotion(false), includeVerticalRootMotion(true),
              rootMotionScale(0.0f), sampleRate(30.0), sourceAimAxis(0.0f, 1.0f, 0.0f) {}
    };

    struct FbxRetargetReport
    {
        std::vector<std::string> unmatchedTargets;   // mapped targets with no source bone
        std::vector<std::string> unanimatedSources;  // mapped source bones without anim props
        int mappedJoints, sourceNodes, sampleCount;
        double duration, rootMotionScale;
        osg::Vec3 targetRootRest, targetRootEnd;     // target-space root translation
        FbxRetargetReport() : mappedJoints(0), sourceNodes(0), sampleCount(0),
            duration(0.0), rootMotionScale(1.0) {}
    };

    /** Load an FBX clip onto an existing index-based PlayerAnimation skeleton by
        retargeting world-space rotation deltas. Every mapped target joint gets
        R_world(t) = R_target_rest_world * C^-1 * (R_src_rest_world^-1 * R_src_world(t)) * C,
        so rest-pose differences (T-pose vs A-pose, axes, proportions) are preserved.
        Non-root joint translations stay at the target rest lengths; the root joint
        receives the (optionally in-place) source root displacement scaled to the
        target skeleton height. */
    OSGVERSE_RW_EXPORT bool loadFbxAnimationRetargeted(
        const std::string& file, PlayerAnimation& player, const std::string& key,
        const FbxAnimationRetargetOptions& options, FbxRetargetReport* report = NULL);
}

#endif
