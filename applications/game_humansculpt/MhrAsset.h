#ifndef GAME_HUMANSCULPT_MHRASSET_H
#define GAME_HUMANSCULPT_MHRASSET_H

#include <osg/BoundingBox>
#include <osg/Geode>
#include <osg/Matrix>
#include <osg/Quat>
#include <osg/Referenced>
#include <osg/Vec2>
#include <osg/Vec3>
#include <osg/Vec4>
#include <animation/PlayerAnimation.h>
#include "BodyParameters.h"
#include "FaceSculpt.h"
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace humansculpt
{
    /** Decoded render-ready subset of Meta's Momentum Human Rig v1.2.2 LOD0.
        Stored in the compact .mhrc archive (see tools/pack_mhr.py). All MHR
        centimetre values are converted to metres on load; the skeleton rest
        matrices are in Y-up character space, matching PlayerAnimation's
        index-based binding conventions. */
    struct MhrAsset
    {
        enum { IdentityShapes = 45, ExpressionShapes = 72 };

        int jointCount, vertexCount, renderVertexCount, indexCount, shapeCount;
        std::vector<std::string> jointNames;
        std::vector<int16_t> parents;
        std::vector<osg::Vec3> jointOffsets;      // local rest translation, metres
        std::vector<osg::Quat> jointPrerotations; // local rest rotation
        std::vector<osg::Vec3> basePositions;     // unique vertices, metres
        std::vector<osg::Vec2> uvs;               // render vertices
        std::vector<uint32_t> baseIndices;        // render vertex -> unique vertex
        std::vector<uint32_t> indices;            // triangle list in render vertices
        std::vector<uint8_t> skinIndices;         // 4 per unique vertex
        std::vector<uint16_t> skinWeights;        // 4 per unique vertex, /65535

        // 117 shape vectors (45 identity + 72 facial expression): decoded from
        // the 12-bit payload at load to signed values [-2048, 2047] per component
        std::vector<float> shapeScales;           // cm per shape vector
        std::vector<int16_t> shapeValues;         // [shape][vertex][axis]

        MhrAsset() : jointCount(0), vertexCount(0), renderVertexCount(0),
                     indexCount(0), shapeCount(0) {}

        /** Decode one shape vector axis delta (metres) for a unique vertex. */
        osg::Vec3 getShapeDelta(int shape, int vertex) const;
    };

    /** Load and validate a compact .mhrc archive (xz-compressed payload). */
    bool loadMhrAsset(const std::string& file, MhrAsset& asset, std::string* error = NULL);

    /** Build the PlayerAnimation skeleton and skinned mesh bindings from the
        asset. The returned player is ready to be installed as the update
        callback of meshGeode. Because OZZ uses 16-bit indices, the 75,666
        render vertices are split into two submeshes under the 65,535 limit.
        meshRenderVertices (optional) receives, for each OZZ mesh index, the
        list of render-vertex indices used by that submesh (needed by
        MhrMorphDeformer). Returns false (with error text) if the skeleton or
        mesh cannot be built. */
    bool createMhrPlayer(const MhrAsset& asset, osg::Node* modelRoot,
                         osg::ref_ptr<osgVerse::PlayerAnimation>& player,
                         osg::ref_ptr<osg::Geode>& meshGeode,
                         std::vector<std::vector<uint32_t>>* meshRenderVertices = NULL,
                         std::string* error = NULL);

    /** CPU morph evaluator for MHR identity (45) and facial expression (72)
        shape vectors. It computes deformed base positions and normals, then
        writes them into the OZZ submesh buffers through PlayerAnimation's
        MeshModifierFunc hook before skinning. Recompute is lazy and only runs
        when coefficients change. */
    class MhrMorphDeformer : public osg::Referenced
    {
    public:
        explicit MhrMorphDeformer(const MhrAsset& asset);

        void setMeshRenderVertices(int meshIndex, const std::vector<uint32_t>& renderVertices);

        /** Enable the M2 body parameter layer: maps high-level sliders to
            identity coefficients, applies local anatomical sculpt and skeleton
            bone-length / height adjustments, and keeps the bind pose consistent. */
        void setBodyParameters(const BodyParameters& params);
        const BodyParameters& getBodyParameters() const { return _body; }
        bool isBodyEnabled() const { return _bodyEnabled; }

        /** Enable the M3 face sculpt layer (semantic sliders, landmark drag
            solver, precision edits) applied in base space before skeleton fit. */
        void setFaceParameters(const FaceParameters& params);
        void setFaceSculpt(const FaceSculptState& sculpt);
        void setFaceState(const FaceParameters& params, const FaceSculptState& sculpt);
        const FaceParameters& getFaceParameters() const { return _face; }
        const FaceSculptState& getFaceSculpt() const { return _faceSculpt; }
        bool isFaceEnabled() const { return _faceEnabled; }

        /** Linear rest transform mapping base-space face positions to final deformed
            positions (after skeleton proportion and height scaling). Used by the
            landmark drag UI to convert world drags into base-space offsets. */
        osg::Matrix getHeadDeformDelta() const { return _headDeformDelta; }
        FaceSculptEngine* getFaceSculptEngine() { return &_faceEngine; }

        /** Rest skeleton and inverse bind poses produced by the latest body
            evaluation. Feed them to PlayerAnimation::updateBindPose() after
            recompute() so OZZ skinning uses the matching bind pose. */
        const std::vector<osgVerse::PlayerAnimation::JointBinding>& getRestJointBindings() const
        { return _restJointBindings; }
        const std::vector<osg::Matrix>& getInverseBindPoses() const
        { return _restInverseBindPoses; }

        void setIdentity(const std::vector<float>& coeffs);
        void setExpression(const std::vector<float>& coeffs);
        void setIdentityExpression(const std::vector<float>& identity,
                                   const std::vector<float>& expression);
        void reset();
        void invalidate() { _dirty = true; }

        const std::vector<float>& getIdentity() const { return _identity; }
        const std::vector<float>& getExpression() const { return _expression; }

        /** Recompute unique/render deformed positions and normals immediately. */
        void recompute();

        /** Optional MHR pose correctives: offsets are raw cm deltas evaluated
            from the current joint rotations and added after body/face/skeleton
            deformation (scaled by the height fit factor) before skinning. */
        void setPoseCorrectiveOffsets(const std::vector<osg::Vec3>& offsetsCm, bool enabled);
        void clearPoseCorrectiveOffsets();
        bool hasPoseCorrectiveOffsets() const { return _poseOffsetsEnabled; }

        /** PlayerAnimation::MeshModifierFunc callback. Copies the current
            deformed render mesh into one OZZ submesh. */
        void modify(int meshIndex, float* positions, float* normals, int vertexCount);

        double getLastUpdateMs() const { return _lastUpdateMs; }
        double getAverageUpdateMs() const { return _updates ? (_totalMs / _updates) : 0.0; }
        unsigned int getUpdateCount() const { return _updates; }
        bool isDirty() const { return _dirty; }

        const std::vector<osg::Vec3>& getDeformedUniquePositions() const { return _uniquePositions; }
        const std::vector<osg::Vec3>& getDeformedUniqueNormals() const { return _uniqueNormals; }
        osg::BoundingBox computeBounds() const;

    protected:
        virtual ~MhrMorphDeformer() {}
        void computeNormals();
        void ensureBodyData();
        void applyBodySculpt();
        void applyBodySkeletonAndHeight();
        void refreshPoseCorrectives();
        int findJoint(const char* name) const;

        const MhrAsset* _asset;
        std::vector<float> _identity, _expression, _scratch;
        std::vector<osg::Vec3> _uniquePositions, _uniqueNormals, _renderPositions, _renderNormals;
        std::vector<osg::Vec3> _baseUniquePositions, _poseOffsetsCm;
        bool _poseOffsetsEnabled;
        float _poseScale;
        std::vector<uint32_t> _triUniqueIndices; // render index list -> unique vertices
        std::vector<std::vector<uint32_t>> _meshRenderVertices;
        std::vector<unsigned int> _meshAppliedGeneration;
        double _lastUpdateMs, _totalMs;
        unsigned int _updates, _generation;
        bool _dirty;

        bool _bodyEnabled, _bodyDataReady;
        BodyParameters _body;
        std::vector<osg::Vec3> _baseCm;
        std::vector<float> _regionArms, _regionLegs, _regionNeck;
        std::vector<osgVerse::PlayerAnimation::JointBinding> _baseJointBindings, _restJointBindings;
        std::vector<osg::Matrix> _baseWorlds, _invBaseWorlds, _restInverseBindPoses;
        std::map<std::string, int> _jointByName;

        bool _faceEnabled;
        FaceParameters _face;
        FaceSculptState _faceSculpt;
        FaceSculptEngine _faceEngine;
        osg::Matrix _headDeformDelta;
    };

    /** Build a subtle ground grid (Y-up, 0.25 m spacing) for the viewport. */
    osg::Node* createGroundGrid();
}

#endif
