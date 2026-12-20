#ifndef GAME_HUMANSCULPT_FACEPARAMETERS_H
#define GAME_HUMANSCULPT_FACEPARAMETERS_H

#include <osg/Vec3>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace humansculpt
{
    /** One local region transform/kernel operation of a face semantic slider.
        Centers and radii are in MHR centimetre character space. translate is
        mm at slider=100, rotate is degrees, scale is a fractional factor. */
    struct FaceOp
    {
        osg::Vec3 centerCm, radiiCm, translateMm, rotateDeg, scaleFrac;
        bool mirror;
        FaceOp() : centerCm(0, 0, 0), radiiCm(1, 1, 1), translateMm(0, 0, 0),
                   rotateDeg(0, 0, 0), scaleFrac(0, 0, 0), mirror(false) {}
    };

    struct FaceSliderDef
    {
        std::string id, label, group;
        float minValue, maxValue, defaultValue, step;
        std::vector<FaceOp> ops;
        FaceSliderDef() : minValue(-100.0f), maxValue(100.0f), defaultValue(0.0f), step(1.0f) {}
    };

    struct FaceLandmarkDef
    {
        std::string id, label, region;
        int vertex, mirror;
        float radiusCm;
        osg::Vec3 baseCm;
        FaceLandmarkDef() : vertex(-1), mirror(-1), radiusCm(3.0f) {}
    };

    struct FaceExpressionDef
    {
        std::string id;
        std::vector<float> weights; // 72 MHR expression coefficients
    };

    /** Load mhr_face_params.json (sliders/ops, face presets, expression names/presets). */
    bool loadFaceConfig(const std::string& file, std::string* error = NULL);
    /** Load mhr_face_landmarks.json (landmark vertex indices, mirrors, radii). */
    bool loadFaceLandmarks(const std::string& file, std::string* error = NULL);

    const std::vector<FaceSliderDef>& faceSliderDefs();
    const std::vector<FaceLandmarkDef>& faceLandmarks();
    const std::vector<std::string>& facePresetNames();
    const std::vector<FaceExpressionDef>& faceExpressionDefs();
    const std::vector<std::string>& faceExpressionNames();
    const FaceExpressionDef* findFaceExpression(const std::string& id);

    /** Face semantic slider values plus preset/blend metadata. */
    struct FaceParameters
    {
        std::vector<float> values;
        std::string preset;
        std::vector<std::pair<std::string, float> > blend;
        int selected;

        FaceParameters();

        int findSlider(const std::string& id) const;
        float get(const std::string& id) const;
        bool set(const std::string& id, float value);
        void setValue(int index, float value);
        void reset();
        bool applyPreset(const std::string& name);
        bool applyBlend(const std::vector<std::pair<std::string, float> >& slots);
        bool sameValues(const FaceParameters& other) const;
    };

    /** Persistent local face sculpt state: landmark drag targets, pins and
        precision point edits (all offsets are in base-space metres). */
    struct PrecisionEdit
    {
        osg::Vec3 centerCm, deltaM;
        float radiusCm;
        bool mirror;
        PrecisionEdit() : centerCm(0, 0, 0), deltaM(0, 0, 0), radiusCm(2.0f), mirror(true) {}
    };

    struct FaceSculptState
    {
        bool symmetry;
        std::vector<osg::Vec3> landmarkOffsetsM;
        std::vector<uint8_t> pinned;
        std::vector<PrecisionEdit> precisionEdits;
        float smoothing;

        FaceSculptState();
        void ensureSize();
        bool same(const FaceSculptState& other) const;
        int mirrorOf(int landmarkIndex) const;
        void addLandmarkOffset(int landmarkIndex, const osg::Vec3& deltaM, bool applySymmetry);
        void clearLandmark(int landmarkIndex);
        void clearAll();
    };

    /** Build texture/edge adjacency? Kept in FaceSculpt.cpp. */
}

#endif
