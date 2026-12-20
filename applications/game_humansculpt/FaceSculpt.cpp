#include "FaceSculpt.h"
#include "MhrAsset.h"
#include <algorithm>
#include <cmath>
#include <limits>

namespace humansculpt
{
    namespace
    {
        inline float smoothStepLocal(float a, float b, float x)
        {
            float d = b - a;
            float t = (std::fabs(d) > 1e-12f) ? ((x - a) / d) : 0.0f;
            t = std::max(0.0f, std::min(1.0f, t));
            return t * t * (3.0f - 2.0f * t);
        }

        inline float falloffRegion(float d)
        {
            if (d >= 1.0f) return 0.0f;
            float t = 1.0f - d;
            return t * t * (3.0f - 2.0f * t);
        }

        bool solveLinearSystem(int n, std::vector<double>& A, std::vector<double>& B, int rhsCount)
        {
            for (int col = 0; col < n; ++col)
            {
                int pivot = col;
                double best = std::fabs(A[(size_t)col * n + col]);
                for (int r = col + 1; r < n; ++r)
                {
                    double v = std::fabs(A[(size_t)r * n + col]);
                    if (v > best) { best = v; pivot = r; }
                }
                if (best < 1e-12) return false;
                if (pivot != col)
                {
                    for (int c = 0; c < n; ++c)
                        std::swap(A[(size_t)col * n + c], A[(size_t)pivot * n + c]);
                    for (int c = 0; c < rhsCount; ++c)
                        std::swap(B[(size_t)col * rhsCount + c], B[(size_t)pivot * rhsCount + c]);
                }
                double diag = A[(size_t)col * n + col];
                for (int r = col + 1; r < n; ++r)
                {
                    double factor = A[(size_t)r * n + col] / diag;
                    if (factor == 0.0) continue;
                    for (int c = col; c < n; ++c)
                        A[(size_t)r * n + c] -= factor * A[(size_t)col * n + c];
                    for (int c = 0; c < rhsCount; ++c)
                        B[(size_t)r * rhsCount + c] -= factor * B[(size_t)col * rhsCount + c];
                }
            }
            for (int col = n - 1; col >= 0; --col)
            {
                double diag = A[(size_t)col * n + col];
                for (int c = 0; c < rhsCount; ++c)
                {
                    double sum = B[(size_t)col * rhsCount + c];
                    for (int k = col + 1; k < n; ++k)
                        sum -= A[(size_t)col * n + k] * B[(size_t)k * rhsCount + c];
                    B[(size_t)col * rhsCount + c] = sum / diag;
                }
            }
            return true;
        }
    }

    float FaceSculptEngine::compactKernel(float d)
    {
        if (d >= 1.0f) return 0.0f;
        if (d < 0.0f) d = 0.0f;
        float t = 1.0f - d;
        return t * t * t * t * (4.0f * d + 1.0f);
    }

    FaceSculptEngine::FaceSculptEngine(const MhrAsset& asset)
        : _asset(&asset), _baseReady(false), _opsReady(false),
          _landmarksReady(false), _adjReady(false) {}

    void FaceSculptEngine::ensureBaseData()
    {
        if (_baseReady) return;
        _baseReady = true;
        const MhrAsset& a = *_asset;
        const int vCount = a.vertexCount;
        _baseCm.resize((size_t)vCount);
        _headMask.assign((size_t)vCount, 0.0f);
        _headVerts.clear();
        for (int i = 0; i < vCount; ++i)
        {
            _baseCm[(size_t)i] = a.basePositions[(size_t)i] * 100.0f;
            float headWeight = 0.0f;
            for (int k = 0; k < 4; ++k)
            {
                int joint = (int)a.skinIndices[(size_t)i * 4 + k];
                if (joint >= 113)
                    headWeight += a.skinWeights[(size_t)i * 4 + k] / 65535.0f;
            }
            float m = smoothStepLocal(0.12f, 0.58f, headWeight);
            _headMask[(size_t)i] = m;
            if (m > 0.02f) _headVerts.push_back(i);
        }
        _triUnique.resize(a.indices.size());
        for (size_t i = 0; i < a.indices.size(); ++i)
            _triUnique[i] = a.baseIndices[a.indices[i]];
    }

