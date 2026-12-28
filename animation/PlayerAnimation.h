#ifndef MANA_ANIM_PLAYERANIMATION_HPP
#define MANA_ANIM_PLAYERANIMATION_HPP

#include <osg/Version>
#include <osg/Texture2D>
#include <osg/Geometry>
#include <osg/AnimationPath>
#include <functional>

namespace osgVerse
{
    class BlendShapeAnimation;

    /** The player animation support class */
    class PlayerAnimation : public osg::NodeCallback
    {
    public:
        typedef float (*SetJointWeightFunc)(int, int, void*);
        /** Optional per-frame pre-skinning modifier. It receives each OZZ mesh index and its
            flat xyz positions / normals (float arrays, vertexCount vertices) and may modify
            them in place before skinning. Used for procedural morph targets and face sculpts. */
        typedef std::function<void(int, float*, float*, int)> MeshModifierFunc;
        typedef void (*ValidateSkinningFunc)(osg::Vec3*, osg::Vec3*, int, int);

        PlayerAnimation();
        PlayerAnimation(const PlayerAnimation& copy, const osg::CopyOp& copyop = osg::CopyOp::SHALLOW_COPY);
        META_Object(osgVerse, PlayerAnimation)
        void setSkinningValidator(ValidateSkinningFunc func);
        virtual void operator()(osg::Node* node, osg::NodeVisitor* nv);

        void setMeshModifier(const MeshModifierFunc& func) { _meshModifier = func; }
        const MeshModifierFunc& getMeshModifier() const { return _meshModifier; }
        void setPlaying(bool b, bool rp = false) { _animated = b; _restPose = rp; }
        void setDrawingSkeleton(bool b) { _drawSkeleton = b; }
        void setDrawingSkinning(bool b) { _drawSkinning = b; }

        bool getPlaying(bool* rp = NULL) const { if (rp) *rp = _restPose; return _animated; }
        bool getDrawingSkeleton() const { return _drawSkeleton; }
        bool getDrawingSkinning() const { return _drawSkinning; }

        struct GeometryJointData
        {
            typedef std::vector<std::pair<osg::Transform*, float>> JointWeights;  // [joint, weight]
            std::vector<JointWeights> _weightList;  // size equals to vertex count
            std::map<osg::Transform*, osg::Matrixf> _invBindPoseMap;  // [joint, invBindPose]

            /** [joint, bind->rest delta] in character space. A rig may store a bind pose (the
                pose the mesh was skinned in) different from the node rest pose (what the OZZ
                skeleton uses). OZZ requires vertices to be expressed in the skeleton rest pose,
                so the mesh must be retargeted from bind to rest at load time; otherwise it looks
                correct when no animation plays but detaches from the bones as soon as they move.
                Identity when bind == rest, which is the common case. */
            std::map<osg::Transform*, osg::Matrixf> _bindToRestMap;
            osg::ref_ptr<osg::StateSet> _stateset;

            /** Transform from model/world space to the character space, which is the parent space
                of the root joint. It lets the importer keep vertices, inverse bind poses and the
                OZZ skeleton in one single space, so that no transform above the skeleton root is
                lost or applied twice. Identity by default. */
            osg::Matrix _toCharacter;
            GeometryJointData() : _toCharacter(osg::Matrix::identity()) {}
        };

        struct AnimationData
        {
            std::map<std::string, std::string> _interpolations;
            std::vector<std::pair<float, float>> _morphFrames;
            std::vector<std::pair<float, osg::Vec3>> _positionFrames, _scaleFrames;
            std::vector<std::pair<float, osg::Vec4>> _rotationFrames;

            osg::AnimationPath* toAnimationPath() const;
            void fromAnimationPath(const osg::AnimationPath* path);
        };

        /** Index based skeleton joint. Unlike GeometryJointData which references scene graph
            nodes, a JointBinding only stores names/indices, so the binding keeps valid when the
            scene graph is rebuilt, shared between players, or generated procedurally (SMPL-X,
            SkinTokens). */
        struct JointBinding
        {
            std::string name;
            int parent;  // -1 for root joints
            osg::Vec3 translation, scale;
            osg::Quat rotation;

            JointBinding() : parent(-1), scale(1.0f, 1.0f, 1.0f) {}
            osg::Matrix toMatrix() const
            { return osg::Matrix::scale(scale) * osg::Matrix::rotate(rotation)
                     * osg::Matrix::translate(translation); }
        };

        /** Index based skinned mesh. All vertex attributes and inverse bind poses must be
            expressed in the same character space, which is the parent space of the root joint
            (i.e. what LocalToModelJob composes the skeleton into). */
        struct MeshBinding
        {
            osg::ref_ptr<osg::Vec3Array> positions, normals;
            osg::ref_ptr<osg::Vec4Array> tangents;
            osg::ref_ptr<osg::Vec2Array> uvs;
            osg::ref_ptr<osg::Vec4ubArray> colors;
            osg::ref_ptr<osg::DrawElementsUInt> indices;

