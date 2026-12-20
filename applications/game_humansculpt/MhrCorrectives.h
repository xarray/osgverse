#ifndef GAME_HUMANSCULPT_MHRCORRECTIVES_H
#define GAME_HUMANSCULPT_MHRCORRECTIVES_H

#include <osg/Matrix>
#include <osg/Quat>
#include <osg/Vec3>
#include <cstdint>
#include <string>
#include <vector>

namespace humansculpt
{
    /** Sparse, quantized runtime evaluator for Meta MHR pose correctives.
        The compact .mhrp archive stores 3000 hidden ReLU units (91 shared
        vertex supports, 7-bit quantized offsets) and the sparse first layer
        of the pose correctives MLP. */
    class MhrPoseCorrectives
    {
    public:
        MhrPoseCorrectives();

        bool load(const std::string& file, std::string* error = NULL);
        bool isLoaded() const { return _loaded; }
        const std::string& getFile() const { return _file; }

        int getVertexCount() const { return _vertexCount; }
        int getHiddenCount() const { return _hiddenCount; }
        int getFeatureCount() const { return _featureCount; }
        int getJointCount() const { return _jointCount; }
        int getSupportCount() const { return _supportCount; }
        int getNonzeroComponents() const { return _nonzeroComponents; }
        int getSparseEntryCount() const { return _sparseEntryCount; }
        double getLoadMs() const { return _loadMs; }
        double getQuantMaxErrorMm() const { return _quantMaxErrorMm; }
        double getLastEvalMs() const { return _lastEvalMs; }
        double getAverageEvalMs() const { return _evals ? (_totalEvalMs / _evals) : 0.0; }

        /** Evaluate raw pose-corrective offsets in MHR centimetres. features
            holds 750 values = 125 joints (joints 2..126) * 6D rotation features. */
        void evaluateFeatures(const float* features, std::vector<osg::Vec3>& offsetsCm);

        /** Build the 750 pose features from local joint rotations:
            delta = inverse(jointPrerotation) * localRotation, converted to Euler
            XYZ and MHR's 6D representation with diagonal offsets removed. */
        void computeFeatures(const std::vector<osg::Quat>& localRotations,
                             const std::vector<osg::Quat>& jointPrerotations,
                             std::vector<float>& features) const;

        /** Convenience helper: derive local rotations from model-space matrices. */
        static void extractLocalRotations(const std::vector<osg::Matrix>& modelMatrices,
                                          const std::vector<int16_t>& parents,
                                          std::vector<osg::Quat>& localRotations);

        /** Deterministic test pose used by the packing tool and verification. */
        static void makeTestEulerAngles(int jointCount, std::vector<float>& eulerXYZ);
        static void buildFeaturesFromEuler(const float* eulerXYZ, int jointCount,
                                           std::vector<float>& features);
        static osg::Quat eulerXYZToQuat(float rx, float ry, float rz);

        /** Golden sample offsets stored by the packer for --verify-correctives. */
        bool getVerifyOffsets(std::vector<int>& vertices, std::vector<osg::Vec3>& offsetsCm) const;

    protected:
        bool _loaded;
        std::string _file;
        int _hiddenCount, _featureCount, _jointCount, _vertexCount;
        int _quantBits, _quantMax, _supportCount, _nonzeroComponents, _sparseEntryCount;
        double _quantMaxErrorMm, _loadMs, _lastEvalMs, _totalEvalMs;
        unsigned int _evals;

        std::vector<int16_t> _hiddenSupport;
        std::vector<float> _hiddenScale;
        std::vector<uint32_t> _valueOffset;
        std::vector<uint32_t> _supportOffset;
        std::vector<uint32_t> _supportVertices;
        std::vector<int8_t> _valuesX, _valuesY, _valuesZ;
        std::vector<uint32_t> _sparseOffset;
        std::vector<uint16_t> _sparseInputs;
        std::vector<float> _sparseWeights;
        std::vector<int> _verifyVertices;
        std::vector<osg::Vec3> _verifyOffsets;
    };
}

#endif