    void FaceSculptEngine::ensureOps()
    {
        const std::vector<FaceSliderDef>& defs = faceSliderDefs();
        if (_opsReady && _sliderOps.size() == defs.size()) return;
        ensureBaseData();
        _opsReady = true;
        _sliderOps.clear(); _sliderOps.resize(defs.size());
        const float deg2rad = 3.14159265358979323846f / 180.0f;
        for (size_t si = 0; si < defs.size(); ++si)
        {
            for (size_t oi = 0; oi < defs[si].ops.size(); ++oi)
            {
                const FaceOp& op = defs[si].ops[oi];
                for (int side = 0; side < 2; ++side)
                {
                    if (side == 1 && (!op.mirror || std::fabs(op.centerCm.x()) < 1e-4f)) continue;
                    float sx = (side == 0) ? 1.0f : -1.0f;
                    CompiledOp c;
                    c.centerM = osg::Vec3(op.centerCm.x() * sx, op.centerCm.y(), op.centerCm.z()) * 0.01f;
                    c.translateM = osg::Vec3(op.translateMm.x() * sx, op.translateMm.y(), op.translateMm.z()) * 0.001f;
                    c.rotateRad = osg::Vec3(op.rotateDeg.x(), op.rotateDeg.y() * sx, op.rotateDeg.z() * sx) * deg2rad;
                    c.scaleFrac = op.scaleFrac;
                    c.hasScale = (std::fabs(c.scaleFrac.x()) + std::fabs(c.scaleFrac.y()) +
                                  std::fabs(c.scaleFrac.z())) > 1e-8f;
                    c.hasRot = (std::fabs(c.rotateRad.x()) + std::fabs(c.rotateRad.y()) +
                                std::fabs(c.rotateRad.z())) > 1e-8f;
                    osg::Vec3 radii(std::max(1e-4f, op.radiiCm.x()), std::max(1e-4f, op.radiiCm.y()),
                                    std::max(1e-4f, op.radiiCm.z()));
                    std::vector<int>& headVerts = _headVerts;
                    c.influence.reserve(256);
                    for (size_t hi = 0; hi < headVerts.size(); ++hi)
                    {
                        int v = headVerts[hi];
                        const osg::Vec3 base = _baseCm[(size_t)v];
                        float dx = (base.x() - op.centerCm.x() * sx) / radii.x();
                        float dy = (base.y() - op.centerCm.y()) / radii.y();
                        float dz = (base.z() - op.centerCm.z()) / radii.z();
                        float d = std::sqrt(dx * dx + dy * dy + dz * dz);
                        if (d >= 1.0f) continue;
                        float w = falloffRegion(d) * _headMask[(size_t)v];
                        if (w > 1e-4f) c.influence.push_back(std::make_pair(v, w));
                    }
                    _sliderOps[si].push_back(c);
                }
            }
        }
    }