            std::vector<uint16_t> jointIndices;  // 4 per vertex, index into the joint list
            std::vector<float> jointWeights;     // 4 per vertex, normalized to 1
            std::vector<osg::Matrix> inverseBindPoses;  // one per skeleton joint

            osg::ref_ptr<osg::StateSet> stateSet;
            osg::ref_ptr<BlendShapeAnimation> blendshape;
            std::string name;
        };

        /** Initialize the player from index based bindings. This is the recommended entry for
        *   procedurally generated characters (SMPL-X / SkinTokens) and does not depend on any
        *   scene graph node name or pointer. See MeshBinding for the expected character space.
        */
        bool initialize(const std::vector<JointBinding>& joints,
                        const std::vector<MeshBinding>& meshes);
        /** Update rest joint transforms and inverse bind poses in place without
            rebuilding meshes/geometry. The joint count and mesh topology must
            match the existing bindings; used for procedural body proportion edits. */
        bool updateBindPose(const std::vector<JointBinding>& joints,
                            const std::vector<osg::Matrix>& inverseBindPoses);

        /** Initialize the player skeleton and mesh from OSG scene graph
        *   - skeletonRoot: node_name = joint_name/parent_idx, matrix = rest_pose
        *   - meshRoot: geometry = ozz_mesh (part.pos/normal/uv/tangents/colors)
        *   - jointDataMap: joint_idx/weight (per vertex), inverse_bind_poses (per joint-in-geom)
        */
        bool initialize(osg::Node& skeletonRoot, osg::Node& meshRoot,
                        const std::map<osg::Geometry*, GeometryJointData>& jointDataMap);
        bool initialize(const std::vector<osg::Transform*>& nodes,
                        const std::vector<osg::Geometry*>& meshList,
                        const std::map<osg::Geometry*, GeometryJointData>& jointDataMap);
        std::string report(bool withJointWeights) const;

        void setModelRoot(osg::Node* node) { _modelRoot = node; }
        osg::Node* getModelRoot() const { return _modelRoot.get(); }
        osg::Node* getSkeletonRootInModel() const { return _skeletonRoot.get(); }

        /// Initialize the player from ozz skeleton and mesh files
        bool initialize(const std::string& skeleton, const std::string& mesh);

        /// Load animation data from ozz files
        bool loadAnimation(const std::string& key, const std::string& animation);

        /// Load animation data from structure
        bool loadAnimation(const std::string& key, const std::vector<osg::Transform*>& nodes,
                           const std::map<osg::Transform*, AnimationData>& animDataMap);
        bool loadAnimation(const std::string& key, const std::vector<osg::Transform*>& nodes,
                           const std::map<osg::Transform*, osg::ref_ptr<osg::AnimationPath>>& animDataMap);

        /** Rebuild an animation from exported track data, without requiring any scene graph node.
            dataList is indexed by skeleton joint, which is what getAnimationDataList() returns. */
        bool loadAnimation(const std::string& key, const std::vector<AnimationData>& dataList);
        void unloadAnimation(const std::string& key);

        /* Update functions */
        bool update(const osg::FrameStamp& fs, bool paused);
        bool applyMeshes(osg::Geode& meshDataRoot, bool withSkinning);
        bool applyTransforms(osg::Transform& root, bool createIfMissing, bool withShape = false,
                             osg::Node* shapeNode = NULL, int rootBoneIndex = 0);

        /* Update IK functions */
        struct JointIkData { int joint; float weight; osg::Vec3 localUp; osg::Vec3 localForward; };
        bool updateAimIK(const osg::Vec3& target, const std::vector<JointIkData>& chain,
                         const osg::Vec3& aimOffset = osg::Vec3(), const osg::Vec3& pole = osg::Y_AXIS);
        bool updateTwoBoneIK(const osg::Vec3& target, int start, int mid, int end, bool& reached,
                             float weight = 1.0f, float soften = 1.0f, float twist = 0.0f,
                             const osg::Vec3& midAxis = osg::Z_AXIS, const osg::Vec3& pole = osg::Y_AXIS);

        /* Skeleton set/get functions */
        typedef std::pair<int, int> ThisAndParent;
        std::vector<ThisAndParent> getSkeletonIndices(int from = -1) const;
        std::string getSkeletonJointName(int joint) const;
        int getSkeletonJointIndex(const std::string& joint) const;

        typedef std::pair<int, float> JointAndWeight;
        typedef std::map<osg::Vec3, std::vector<JointAndWeight>> VertexWeights;
        VertexWeights getSkeletonVertexWeights() const;

        void setModelSpaceJointMatrix(int joint, const osg::Matrix& m);
        osg::Matrix getModelSpaceJointMatrix(int joint) const;
        osg::BoundingBox computeSkeletonBounds() const;

