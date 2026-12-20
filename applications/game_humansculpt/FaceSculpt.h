#ifndef GAME_HUMANSCULPT_FACESSCULPT_H
#define GAME_HUMANSCULPT_FACESSCULPT_H

#include "FaceParameters.h"
#include <osg/Vec3>
#include <vector>

namespace humansculpt
{
    struct MhrAsset;

    /** CPU face deformation engine: semantic regional slider transforms,
        landmark RBF solver (A^T W A + lambda I)x = A^T W d, compact precision
        point edits and optional Laplacian smoothing of the sculpt field. */
    class FaceSculptEngine
    {
    public:
        explicit FaceSculptEngine(const MhrAsset& asset);

        void applySemantic(const FaceParameters& params, std::vector<osg::Vec3>& positions);
        void applySculpt(const FaceSculptState& state, std::vector<osg::Vec3>& positions);

        /** Compact smooth kernel used for landmark bases and precision edits. */
        static float compactKernel(float normalizedDistance);

        /** Exposed for verification: solve landmark RBF coefficients (base metres). */
        bool computeLandmarkSolution(const FaceSculptState& state,
                                     std::vector<osg::Vec3>& coeffM) const;
        int landmarkCount() const { return (int)faceLandmarks().size(); }
        osg::Vec3 landmarkBaseM(int index) const;

    protected:
        struct CompiledOp
        {
            osg::Vec3 centerM, translateM, rotateRad, scaleFrac;
            bool hasScale, hasRot;
            std::vector<std::pair<int, float> > influence;
        };

        void ensureBaseData();
        void ensureOps();
        void ensureLandmarkData();
        void ensureAdjacency();
        void buildSolveMatrix(const FaceSculptState& state, std::vector<double>& matrix) const;

        const MhrAsset* _asset;
        bool _baseReady, _opsReady, _landmarksReady, _adjReady;
        std::vector<osg::Vec3> _baseCm;
        std::vector<float> _headMask;
        std::vector<int> _headVerts;
        std::vector<uint32_t> _triUnique;
        std::vector<std::vector<CompiledOp> > _sliderOps;

        std::vector<osg::Vec3> _lmBaseM;
        std::vector<float> _lmRadiusM;
        std::vector<int> _lmMirror;
        std::vector<int> _sculptVerts;
        std::vector<float> _basis;          // sculptVerts * landmarkCount
        std::vector<float> _landmarkKernel; // landmarkCount * landmarkCount

        std::vector<std::vector<int> > _adj;
    };
}

#endif