    void FaceSculptEngine::ensureLandmarkData()
    {
        ensureBaseData();
        const std::vector<FaceLandmarkDef>& lms = faceLandmarks();
        if (_landmarksReady && _lmBaseM.size() == lms.size()) return;
        _landmarksReady = true;
        const int M = (int)lms.size();
        _lmBaseM.assign((size_t)M, osg::Vec3(0.0f, 0.0f, 0.0f));
        _lmRadiusM.assign((size_t)M, 0.03f);
        _lmMirror.assign((size_t)M, -1);
        for (int i = 0; i < M; ++i)
        {
            int vid = lms[(size_t)i].vertex;
            if (vid >= 0 && vid < _asset->vertexCount)
                _lmBaseM[(size_t)i] = _asset->basePositions[(size_t)vid];
            else _lmBaseM[(size_t)i] = lms[(size_t)i].baseCm * 0.01f;
            _lmRadiusM[(size_t)i] = std::max(0.005f, lms[(size_t)i].radiusCm * 0.01f);
            _lmMirror[(size_t)i] = lms[(size_t)i].mirror;
        }
        if (M == 0)
        {
            _sculptVerts.clear(); _basis.clear(); _landmarkKernel.clear();
            return;
        }
        _sculptVerts.clear();
        for (size_t hi = 0; hi < _headVerts.size(); ++hi)
        {
            int v = _headVerts[hi];
            const osg::Vec3 baseM = _asset->basePositions[(size_t)v];
            bool near = false;
            for (int m = 0; m < M; ++m)
            {
                float d = (baseM - _lmBaseM[(size_t)m]).length() / _lmRadiusM[(size_t)m];
                if (d < 1.0f) { near = true; break; }
            }
            if (near) _sculptVerts.push_back(v);
        }
        const size_t S = _sculptVerts.size();
        _basis.assign(S * (size_t)M, 0.0f);
        for (size_t si = 0; si < S; ++si)
        {
            int v = _sculptVerts[si];
            const osg::Vec3 baseM = _asset->basePositions[(size_t)v];
            for (int m = 0; m < M; ++m)
            {
                float d = (baseM - _lmBaseM[(size_t)m]).length() / _lmRadiusM[(size_t)m];
                _basis[si * (size_t)M + (size_t)m] = compactKernel(d);
            }
        }
        _landmarkKernel.assign((size_t)M * (size_t)M, 0.0f);
        for (int i = 0; i < M; ++i)
        {
            for (int m = 0; m < M; ++m)
            {
                float d = (_lmBaseM[(size_t)i] - _lmBaseM[(size_t)m]).length() / _lmRadiusM[(size_t)m];
                _landmarkKernel[(size_t)i * M + (size_t)m] = compactKernel(d);
            }
        }
    }

    void FaceSculptEngine::ensureAdjacency()
    {
        if (_adjReady) return;
        _adjReady = true;
        const size_t vCount = (size_t)_asset->vertexCount;
        _adj.assign(vCount, std::vector<int>());
        const size_t triCount = _triUnique.size() / 3;
        for (size_t t = 0; t < triCount; ++t)
        {
            int a = (int)_triUnique[t * 3 + 0];
            int b = (int)_triUnique[t * 3 + 1];
            int c = (int)_triUnique[t * 3 + 2];
            if (_headMask[(size_t)a] <= 0.02f || _headMask[(size_t)b] <= 0.02f ||
                _headMask[(size_t)c] <= 0.02f) continue;
            _adj[(size_t)a].push_back(b); _adj[(size_t)a].push_back(c);
            _adj[(size_t)b].push_back(a); _adj[(size_t)b].push_back(c);
            _adj[(size_t)c].push_back(a); _adj[(size_t)c].push_back(b);
        }
    }

    osg::Vec3 FaceSculptEngine::landmarkBaseM(int index) const
    {
        const std::vector<FaceLandmarkDef>& lms = faceLandmarks();
        if (index < 0 || index >= (int)lms.size()) return osg::Vec3(0.0f, 0.0f, 0.0f);
        if (index < (int)_lmBaseM.size()) return _lmBaseM[(size_t)index];
        return lms[(size_t)index].baseCm * 0.01f;
    }