        /** Get the model space matrices of the skeleton's rest (bind) pose, one for each joint. They
            can be used to build a physics ragdoll matching the animated character, see
            PhysicsHuman::create(). */
        std::vector<osg::Matrix> getSkeletonRestPoseMatrices() const;

        /** Serialization helper: index based bindings used to (re)build this player. They are
            filled when initialize(joints, meshes) is called; the file based entry points store
            the skeleton/mesh/animation file names instead. */
        std::vector<JointBinding>& getJointBindings() { return _jointBindings; }
        const std::vector<JointBinding>& getJointBindings() const { return _jointBindings; }
        std::vector<MeshBinding>& getMeshBindings() { return _meshBindings; }
        const std::vector<MeshBinding>& getMeshBindings() const { return _meshBindings; }
        void setSkeletonFile(const std::string& f) { _skeletonFile = f; }
        void setMeshFile(const std::string& f) { _meshFile = f; }
        const std::string& getSkeletonFile() const { return _skeletonFile; }
        const std::string& getMeshFile() const { return _meshFile; }
        std::map<std::string, std::string>& getAnimationFiles() { return _animationFiles; }
        const std::map<std::string, std::string>& getAnimationFiles() const { return _animationFiles; }
        std::map<std::string, std::vector<AnimationData>>& getAnimationDataList() { return _animationDataList; }
        const std::map<std::string, std::vector<AnimationData>>& getAnimationDataList() const
        { return _animationDataList; }
        void setBlendingThreshold(float t) { _blendingThreshold = t; }
        float getBlendingThreshold() const { return _blendingThreshold; }

        /** Let an external system (usually a physics ragdoll) drive the skeleton: while enabled,
            update() no longer computes model space joint matrices from animations, and they are
            expected to be set by setModelSpaceJointMatrix() before each frame instead. */
        void setSkeletonDrivenExternally(bool b) { _externalDriven = b; }
        bool getSkeletonDrivenExternally() const { return _externalDriven; }

        /* Animation set/get functions */
        std::vector<std::string> getAnimationNames() const;
        float getAnimationWeight(const std::string& key) const;
        float getAnimationStartTime(const std::string& key);
        float getTimeRatio(const std::string& key) const;
        float getDuration(const std::string& key) const;
        
        float getPlaybackSpeed(const std::string& key) const;
        void setPlaybackSpeed(const std::string& key, float s);

        void select(const std::string& key, float weight, bool looping, bool clearOthers = true);
        void selectPartial(const std::string& key, float weight, bool looping,
                           SetJointWeightFunc func, void* userData);
        void seek(const std::string& key, float timeRatio);

        /* Blendshape set/get functions */
        void setBlendShape(const std::string& key, float weight);
        void clearAllBlendShapes();
        std::vector<std::string> getBlendshapeNames() const;

        /** Per-shape weight curve for named animation clips. `frames` holds (normalized time
            ratio [0,1], weight) pairs; while a clip with tracks is active the corresponding
            blend shape weights are sampled from the clip time instead of manual weights. */
        struct BlendShapeAnimationTrack
        {
            BlendShapeAnimation* callback;
            unsigned int shapeIndex;
            std::vector<std::pair<float, float>> frames;
            BlendShapeAnimationTrack() : callback(NULL), shapeIndex(0) {}
        };
        bool loadBlendShapeAnimation(const std::string& key,
                                     const std::vector<BlendShapeAnimationTrack>& tracks);

        BlendShapeAnimation* getBlendShapeCallback(int i) { return _blendshapes[i].get(); }
        const BlendShapeAnimation* getBlendShapeCallback(int i) const { return _blendshapes[i].get(); }
        unsigned int getNumBlendShapeCallbacks() const { return _blendshapes.size(); }

    protected:
        virtual ~PlayerAnimation();
        bool initializeInternal();
        bool loadAnimationInternal(const std::string& key);
        bool exportJointBindings();
        bool exportMeshBindings();
        void updateSkeletonMesh(osg::Geometry& geom);

        std::vector<osg::ref_ptr<BlendShapeAnimation>> _blendshapes;
        std::vector<osg::ref_ptr<osg::StateSet>> _meshStateSetList;
        osg::observer_ptr<osg::Node> _modelRoot, _skeletonRoot;
        osg::ref_ptr<osg::Referenced> _internal;
        std::vector<JointBinding> _jointBindings;
        std::vector<MeshBinding> _meshBindings;
        std::map<std::string, std::string> _animationFiles;
        std::map<std::string, std::vector<AnimationData>> _animationDataList;
        std::string _skeletonFile, _meshFile;
        float _blendingThreshold;
        MeshModifierFunc _meshModifier;
        bool _animated, _drawSkeleton, _drawSkinning, _restPose, _externalDriven;
    };

}

#endif