    bool FaceSculptEngine::computeLandmarkSolution(const FaceSculptState& state,
                                                    std::vector<osg::Vec3>& coeffM) const
    {
        const int M = (int)faceLandmarks().size();
        coeffM.assign((size_t)M, osg::Vec3(0.0f, 0.0f, 0.0f));
        if (M == 0 || (int)_landmarkKernel.size() < M * M) return true;
        bool any = false;
        for (int i = 0; i < M; ++i)
        {
            if (i < (int)state.landmarkOffsetsM.size() && state.landmarkOffsetsM[(size_t)i].length2() > 0.0f)
            { any = true; break; }
        }
        if (!any) return true;

        std::vector<double> A((size_t)M * (size_t)M, 0.0);
        std::vector<double> B((size_t)M * 3, 0.0);
        std::vector<double> weights((size_t)M, 1.0);
        for (int i = 0; i < M; ++i)
            if (i < (int)state.pinned.size() && state.pinned[(size_t)i])
                weights[(size_t)i] = 20.0;
        const float lambda = 0.01f;
        for (int m = 0; m < M; ++m)
        {
            for (int n = 0; n < M; ++n)
            {
                double sum = 0.0;
                for (int i = 0; i < M; ++i)
                {
                    double kim = _landmarkKernel[(size_t)i * M + (size_t)m];
                    double kin = _landmarkKernel[(size_t)i * M + (size_t)n];
                    sum += kim * weights[(size_t)i] * kin;
                }
                if (m == n) sum += lambda;
                A[(size_t)m * M + (size_t)n] = sum;
            }
            for (int i = 0; i < M; ++i)
            {
                osg::Vec3 target = (i < (int)state.landmarkOffsetsM.size())
                                 ? state.landmarkOffsetsM[(size_t)i] : osg::Vec3();
                double kw = _landmarkKernel[(size_t)i * M + (size_t)m] * weights[(size_t)i];
                B[(size_t)m * 3 + 0] += kw * target.x();
                B[(size_t)m * 3 + 1] += kw * target.y();
                B[(size_t)m * 3 + 2] += kw * target.z();
            }
        }
        if (!solveLinearSystem(M, A, B, 3)) return false;
        for (int m = 0; m < M; ++m)
            coeffM[(size_t)m].set((float)B[(size_t)m * 3 + 0],
                                  (float)B[(size_t)m * 3 + 1],
                                  (float)B[(size_t)m * 3 + 2]);
        return true;
    }

    void FaceSculptEngine::applySemantic(const FaceParameters& params,
                                         std::vector<osg::Vec3>& positions)
    {
        ensureOps();
        const std::vector<FaceSliderDef>& defs = faceSliderDefs();
        const size_t count = std::min(defs.size(), params.values.size());
        for (size_t si = 0; si < count; ++si)
        {
            float value = params.values[si];
            if (std::fabs(value) < 1e-6f) continue;
            float u = value * 0.01f;
            const std::vector<CompiledOp>& ops = _sliderOps[si];
            for (size_t oi = 0; oi < ops.size(); ++oi)
            {
                const CompiledOp& op = ops[oi];
                for (size_t k = 0; k < op.influence.size(); ++k)
                {
                    int v = op.influence[k].first;
                    float w = op.influence[k].second;
                    osg::Vec3 p = positions[(size_t)v];
                    osg::Vec3 rel = p - op.centerM;
                    if (op.hasScale)
                    {
                        rel.x() *= (1.0f + op.scaleFrac.x() * u);
                        rel.y() *= (1.0f + op.scaleFrac.y() * u);
                        rel.z() *= (1.0f + op.scaleFrac.z() * u);
                    }
                    if (op.hasRot)
                    {
                        float ax = op.rotateRad.x() * u, ay = op.rotateRad.y() * u, az = op.rotateRad.z() * u;
                        if (std::fabs(ax) > 1e-8f)
                        {
                            float c = std::cos(ax), s = std::sin(ax);
                            float y1 = rel.y() * c - rel.z() * s, z1 = rel.y() * s + rel.z() * c;
                            rel.y() = y1; rel.z() = z1;
                        }
                        if (std::fabs(ay) > 1e-8f)
                        {
                            float c = std::cos(ay), s = std::sin(ay);
                            float x1 = rel.x() * c + rel.z() * s, z1 = -rel.x() * s + rel.z() * c;
                            rel.x() = x1; rel.z() = z1;
                        }
                        if (std::fabs(az) > 1e-8f)
                        {
                            float c = std::cos(az), s = std::sin(az);
                            float x1 = rel.x() * c - rel.y() * s, y1 = rel.x() * s + rel.y() * c;
                            rel.x() = x1; rel.y() = y1;
                        }
                    }
                    osg::Vec3 target = op.centerM + rel + op.translateM * u;
                    positions[(size_t)v] += (target - p) * w;
                }
            }
        }
    }

    void FaceSculptEngine::applySculpt(const FaceSculptState& state,
                                       std::vector<osg::Vec3>& positions)
    {
        ensureBaseData();
        ensureLandmarkData();
        const int M = (int)faceLandmarks().size();
        const int vCount = _asset->vertexCount;
        bool hasOffsets = false;
        if (M > 0)
        {
            for (int i = 0; i < M && i < (int)state.landmarkOffsetsM.size(); ++i)
                if (state.landmarkOffsetsM[(size_t)i].length2() > 1e-14f) { hasOffsets = true; break; }
        }
        if (!hasOffsets && state.precisionEdits.empty()) return;

        std::vector<osg::Vec3> delta((size_t)vCount, osg::Vec3(0.0f, 0.0f, 0.0f));
        bool anyDelta = false;
        if (hasOffsets && M > 0)
        {
            std::vector<osg::Vec3> coeff;
            if (computeLandmarkSolution(state, coeff))
            {
                const size_t S = _sculptVerts.size();
                for (size_t si = 0; si < S; ++si)
                {
                    osg::Vec3 d(0.0f, 0.0f, 0.0f);
                    const float* row = &_basis[si * (size_t)M];
                    for (int m = 0; m < M; ++m)
                    {
                        const osg::Vec3& c = coeff[(size_t)m];
                        float w = row[m];
                        d.x() += c.x() * w; d.y() += c.y() * w; d.z() += c.z() * w;
                    }
                    if (d.length2() > 1e-20f)
                    {
                        delta[(size_t)_sculptVerts[si]] += d;
                        anyDelta = true;
                    }
                }
            }
        }
        for (size_t ei = 0; ei < state.precisionEdits.size(); ++ei)
        {
            const PrecisionEdit& e = state.precisionEdits[ei];
            if (e.radiusCm <= 1e-4f || e.deltaM.length2() <= 1e-20f) continue;
            for (int side = 0; side < 2; ++side)
            {
                if (side == 1 && (!e.mirror || std::fabs(e.centerCm.x()) < 1e-4f)) continue;
                float sx = (side == 0) ? 1.0f : -1.0f;
                osg::Vec3 center(e.centerCm.x() * sx, e.centerCm.y(), e.centerCm.z());
                osg::Vec3 dvec(e.deltaM.x() * sx, e.deltaM.y(), e.deltaM.z());
                for (size_t hi = 0; hi < _headVerts.size(); ++hi)
                {
                    int v = _headVerts[hi];
                    float d = (_baseCm[(size_t)v] - center).length() / e.radiusCm;
                    if (d >= 1.0f) continue;
                    float w = compactKernel(d) * _headMask[(size_t)v];
                    if (w > 1e-5f)
                    {
                        delta[(size_t)v] += dvec * w;
                        anyDelta = true;
                    }
                }
            }
        }
        if (!anyDelta) return;

        if (state.smoothing > 1e-5f)
        {
            ensureAdjacency();
            int iterations = 1 + (int)(std::max(0.0f, std::min(1.0f, state.smoothing)) * 2.0f);
            float alpha = std::min(0.7f, state.smoothing * 0.5f);
            for (int it = 0; it < iterations; ++it)
            {
                std::vector<osg::Vec3> next = delta;
                for (size_t hi = 0; hi < _headVerts.size(); ++hi)
                {
                    int v = _headVerts[hi];
                    const std::vector<int>& nb = _adj[(size_t)v];
                    if (nb.empty()) continue;
                    osg::Vec3 avg(0.0f, 0.0f, 0.0f);
                    for (size_t k = 0; k < nb.size(); ++k) avg += delta[(size_t)nb[k]];
                    avg /= (float)nb.size();
                    next[(size_t)v] = delta[(size_t)v] * (1.0f - alpha) + avg * alpha;
                }
                delta.swap(next);
            }
        }
        for (size_t hi = 0; hi < _headVerts.size(); ++hi)
        {
            int v = _headVerts[hi];
            positions[(size_t)v] += delta[(size_t)v];
        }
    }
}
