#include "USDLoader.h"
#include <osg/Array>
#include <osg/BlendFunc>
#include <osg/Geode>
#include <osg/Geometry>
#include <osg/Light>
#include <osg/LightSource>
#include <osg/Material>
#include <osg/Math>
#include <osg/Matrixd>
#include <osg/MatrixTransform>
#include <osg/Notify>
#include <osg/Point>
#include <osg/Texture2D>
#include <osgDB/FileUtils>
#include <osgDB/FileNameUtils>
#include <osgDB/ReadFile>
#include <osgDB/Registry>
#include <osgUtil/SmoothingVisitor>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <iostream>
#include <map>
#include <set>
#include <sstream>
#include <stdint.h>

#ifndef GL_RGBA8
#   define GL_RGBA8 0x8058
#endif

namespace osgVerse
{
    namespace
    {
        // ---------- Small utilities ----------
        static bool isIdentityMatrix(const osg::Matrixd& m)
        {
            const double* p = m.ptr();
            static const double identity[16] = {
                1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1
            };
            for (int i = 0; i < 16; ++i)
                if (std::fabs(p[i] - identity[i]) > 1e-12) return false;
            return true;
        }

        static std::string getOptionString(const osgDB::Options* options, const char* key)
        { return options ? options->getPluginStringData(key) : std::string(); }

        static std::string leafName(const char* path)
        {
            if (!path) return std::string();
            const char* slash = std::strrchr(path, '/');
            return std::string(slash ? slash + 1 : path);
        }

        static std::string readToken(NanousdPrim prim, const char* name, const char* def = "")
        {
            int ok = 0;
            const char* v = nanousd_attrib_token(prim, name, &ok);
            return (ok && v) ? std::string(v) : std::string(def);
        }

        static float readFloat(NanousdPrim prim, const char* name, float def, bool* authored = NULL)
        {
            int ok = 0;
            float v = nanousd_attribf(prim, name, &ok);
            if (ok) { if (authored) *authored = true; return v; }
            double d = nanousd_attribd(prim, name, &ok);
            if (ok) { if (authored) *authored = true; return (float)d; }
            if (authored) *authored = false;
            return def;
        }

        static double readDouble(NanousdPrim prim, const char* name, double def)
        {
            int ok = 0;
            double d = nanousd_attribd(prim, name, &ok);
            if (ok) return d;
            float f = nanousd_attribf(prim, name, &ok);
            if (ok) return (double)f;
            return def;
        }

        static bool readVec3(NanousdPrim prim, const char* name, osg::Vec3& out)
        {
            float v[3] = { 0.0f, 0.0f, 0.0f };
            if (nanousd_attribv3f(prim, name, v))
            { out.set(v[0], v[1], v[2]); return true; }
            double d[3] = { 0.0, 0.0, 0.0 };
            if (nanousd_attribv3d(prim, name, d))
            { out.set((float)d[0], (float)d[1], (float)d[2]); return true; }
            return false;
        }

        static std::vector<float> readFloats(NanousdPrim prim, const char* name,
                                             int expectedComponents = 0)
        {
            std::vector<float> result;
            int count = 0;
            const float* data = nanousd_arraydataf(prim, name, &count);
            if (data && count > 0)
            {
                result.assign(data, data + count);
                return result;
            }
            int len = nanousd_attribarraylen(prim, name);
            if (len <= 0) return result;
            int comps = expectedComponents > 0 ? expectedComponents : 4;
            std::vector<float> tmp((size_t)len * (size_t)comps);
            int got = nanousd_attribarrayf(prim, name, &tmp[0], (int)tmp.size());
            if (got > 0)
            {
                tmp.resize((size_t)got);
                result.swap(tmp);
            }
            return result;
        }

        static std::vector<int> readInts(NanousdPrim prim, const char* name)
        {
            std::vector<int> result;
            int count = 0;
            const int* data = nanousd_arraydatai(prim, name, &count);
            if (data && count > 0)
            {
                result.assign(data, data + count);
                return result;
            }
            int len = nanousd_attribarraylen(prim, name);
            if (len <= 0) return result;
            result.resize((size_t)len);
            int got = nanousd_attribarrayi(prim, name, &result[0], len);
            if (got > 0) result.resize((size_t)got);
            else result.clear();
            return result;
        }

        static std::string readInterpolation(NanousdPrim prim, const char* name)
        {
            const char* interp = nanousd_attrib_interpolation(prim, name);
            return interp ? std::string(interp) : std::string();
        }

        static void triangulateFaces(const std::vector<int>& fvi, const std::vector<int>& fvc,
                                     const std::vector<int>* remap, std::vector<unsigned int>& out)
        {
            if (remap)
            {
                size_t offset = 0;
                for (size_t fi = 0; fi < fvc.size(); ++fi)
                {
                    int n = fvc[fi];
                    if (n <= 0) continue;
                    if (offset + (size_t)n > remap->size()) break;
                    if (n >= 3)
                    {
                        unsigned int v0 = (unsigned int)(*remap)[offset];
                        for (int t = 0; t + 2 < n; ++t)
                        {
                            out.push_back(v0);
                            out.push_back((unsigned int)(*remap)[offset + t + 1]);
                            out.push_back((unsigned int)(*remap)[offset + t + 2]);
                        }
                    }
                    offset += (size_t)n;
                }
                return;
            }
            if (fvc.empty())
            {
                for (size_t i = 0; i + 2 < fvi.size(); i += 3)
                {
                    out.push_back((unsigned int)fvi[i]);
                    out.push_back((unsigned int)fvi[i + 1]);
                    out.push_back((unsigned int)fvi[i + 2]);
                }
                return;
            }
            size_t offset = 0;
            for (size_t fi = 0; fi < fvc.size(); ++fi)
            {
                int n = fvc[fi];
                if (n <= 0) continue;
                if (offset + (size_t)n > fvi.size()) break;
                if (n >= 3)
                {
                    unsigned int v0 = (unsigned int)fvi[offset];
                    for (int t = 0; t + 2 < n; ++t)
                    {
                        out.push_back(v0);
                        out.push_back((unsigned int)fvi[offset + t + 1]);
                        out.push_back((unsigned int)fvi[offset + t + 2]);
                    }
                }
                offset += (size_t)n;
            }
        }

        static osg::Vec4 readDisplayColor(NanousdPrim prim)
        {
            osg::Vec4 color(0.8f, 0.8f, 0.8f, 1.0f);
            osg::Vec3 v;
            if (readVec3(prim, "primvars:displayColor", v))
                color.set(v[0], v[1], v[2], 1.0f);
            else
            {
                std::vector<float> dc = readFloats(prim, "primvars:displayColor", 3);
                if (dc.size() >= 3) color.set(dc[0], dc[1], dc[2], 1.0f);
            }
            float op = 1.0f;
            int ok = 0;
            op = nanousd_attribf(prim, "primvars:displayOpacity", &ok);
            if (ok) color.a() = osg::clampBetween(op, 0.0f, 1.0f);
            else
            {
                std::vector<float> doVec = readFloats(prim, "primvars:displayOpacity", 1);
                if (!doVec.empty()) color.a() = osg::clampBetween(doVec[0], 0.0f, 1.0f);
            }
            return color;
        }

        static int parseAxis(const std::string& axis)
        {
            if (axis.empty()) return 2;
            char c = (char)std::tolower((unsigned char)axis[0]);
            if (c == 'x') return 0;
            if (c == 'y') return 1;
            return 2;
        }

        static osg::Texture::WrapMode toWrapMode(const std::string& token)
        {
            std::string s = token;
            std::transform(s.begin(), s.end(), s.begin(), (int(*)(int))std::tolower);
            if (s.find("clamp") != std::string::npos)
                return osg::Texture::CLAMP_TO_EDGE;
            if (s.find("mirror") != std::string::npos)
                return osg::Texture::MIRROR;
            return osg::Texture::REPEAT;
        }

        // ---------- Geometry creators ----------
        static osg::ref_ptr<osg::Geometry> makeTriGeometry(
            const std::vector<float>& positions, const std::vector<float>& normals,
            const std::vector<float>& texcoords, const std::vector<float>& colors,
            const std::vector<unsigned int>& indices)
        {
            size_t nverts = positions.size() / 3;
            if (nverts == 0 || indices.empty()) return NULL;

            osg::ref_ptr<osg::Geometry> geom = new osg::Geometry;
            osg::ref_ptr<osg::Vec3Array> va = new osg::Vec3Array(nverts);
            for (size_t i = 0; i < nverts; ++i)
                (*va)[i].set(positions[i * 3], positions[i * 3 + 1], positions[i * 3 + 2]);
            geom->setVertexArray(va.get());

            if (normals.size() == nverts * 3)
            {
                osg::ref_ptr<osg::Vec3Array> na = new osg::Vec3Array(nverts);
                for (size_t i = 0; i < nverts; ++i)
                    (*na)[i].set(normals[i * 3], normals[i * 3 + 1], normals[i * 3 + 2]);
                geom->setNormalArray(na.get(), osg::Array::BIND_PER_VERTEX);
            }
            if (texcoords.size() == nverts * 2)
            {
                osg::ref_ptr<osg::Vec2Array> ta = new osg::Vec2Array(nverts);
                for (size_t i = 0; i < nverts; ++i)
                    (*ta)[i].set(texcoords[i * 2], texcoords[i * 2 + 1]);
                geom->setTexCoordArray(0, ta.get(), osg::Array::BIND_PER_VERTEX);
            }
            if (colors.size() == nverts * 3)
            {
                osg::ref_ptr<osg::Vec4Array> ca = new osg::Vec4Array(nverts);
                for (size_t i = 0; i < nverts; ++i)
                    (*ca)[i].set(colors[i * 3], colors[i * 3 + 1], colors[i * 3 + 2], 1.0f);
                geom->setColorArray(ca.get(), osg::Array::BIND_PER_VERTEX);
            }

            osg::ref_ptr<osg::DrawElementsUInt> prim = new osg::DrawElementsUInt(GL_TRIANGLES);
            prim->reserve(indices.size());
            for (size_t i = 0; i < indices.size(); ++i) prim->push_back(indices[i]);
            geom->addPrimitiveSet(prim.get());
            if (!geom->getNormalArray()) osgUtil::SmoothingVisitor::smooth(*geom);
            return geom;
        }

        // Implicit shape tessellations mirror the reference nanousd-opengl-renderer.
        static void genSphere(float radius, int nlat, int nlon, std::vector<float>& pos,
                              std::vector<float>& nrm, std::vector<unsigned int>& idx)
        {
            const double PI = 3.14159265358979323846;
            int nv = nlat * nlon;
            pos.resize((size_t)nv * 3); nrm.resize((size_t)nv * 3);
            int v = 0;
            for (int la = 0; la < nlat; ++la)
            {
                double th = (double)la / (double)(nlat - 1) * PI;
                double sth = std::sin(th), cth = std::cos(th);
                for (int lo = 0; lo < nlon; ++lo)
                {
                    double ph = (double)lo / (double)nlon * 2.0 * PI;
                    float nx = (float)(sth * std::cos(ph)), ny = (float)cth;
                    float nz = (float)(sth * std::sin(ph));
                    pos[v * 3] = radius * nx; pos[v * 3 + 1] = radius * ny; pos[v * 3 + 2] = radius * nz;
                    nrm[v * 3] = nx; nrm[v * 3 + 1] = ny; nrm[v * 3 + 2] = nz;
                    ++v;
                }
            }
            idx.reserve((size_t)(nlat - 1) * nlon * 6);
            for (int la = 0; la < nlat - 1; ++la)
                for (int lo = 0; lo < nlon; ++lo)
                {
                    int lo1 = (lo + 1) % nlon;
                    unsigned int v00 = (unsigned int)(la * nlon + lo);
                    unsigned int v01 = (unsigned int)(la * nlon + lo1);
                    unsigned int v10 = (unsigned int)((la + 1) * nlon + lo);
                    unsigned int v11 = (unsigned int)((la + 1) * nlon + lo1);
                    idx.push_back(v00); idx.push_back(v10); idx.push_back(v11);
                    idx.push_back(v00); idx.push_back(v11); idx.push_back(v01);
                }
        }

        static void genCylinder(float radius, float height, int axis, int nsides,
                                std::vector<float>& pos, std::vector<float>& nrm,
                                std::vector<unsigned int>& idx)
        {
            const double PI = 3.14159265358979323846;
            int a0 = (axis + 1) % 3, a1 = (axis + 2) % 3, a2 = axis;
            int nSide = nsides * 2, nCap = (nsides + 1) * 2;
            int nv = nSide + nCap;
            pos.assign((size_t)nv * 3, 0.0f); nrm.assign((size_t)nv * 3, 0.0f);
            double halfH = height * 0.5;
            int v = 0;
            for (int s = 0; s < nsides; ++s)
            {
                double ph = (double)s / (double)nsides * 2.0 * PI;
                float c = (float)std::cos(ph), si = (float)std::sin(ph);
                for (int top = 0; top < 2; ++top)
                {
                    float p[3] = { 0, 0, 0 }, n[3] = { 0, 0, 0 };
                    n[a0] = c; n[a1] = si; p[a0] = radius * c; p[a1] = radius * si;
                    p[a2] = top ? (float)halfH : (float)-halfH;
                    for (int k = 0; k < 3; ++k) { pos[v * 3 + k] = p[k]; nrm[v * 3 + k] = n[k]; }
                    ++v;
                }
            }
            for (int top = 0; top < 2; ++top)
            {
                float n[3] = { 0, 0, 0 }, p[3] = { 0, 0, 0 };
                n[a2] = top ? 1.0f : -1.0f; p[a2] = top ? (float)halfH : (float)-halfH;
                for (int k = 0; k < 3; ++k) { pos[v * 3 + k] = p[k]; nrm[v * 3 + k] = n[k]; }
                ++v;
                for (int s = 0; s < nsides; ++s)
                {
                    double ph = (double)s / (double)nsides * 2.0 * PI;
                    float c = (float)std::cos(ph), si = (float)std::sin(ph);
                    float pp[3] = { 0, 0, 0 };
                    pp[a0] = radius * c; pp[a1] = radius * si;
                    pp[a2] = top ? (float)halfH : (float)-halfH;
                    for (int k = 0; k < 3; ++k) { pos[v * 3 + k] = pp[k]; nrm[v * 3 + k] = n[k]; }
                    ++v;
                }
            }
            for (int s = 0; s < nsides; ++s)
            {
                int s2 = ((s + 1) % nsides) * 2;
                unsigned int b0 = (unsigned int)(s * 2), t0 = (unsigned int)(s * 2 + 1);
                unsigned int b1 = (unsigned int)s2, t1 = (unsigned int)(s2 + 1);
                idx.push_back(b0); idx.push_back(t0); idx.push_back(t1);
                idx.push_back(b0); idx.push_back(t1); idx.push_back(b1);
            }
            int botCenter = nSide, topCenter = nSide + (nsides + 1);
            for (int s = 0; s < nsides; ++s)
            {
                int s1 = (s + 1) % nsides;
                idx.push_back((unsigned int)botCenter);
                idx.push_back((unsigned int)(botCenter + 1 + s1));
                idx.push_back((unsigned int)(botCenter + 1 + s));
                idx.push_back((unsigned int)topCenter);
                idx.push_back((unsigned int)(topCenter + 1 + s));
                idx.push_back((unsigned int)(topCenter + 1 + s1));
            }
        }

        static void genCapsule(float radius, float height, int axis, int nsides, int nrings,
                               std::vector<float>& pos, std::vector<float>& nrm,
                               std::vector<unsigned int>& idx)
        {
            const double PI = 3.14159265358979323846;
            if (radius <= 0.0f) return;
            if (height < 0.0f) height = 0.0f;
            double halfH = height * 0.5;
            int a0 = (axis + 1) % 3, a1 = (axis + 2) % 3, a2 = axis;
            int nlat = 2 * (nrings + 1);
            int nv = nlat * nsides;
            pos.assign((size_t)nv * 3, 0.0f); nrm.assign((size_t)nv * 3, 0.0f);
            for (int r = 0; r < nlat; ++r)
            {
                double alpha, a2off;
                if (r <= nrings)
                {
                    alpha = -PI * 0.5 + (PI * 0.5) * ((double)r / (double)nrings);
                    a2off = -halfH + radius * std::sin(alpha);
                }
                else
                {
                    alpha = (PI * 0.5) * ((double)(r - (nrings + 1)) / (double)nrings);
                    a2off = halfH + radius * std::sin(alpha);
                }
                double rr = radius * std::cos(alpha);
                double naxial = std::sin(alpha), nradial = std::cos(alpha);
                for (int s = 0; s < nsides; ++s)
                {
                    double ph = (double)s / (double)nsides * 2.0 * PI;
                    float c = (float)std::cos(ph), si = (float)std::sin(ph);
                    int vi = r * nsides + s;
                    float p[3] = { 0, 0, 0 }, n[3] = { 0, 0, 0 };
                    p[a0] = (float)(rr * c); p[a1] = (float)(rr * si); p[a2] = (float)a2off;
                    n[a0] = (float)(nradial * c); n[a1] = (float)(nradial * si); n[a2] = (float)naxial;
                    for (int k = 0; k < 3; ++k) { pos[vi * 3 + k] = p[k]; nrm[vi * 3 + k] = n[k]; }
                }
            }
            for (int r = 0; r < nlat - 1; ++r)
                for (int s = 0; s < nsides; ++s)
                {
                    int s1 = (s + 1) % nsides;
                    unsigned int a = (unsigned int)(r * nsides + s);
                    unsigned int b = (unsigned int)(r * nsides + s1);
                    unsigned int c = (unsigned int)((r + 1) * nsides + s);
                    unsigned int d = (unsigned int)((r + 1) * nsides + s1);
                    idx.push_back(a); idx.push_back(c); idx.push_back(d);
                    idx.push_back(a); idx.push_back(d); idx.push_back(b);
                }
        }

        static void genCube(float edge, std::vector<float>& pos, std::vector<float>& nrm,
                            std::vector<unsigned int>& idx)
        {
            float h = edge * 0.5f;
            static const int faceN[6] = { 0, 0, 1, 1, 2, 2 };
            static const float faceS[6] = { 1, -1, 1, -1, 1, -1 };
            static const float corners[4][2] = { { -1, -1 }, { 1, -1 }, { 1, 1 }, { -1, 1 } };
            int v = 0;
            for (int f = 0; f < 6; ++f)
            {
                int na = faceN[f]; float ns = faceS[f];
                int u = (na + 1) % 3, w = (na + 2) % 3;
                unsigned int base = (unsigned int)v;
                for (int c = 0; c < 4; ++c)
                {
                    float p[3] = { 0, 0, 0 }, n[3] = { 0, 0, 0 };
                    p[na] = ns * h; p[u] = corners[c][0] * h * ns; p[w] = corners[c][1] * h;
                    n[na] = ns;
                    for (int k = 0; k < 3; ++k)
                    { pos.push_back(p[k]); nrm.push_back(n[k]); }
                    ++v;
                }
                idx.push_back(base); idx.push_back(base + 1); idx.push_back(base + 2);
                idx.push_back(base); idx.push_back(base + 2); idx.push_back(base + 3);
            }
        }

        static void genCone(float radius, float height, int axis, int nsides,
                            std::vector<float>& pos, std::vector<float>& nrm,
                            std::vector<unsigned int>& idx)
        {
            const double PI = 3.14159265358979323846;
            if (radius <= 0.0f) return;
            double halfH = height * 0.5;
            int a0 = (axis + 1) % 3, a1 = (axis + 2) % 3, a2 = axis;
            double slant = std::sqrt((double)radius * radius + (double)height * height);
            double nAxial = slant > 0.0 ? radius / slant : 0.0;
            double nRadial = slant > 0.0 ? height / slant : 1.0;
            int v = 0;
            for (int s = 0; s < nsides; ++s)
            {
                double ph = (double)s / (double)nsides * 2.0 * PI;
                double phm = ((double)s + 0.5) / (double)nsides * 2.0 * PI;
                float c = (float)std::cos(ph), si = (float)std::sin(ph);
                float pb[3] = { 0, 0, 0 }, nb[3] = { 0, 0, 0 };
                pb[a0] = (float)(radius * c); pb[a1] = (float)(radius * si); pb[a2] = (float)-halfH;
                nb[a0] = (float)(nRadial * c); nb[a1] = (float)(nRadial * si); nb[a2] = (float)nAxial;
                for (int k = 0; k < 3; ++k) { pos.push_back(pb[k]); nrm.push_back(nb[k]); }
                ++v;
                float pa[3] = { 0, 0, 0 }, na[3] = { 0, 0, 0 };
                pa[a2] = (float)halfH;
                na[a0] = (float)(nRadial * std::cos(phm));
                na[a1] = (float)(nRadial * std::sin(phm)); na[a2] = (float)nAxial;
                for (int k = 0; k < 3; ++k) { pos.push_back(pa[k]); nrm.push_back(na[k]); }
                ++v;
            }
            int capCenter = v;
            float pc[3] = { 0, 0, 0 }, nc[3] = { 0, 0, 0 };
            pc[a2] = (float)-halfH; nc[a2] = -1.0f;
            for (int k = 0; k < 3; ++k) { pos.push_back(pc[k]); nrm.push_back(nc[k]); }
            ++v;
            for (int s = 0; s < nsides; ++s)
            {
                double ph = (double)s / (double)nsides * 2.0 * PI;
                float c = (float)std::cos(ph), si = (float)std::sin(ph);
                float p[3] = { 0, 0, 0 };
                p[a0] = radius * c; p[a1] = radius * si; p[a2] = (float)-halfH;
                for (int k = 0; k < 3; ++k) { pos.push_back(p[k]); nrm.push_back(nc[k]); }
            }
            for (int s = 0; s < nsides; ++s)
            {
                int s1 = (s + 1) % nsides;
                idx.push_back((unsigned int)(s * 2));
                idx.push_back((unsigned int)(s1 * 2));
                idx.push_back((unsigned int)(s * 2 + 1));
                idx.push_back((unsigned int)capCenter);
                idx.push_back((unsigned int)(capCenter + 1 + s));
                idx.push_back((unsigned int)(capCenter + 1 + s1));
            }
        }

        // ---------- Material parsing ----------
        struct TextureInput
        {
            bool found;
            int channel; // 0=r, 1=g, 2=b, 3=a, -1=rgb
            std::string file, wrapS, wrapT;
            TextureInput() : found(false), channel(0), wrapS("repeat"), wrapT("repeat") {}
        };

        static int parseOutputChannel(const std::string& prop)
        {
            size_t pos = prop.find(':');
            if (pos == std::string::npos) return 0;
            std::string out = prop.substr(pos + 1);
            if (out.empty()) return 0;
            if (out.size() == 1)
            {
                char c = (char)std::tolower((unsigned char)out[0]);
                if (c == 'r') return 0;
                if (c == 'g') return 1;
                if (c == 'b') return 2;
                if (c == 'a') return 3;
            }
            if (out == "rgb" || out == "xyz") return -1;
            return 0;
        }

        static TextureInput resolveTextureInput(USDLoader& loader, NanousdPrim shader,
                                                const char* inputName)
        {
            TextureInput result;
            if (!shader || nanousd_nconnections(shader, inputName) <= 0) return result;
            const char* conn = nanousd_connection(shader, inputName, 0);
            if (!conn || !conn[0]) return result;

            std::string path = conn, prop;
            size_t dot = path.rfind('.');
            if (dot != std::string::npos)
            {
                prop = path.substr(dot + 1);
                path = path.substr(0, dot);
            }
            result.channel = parseOutputChannel(prop);

            NanousdPrim tex = nanousd_primpath(loader.getStage(), path.c_str());
            if (!tex) return result;
            int ok = 0;
            const char* file = nanousd_attribasset(tex, "inputs:file", &ok);
            if (!ok || !file || !file[0])
            {
                ok = 0;
                file = nanousd_attribs(tex, "inputs:file", &ok);
            }
            if (ok && file && file[0])
            {
                result.file = file;
                result.found = true;
                result.wrapS = readToken(tex, "inputs:wrapS", "repeat");
                result.wrapT = readToken(tex, "inputs:wrapT", "repeat");
            }
            nanousd_freeprim(tex);
            return result;
        }

        static const char* pickUVName(NanousdPrim prim, int& componentsOut)
        {
            componentsOut = 2;
            static const char* names[] = {
                "primvars:st", "primvars:st0", "st", "primvars:UVMap", "primvars:uv"
            };
            for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); ++i)
            {
                if (nanousd_hasattrib(prim, names[i]) &&
                    nanousd_attribarraylen(prim, names[i]) > 0)
                    return names[i];
            }
            return NULL;
        }

        static void applyPrimState(USDLoader& loader, osg::Geometry& geom, NanousdPrim prim,
                                   const std::string& primName)
        {
            geom.setName(primName);
            osg::StateSet* ss = NULL;
            osg::StateSet* matSS = loader.findMaterialForPrim(prim);
            if (matSS)
            {
                osg::ref_ptr<osg::StateSet> clone =
                    static_cast<osg::StateSet*>(matSS->clone(osg::CopyOp::SHALLOW_COPY));
                if (clone.valid())
                {
                    geom.setStateSet(clone.get());
                    ss = clone.get();
                }
            }
            if (!ss)
            {
                bool hasColor = nanousd_attrib_authored(prim, "primvars:displayColor") != 0;
                bool hasOpacity = nanousd_attrib_authored(prim, "primvars:displayOpacity") != 0;
                if (hasColor || hasOpacity)
                {
                    osg::Vec4 color = loader.getDisplayColor(prim);
                    osg::ref_ptr<osg::Material> mtl = new osg::Material;
                    mtl->setDiffuse(osg::Material::FRONT_AND_BACK, color);
                    mtl->setAmbient(osg::Material::FRONT_AND_BACK, color);
                    mtl->setSpecular(osg::Material::FRONT_AND_BACK,
                                     osg::Vec4(0.04f, 0.04f, 0.04f, 1.0f));
                    mtl->setShininess(osg::Material::FRONT_AND_BACK, 32.0f);
                    ss = geom.getOrCreateStateSet();
                    ss->setAttributeAndModes(mtl.get(), osg::StateAttribute::ON);
                }
            }
            int doubleSided = 0;
            if (nanousd_attribb(prim, "doubleSided", &doubleSided) && doubleSided)
            {
                if (!ss) ss = geom.getOrCreateStateSet();
                ss->setMode(GL_CULL_FACE, osg::StateAttribute::OFF);
            }
        }

        static osg::StateSet* createMaterialStateSet(USDLoader& loader, const std::string& path)
        {
            NanousdStage stage = loader.getStage();
            NanousdPrim mat = nanousd_primpath(stage, path.c_str());
            if (!mat) return NULL;

            NanousdPrim shader = NULL;
            std::string shaderPath;
            // Prefer an explicit outputs:surface relationship or connection.
            static const char* outputs[] = { "outputs:surface", "outputs:mtlx:surface" };
            for (size_t i = 0; i < sizeof(outputs) / sizeof(outputs[0]) && !shaderPath.size(); ++i)
            {
                if (nanousd_nreltargets(mat, outputs[i]) > 0)
                {
                    const char* target = nanousd_reltarget(mat, outputs[i], 0);
                    if (target && target[0])
                    {
                        std::string s = target;
                        size_t dot = s.rfind('.');
                        if (dot != std::string::npos) s = s.substr(0, dot);
                        shaderPath = s;
                    }
                }
                if (shaderPath.empty() && nanousd_nconnections(mat, outputs[i]) > 0)
                {
                    const char* target = nanousd_connection(mat, outputs[i], 0);
                    if (target && target[0])
                    {
                        std::string s = target;
                        size_t dot = s.rfind('.');
                        if (dot != std::string::npos) s = s.substr(0, dot);
                        shaderPath = s;
                    }
                }
            }
            if (!shaderPath.empty()) shader = nanousd_primpath(stage, shaderPath.c_str());

            // Fallback: first Shader child (prefer UsdPreviewSurface).
            if (!shader)
            {
                int nch = nanousd_nchildren(mat);
                for (int c = 0; c < nch; ++c)
                {
                    NanousdPrim child = nanousd_child(mat, c);
                    if (!child) continue;
                    const char* tn = nanousd_typename(child);
                    if (nanousd_isa(child, "Shader") || (tn && std::strcmp(tn, "Shader") == 0))
                    {
                        std::string infoId = readToken(child, "info:id", "");
                        if (!shader || infoId == "UsdPreviewSurface")
                        {
                            if (shader) nanousd_freeprim(shader);
                            shader = child;
                        }
                        else nanousd_freeprim(child);
                    }
                    else nanousd_freeprim(child);
                }
            }

            osg::Vec3 baseColor(0.8f, 0.8f, 0.8f);
            float metallic = 0.0f, roughness = 0.5f, opacity = 1.0f, ior = 1.5f;
            osg::Vec3 emissive(0.0f, 0.0f, 0.0f);
            bool baseAuthored = false;

            if (shader)
            {
                bool authored = false;
                if (readVec3(shader, "inputs:diffuseColor", baseColor)) baseAuthored = true;
                metallic = readFloat(shader, "inputs:metallic", 0.0f, &authored);
                if (!authored) metallic = readFloat(shader, "inputs:metallic_constant", 0.0f);
                roughness = readFloat(shader, "inputs:roughness", 0.5f, &authored);
                if (!authored) roughness = readFloat(shader, "inputs:roughness_constant", 0.5f);
                opacity = readFloat(shader, "inputs:opacity", 1.0f, &authored);
                ior = readFloat(shader, "inputs:ior", 1.5f);
                if (!readVec3(shader, "inputs:emissiveColor", emissive))
                    readVec3(shader, "inputs:emissive_color", emissive);
            }

            osg::ref_ptr<osg::StateSet> ss = new osg::StateSet;
            ss->setName(leafName(path.c_str()));

            osg::ref_ptr<osg::Material> mtl = new osg::Material;
            osg::Vec4 diffuse(baseColor[0], baseColor[1], baseColor[2], osg::clampBetween(opacity, 0.0f, 1.0f));
            osg::Vec3 spec = baseColor * metallic + osg::Vec3(0.04f, 0.04f, 0.04f) * (1.0f - metallic);
            mtl->setDiffuse(osg::Material::FRONT_AND_BACK, diffuse);
            mtl->setAmbient(osg::Material::FRONT_AND_BACK, diffuse);
            mtl->setSpecular(osg::Material::FRONT_AND_BACK, osg::Vec4(spec[0], spec[1], spec[2], 1.0f));
            float shininess = (1.0f - osg::clampBetween(roughness, 0.0f, 1.0f));
            mtl->setShininess(osg::Material::FRONT_AND_BACK,
                              osg::clampBetween(shininess * shininess * 128.0f, 1.0f, 128.0f));
            mtl->setEmission(osg::Material::FRONT_AND_BACK,
                             osg::Vec4(emissive[0], emissive[1], emissive[2], 1.0f));
            if (opacity < 0.999f)
            {
                mtl->setTransparency(osg::Material::FRONT_AND_BACK, 1.0f - opacity);
                ss->setRenderingHint(osg::StateSet::TRANSPARENT_BIN);
                ss->setAttributeAndModes(new osg::BlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA),
                                         osg::StateAttribute::ON);
            }
            ss->setAttributeAndModes(mtl.get(), osg::StateAttribute::ON);

            if (shader)
            {
                TextureInput diffuseIn = resolveTextureInput(loader, shader, "inputs:diffuseColor");
                TextureInput normalIn = resolveTextureInput(loader, shader, "inputs:normal");
                TextureInput roughIn = resolveTextureInput(loader, shader, "inputs:roughness");
                TextureInput metalIn = resolveTextureInput(loader, shader, "inputs:metallic");
                TextureInput occIn = resolveTextureInput(loader, shader, "inputs:occlusion");
                TextureInput emissiveIn = resolveTextureInput(loader, shader, "inputs:emissiveColor");

                if (diffuseIn.found)
                {
                    osg::ref_ptr<osg::Texture2D> tex =
                        loader.loadTextureAsset(diffuseIn.file, diffuseIn.wrapS, diffuseIn.wrapT);
                    if (tex.valid()) ss->setTextureAttributeAndModes(0, tex.get());
                    if (!baseAuthored)
                    {
                        mtl->setDiffuse(osg::Material::FRONT_AND_BACK, osg::Vec4(1, 1, 1, diffuse.a()));
                        mtl->setAmbient(osg::Material::FRONT_AND_BACK, osg::Vec4(1, 1, 1, diffuse.a()));
                    }
                }
                if (normalIn.found)
                {
                    osg::ref_ptr<osg::Texture2D> tex =
                        loader.loadTextureAsset(normalIn.file, normalIn.wrapS, normalIn.wrapT);
                    if (tex.valid()) ss->setTextureAttributeAndModes(1, tex.get());
                }
                if (emissiveIn.found)
                {
                    osg::ref_ptr<osg::Texture2D> tex =
                        loader.loadTextureAsset(emissiveIn.file, emissiveIn.wrapS, emissiveIn.wrapT);
                    if (tex.valid()) ss->setTextureAttributeAndModes(5, tex.get());
                }
                if (roughIn.found || metalIn.found || occIn.found)
                {
                    struct LoadedChannel { osg::ref_ptr<osg::Texture2D> tex; int channel; };
                    LoadedChannel channels[3];
                    if (occIn.found)
                    {
                        channels[0].tex = loader.loadTextureAsset(occIn.file, occIn.wrapS, occIn.wrapT);
                        channels[0].channel = occIn.channel;
                    }
                    if (roughIn.found)
                    {
                        channels[1].tex = loader.loadTextureAsset(roughIn.file, roughIn.wrapS, roughIn.wrapT);
                        channels[1].channel = roughIn.channel;
                    }
                    if (metalIn.found)
                    {
                        channels[2].tex = loader.loadTextureAsset(metalIn.file, metalIn.wrapS, metalIn.wrapT);
                        channels[2].channel = metalIn.channel;
                    }
                    int w = 0, h = 0;
                    for (int c = 0; c < 3; ++c)
                    {
                        osg::Image* img = channels[c].tex.valid() ? channels[c].tex->getImage(0) : NULL;
                        if (img && img->valid()) { w = img->s(); h = img->t(); break; }
                    }
                    if (w > 0 && h > 0)
                    {
                        osg::ref_ptr<osg::Image> orm = new osg::Image;
                        orm->allocateImage(w, h, 1, GL_RGB, GL_UNSIGNED_BYTE);
                        orm->setInternalTextureFormat(GL_RGB8);
                        float defaults[3] = { 1.0f, osg::clampBetween(roughness, 0.0f, 1.0f),
                                              osg::clampBetween(metallic, 0.0f, 1.0f) };
                        unsigned char* dst = orm->data();
                        for (int y = 0; y < h; ++y)
                            for (int x = 0; x < w; ++x)
                            {
                                int idx = (x + y * w) * 3;
                                for (int c = 0; c < 3; ++c)
                                {
                                    osg::Image* srcImg = channels[c].tex.valid() ?
                                        channels[c].tex->getImage(0) : NULL;
                                    unsigned char value = (unsigned char)(
                                        osg::clampBetween(defaults[c], 0.0f, 1.0f) * 255.0f + 0.5f);
                                    if (srcImg && srcImg->valid() &&
                                        srcImg->getDataType() == GL_UNSIGNED_BYTE &&
                                        srcImg->s() == w && srcImg->t() == h)
                                    {
                                        int comps = osg::Image::computeNumComponents(
                                            srcImg->getPixelFormat());
                                        int ch = channels[c].channel;
                                        if (ch < 0 || ch >= comps)
                                            ch = osg::clampBetween(channels[c].channel < 0 ? 0 :
                                                channels[c].channel, 0, osg::maximum(comps - 1, 0));
                                        if (comps > 0) value = srcImg->data(x, y)[ch];
                                    }
                                    dst[idx + c] = value;
                                }
                            }
                        osg::ref_ptr<osg::Texture2D> ormTex = new osg::Texture2D;
                        ormTex->setImage(orm.get());
                        ormTex->setFilter(osg::Texture2D::MIN_FILTER,
                                          osg::Texture2D::LINEAR_MIPMAP_LINEAR);
                        ormTex->setFilter(osg::Texture2D::MAG_FILTER, osg::Texture2D::LINEAR);
                        ormTex->setWrap(osg::Texture2D::WRAP_S, osg::Texture2D::REPEAT);
                        ormTex->setWrap(osg::Texture2D::WRAP_T, osg::Texture2D::REPEAT);
                        ss->setTextureAttributeAndModes(3, ormTex.get());
                    }
                }
            }

            if (shader) nanousd_freeprim(shader);
            nanousd_freeprim(mat);
            return ss.release();
        }

        // ---------- Object builders ----------
        static USDObjectBuildResult buildMeshPrim(USDLoader& loader, NanousdPrim prim,
                                                  const std::string& typeName)
        {
            std::vector<float> positions = readFloats(prim, "points", 3);
            int nverts = (int)(positions.size() / 3);
            if (nverts <= 0) return USDObjectBuildResult();

            std::vector<int> fvi = readInts(prim, "faceVertexIndices");
            std::vector<int> fvc = readInts(prim, "faceVertexCounts");
            if (fvi.empty()) return USDObjectBuildResult();

            std::vector<float> normals = readFloats(prim, "normals", 3);
            const char* nrmAttr = "normals";
            if (normals.empty())
            {
                normals = readFloats(prim, "primvars:normals", 3);
                nrmAttr = "primvars:normals";
            }
            std::string nrmInterp = readInterpolation(prim, nrmAttr);
            int nrmCount = (int)(normals.size() / 3);
            bool nrmVertex = (nrmCount == nverts);
            bool nrmFaceVarying = (nrmCount == (int)fvi.size()) &&
                                  (nrmInterp == "faceVarying" || nrmCount != nverts);

            int uvComps = 2;
            const char* uvAttr = pickUVName(prim, uvComps);
            std::vector<float> uvPool;
            std::vector<int> uvIndices;
            std::string uvInterp;
            if (uvAttr)
            {
                uvPool = readFloats(prim, uvAttr, 2);
                uvInterp = readInterpolation(prim, uvAttr);
                std::string idxName = std::string(uvAttr) + ":indices";
                uvIndices = readInts(prim, idxName.c_str());
            }
            int uvCount = (int)(uvPool.size() / 2);
            bool uvVertex = (uvCount == nverts) && uvIndices.empty();
            bool uvFaceVarying = false;
            if (!uvPool.empty())
            {
                if (!uvIndices.empty() && (int)uvIndices.size() == (int)fvi.size())
                    uvFaceVarying = true;
                else if (uvInterp == "faceVarying" && uvCount == (int)fvi.size())
                    uvFaceVarying = true;
                else if (uvInterp.empty() && uvCount == (int)fvi.size() && uvCount != nverts)
                    uvFaceVarying = true;
            }

            std::vector<float> colors = readFloats(prim, "primvars:displayColor", 3);
            int colorCount = (int)(colors.size() / 3);
            bool colorVertex = (colorCount == nverts);
            bool colorFaceVarying = (colorCount == (int)fvi.size());

            std::vector<float> outPos, outNrm, outUv, outCol;
            std::vector<unsigned int> outIdx;

            if (nrmFaceVarying || uvFaceVarying)
            {
                // Expand per face-vertex, deduplicating shared tuples.
                typedef std::map<std::pair<int, std::string>, unsigned int> SplitMap;
                SplitMap splits;
                std::vector<int> remap(fvi.size(), 0);
                for (size_t j = 0; j < fvi.size(); ++j)
                {
                    int v = fvi[j];
                    if (v < 0 || v >= nverts) { remap[j] = 0; continue; }
                    float u0 = 0.0f, u1 = 0.0f;
                    if (uvFaceVarying)
                    {
                        if (!uvIndices.empty())
                        {
                            int ui = uvIndices[j];
                            if (ui >= 0 && ui < uvCount)
                            { u0 = uvPool[ui * 2]; u1 = uvPool[ui * 2 + 1]; }
                        }
                        else if (j < (size_t)uvCount)
                        { u0 = uvPool[j * 2]; u1 = uvPool[j * 2 + 1]; }
                    }
                    else if (uvVertex) { u0 = uvPool[v * 2]; u1 = uvPool[v * 2 + 1]; }

                    float n0 = 0.0f, n1 = 0.0f, n2 = 0.0f;
                    if (nrmFaceVarying)
                    { n0 = normals[j * 3]; n1 = normals[j * 3 + 1]; n2 = normals[j * 3 + 2]; }
                    else if (nrmVertex)
                    { n0 = normals[v * 3]; n1 = normals[v * 3 + 1]; n2 = normals[v * 3 + 2]; }

                    float c0 = 0.0f, c1 = 0.0f, c2 = 0.0f;
                    bool hasColor = colorVertex || colorFaceVarying;
                    if (colorFaceVarying)
                    { c0 = colors[j * 3]; c1 = colors[j * 3 + 1]; c2 = colors[j * 3 + 2]; }
                    else if (colorVertex)
                    { c0 = colors[v * 3]; c1 = colors[v * 3 + 1]; c2 = colors[v * 3 + 2]; }

                    std::string key((const char*)&u0, sizeof(float));
                    key.append((const char*)&u1, sizeof(float));
                    key.append((const char*)&n0, sizeof(float));
                    key.append((const char*)&n1, sizeof(float));
                    key.append((const char*)&n2, sizeof(float));
                    key.append((const char*)&c0, sizeof(float));
                    key.append((const char*)&c1, sizeof(float));
                    key.append((const char*)&c2, sizeof(float));
                    std::pair<int, std::string> mapKey(v, key);
                    SplitMap::iterator it = splits.find(mapKey);
                    unsigned int newIndex = 0;
                    if (it != splits.end()) newIndex = it->second;
                    else
                    {
                        newIndex = (unsigned int)(outPos.size() / 3);
                        splits[mapKey] = newIndex;
                        outPos.push_back(positions[v * 3]);
                        outPos.push_back(positions[v * 3 + 1]);
                        outPos.push_back(positions[v * 3 + 2]);
                        if (nrmFaceVarying || nrmVertex)
                        {
                            outNrm.push_back(n0); outNrm.push_back(n1); outNrm.push_back(n2);
                        }
                        if (uvFaceVarying || uvVertex)
                        {
                            outUv.push_back(u0); outUv.push_back(u1);
                        }
                        if (hasColor)
                        {
                            outCol.push_back(c0); outCol.push_back(c1); outCol.push_back(c2);
                        }
                    }
                    remap[j] = (int)newIndex;
                }
                triangulateFaces(fvi, fvc, &remap, outIdx);
            }
            else
            {
                outPos.swap(positions);
                if (nrmVertex) outNrm.swap(normals);
                if (uvVertex) outUv.swap(uvPool);
                if (colorVertex) outCol.swap(colors);
                triangulateFaces(fvi, fvc, NULL, outIdx);
            }

            if (outIdx.empty()) return USDObjectBuildResult();
            osg::ref_ptr<osg::Geometry> geom =
                makeTriGeometry(outPos, outNrm, outUv, outCol, outIdx);
            if (!geom.valid()) return USDObjectBuildResult();
            applyPrimState(loader, *geom, prim, nanousd_name(prim));

            osg::ref_ptr<osg::Geode> geode = new osg::Geode;
            geode->setName(nanousd_name(prim));
            geode->addDrawable(geom.get());
            return USDObjectBuildResult(geode.get());
        }

        static USDObjectBuildResult buildImplicitPrim(USDLoader& loader, NanousdPrim prim,
                                                      const std::string& typeName)
        {
            std::vector<float> pos, nrm;
            std::vector<unsigned int> idx;
            if (typeName == "Sphere")
                genSphere((float)readDouble(prim, "radius", 1.0), 24, 48, pos, nrm, idx);
            else if (typeName == "Cylinder")
            {
                int axis = parseAxis(readToken(prim, "axis", "Z"));
                genCylinder((float)readDouble(prim, "radius", 1.0),
                            (float)readDouble(prim, "height", 2.0), axis, 32, pos, nrm, idx);
            }
            else if (typeName == "Capsule")
            {
                int axis = parseAxis(readToken(prim, "axis", "Z"));
                genCapsule((float)readDouble(prim, "radius", 0.5),
                           (float)readDouble(prim, "height", 1.0), axis, 24, 8, pos, nrm, idx);
            }
            else if (typeName == "Cube")
                genCube((float)readDouble(prim, "size", 2.0), pos, nrm, idx);
            else if (typeName == "Cone")
            {
                int axis = parseAxis(readToken(prim, "axis", "Z"));
                genCone((float)readDouble(prim, "radius", 1.0),
                        (float)readDouble(prim, "height", 2.0), axis, 32, pos, nrm, idx);
            }
            if (pos.empty() || idx.empty()) return USDObjectBuildResult();

            osg::ref_ptr<osg::Geometry> geom =
                makeTriGeometry(pos, nrm, std::vector<float>(), std::vector<float>(), idx);
            if (!geom.valid()) return USDObjectBuildResult();
            applyPrimState(loader, *geom, prim, nanousd_name(prim));

            osg::ref_ptr<osg::Geode> geode = new osg::Geode;
            geode->setName(nanousd_name(prim));
            geode->addDrawable(geom.get());
            return USDObjectBuildResult(geode.get());
        }

        static USDObjectBuildResult buildPointsPrim(USDLoader& loader, NanousdPrim prim,
                                                    const std::string& typeName)
        {
            std::vector<float> positions = readFloats(prim, "points", 3);
            size_t nverts = positions.size() / 3;
            if (nverts == 0) return USDObjectBuildResult();
            osg::ref_ptr<osg::Vec3Array> va = new osg::Vec3Array(nverts);
            for (size_t i = 0; i < nverts; ++i)
                (*va)[i].set(positions[i * 3], positions[i * 3 + 1], positions[i * 3 + 2]);
            osg::ref_ptr<osg::Geometry> geom = new osg::Geometry;
            geom->setName(nanousd_name(prim));
            geom->setVertexArray(va.get());
            geom->addPrimitiveSet(new osg::DrawArrays(GL_POINTS, 0, (int)nverts));
            applyPrimState(loader, *geom, prim, nanousd_name(prim));
            osg::StateSet* ss = geom->getOrCreateStateSet();
            ss->setMode(GL_LIGHTING, osg::StateAttribute::OFF);
            ss->setAttributeAndModes(new osg::Point(2.0f), osg::StateAttribute::ON);

            osg::ref_ptr<osg::Geode> geode = new osg::Geode;
            geode->setName(nanousd_name(prim));
            geode->addDrawable(geom.get());
            return USDObjectBuildResult(geode.get());
        }

        static USDObjectBuildResult buildBasisCurvesPrim(USDLoader& loader, NanousdPrim prim,
                                                         const std::string& typeName)
        {
            std::vector<float> positions = readFloats(prim, "points", 3);
            size_t nverts = positions.size() / 3;
            if (nverts == 0) return USDObjectBuildResult();
            std::vector<int> counts = readInts(prim, "curveVertexCounts");
            if (counts.empty()) counts.push_back((int)nverts);

            osg::ref_ptr<osg::Vec3Array> va = new osg::Vec3Array(nverts);
            for (size_t i = 0; i < nverts; ++i)
                (*va)[i].set(positions[i * 3], positions[i * 3 + 1], positions[i * 3 + 2]);
            osg::ref_ptr<osg::Geometry> geom = new osg::Geometry;
            geom->setName(nanousd_name(prim));
            geom->setVertexArray(va.get());
            int offset = 0;
            for (size_t i = 0; i < counts.size(); ++i)
            {
                int n = counts[i];
                if (n <= 0) continue;
                if (offset + n > (int)nverts) break;
                if (n >= 2) geom->addPrimitiveSet(new osg::DrawArrays(GL_LINE_STRIP, offset, n));
                offset += n;
            }
            if (geom->getNumPrimitiveSets() == 0) return USDObjectBuildResult();
            applyPrimState(loader, *geom, prim, nanousd_name(prim));

            osg::ref_ptr<osg::Geode> geode = new osg::Geode;
            geode->setName(nanousd_name(prim));
            geode->addDrawable(geom.get());
            return USDObjectBuildResult(geode.get());
        }

        static USDObjectBuildResult buildLightPrim(USDLoader& loader, NanousdPrim prim,
                                                   const std::string& typeName)
        {
            osg::Vec3 color(1.0f, 1.0f, 1.0f);
            readVec3(prim, "inputs:color", color);
            float intensity = readFloat(prim, "inputs:intensity", 1.0f);
            bool distant = (typeName == "DistantLight");

            osg::Vec4 c(color[0] * intensity, color[1] * intensity,
                        color[2] * intensity, 1.0f);
            osg::ref_ptr<osg::Light> light = new osg::Light;
            light->setLightNum(0);
            light->setDiffuse(c);
            light->setSpecular(c);
            light->setAmbient(osg::Vec4(0.0f, 0.0f, 0.0f, 1.0f));
            if (distant)
            {
                // DistantLight emits along local -Z, which matches OSG directional light
                // with position (0, 0, 1, 0).
                light->setPosition(osg::Vec4(0.0f, 0.0f, 1.0f, 0.0f));
            }
            else
            {
                light->setPosition(osg::Vec4(0.0f, 0.0f, 0.0f, 1.0f));
                float radius = readFloat(prim, "inputs:radius", 0.5f);
                if (radius > 1e-4f)
                {
                    light->setLinearAttenuation(0.0f);
                    light->setQuadraticAttenuation(0.0f);
                    light->setConstantAttenuation(1.0f);
                }
            }
            osg::ref_ptr<osg::LightSource> source = new osg::LightSource;
            source->setName(nanousd_name(prim));
            source->setLight(light.get());
            return USDObjectBuildResult(source.get());
        }

        static USDObjectBuildResult buildSkipPrim(USDLoader& loader, NanousdPrim prim,
                                                  const std::string& typeName)
        { return USDObjectBuildResult(NULL, true); }

        static void registerAll(USDSchemaRegistry& registry)
        {
            registry.registerBuilder("Mesh", buildMeshPrim, 100);
            registry.registerBuilder("Sphere", buildImplicitPrim, 100);
            registry.registerBuilder("Cylinder", buildImplicitPrim, 100);
            registry.registerBuilder("Capsule", buildImplicitPrim, 100);
            registry.registerBuilder("Cube", buildImplicitPrim, 100);
            registry.registerBuilder("Cone", buildImplicitPrim, 100);
            registry.registerBuilder("Points", buildPointsPrim, 100);
            registry.registerBuilder("BasisCurves", buildBasisCurvesPrim, 100);
            registry.registerBuilder("DistantLight", buildLightPrim, 100);
            registry.registerBuilder("SphereLight", buildLightPrim, 100);
            registry.registerBuilder("RectLight", buildLightPrim, 100);
            registry.registerBuilder("DiskLight", buildLightPrim, 100);
            registry.registerBuilder("CylinderLight", buildLightPrim, 100);
            registry.registerBuilder("DomeLight", buildLightPrim, 100);
            registry.registerBuilder("Material", buildSkipPrim, 100);
            registry.registerBuilder("Shader", buildSkipPrim, 100);
            registry.registerBuilder("NodeGraph", buildSkipPrim, 100);
            registry.registerBuilder("GeomSubset", buildSkipPrim, 100);
        }
    }

    // ---------- USDSchemaRegistry ----------
    USDSchemaRegistry& USDSchemaRegistry::instance()
    {
        static USDSchemaRegistry s_instance;
        return s_instance;
    }

    USDSchemaRegistry::USDSchemaRegistry() : _nextOrder(0)
    { registerBuiltins(); }

    void USDSchemaRegistry::registerBuiltins()
    { registerAll(*this); }

    void USDSchemaRegistry::registerBuilder(const std::string& schemaName,
                                            const USDObjectBuilder& builder, int priority)
    {
        if (schemaName.empty() || !builder) return;
        for (size_t i = 0; i < _entries.size(); ++i)
        {
            if (_entries[i].name == schemaName)
            {
                _entries[i].builder = builder;
                _entries[i].priority = priority;
                return;
            }
        }
        BuilderEntry entry;
        entry.name = schemaName;
        entry.priority = priority;
        entry.order = _nextOrder++;
        entry.builder = builder;
        _entries.push_back(entry);
    }

    bool USDSchemaRegistry::registerSchemaJSON(const std::string& json)
    { return nanousd_register_schemas_json(json.c_str()) != 0; }

    bool USDSchemaRegistry::hasBuilder(const std::string& schemaName) const
    {
        for (size_t i = 0; i < _entries.size(); ++i)
            if (_entries[i].name == schemaName) return true;
        return false;
    }

    bool USDSchemaRegistry::findBuilder(NanousdPrim prim, const std::string& typeName,
                                        USDObjectBuilder& builder) const
    {
        for (size_t i = 0; i < _entries.size(); ++i)
            if (_entries[i].name == typeName)
            {
                builder = _entries[i].builder;
                return true;
            }

        // Schema-aware dispatch: highest priority first, then registration order.
        std::vector<const BuilderEntry*> ordered;
        ordered.reserve(_entries.size());
        for (size_t i = 0; i < _entries.size(); ++i) ordered.push_back(&_entries[i]);
        std::stable_sort(ordered.begin(), ordered.end(),
            [](const BuilderEntry* a, const BuilderEntry* b)
            { return a->priority > b->priority; });
        for (size_t i = 0; i < ordered.size(); ++i)
        {
            if (!prim) continue;
            const std::string& schema = ordered[i]->name;
            if (nanousd_isa(prim, schema.c_str()) || nanousd_hasapi(prim, schema.c_str()))
            {
                builder = ordered[i]->builder;
                return true;
            }
        }
        return false;
    }

    // ---------- USDLoader ----------
    USDLoader::USDLoader(const std::string& file, const osgDB::Options* options)
    : _stage(NULL), _file(file), _dir(osgDB::getFilePath(file)), _time(NAN),
      _upAxisOption(getOptionString(options, "UpAxis")), _applyMetersPerUnit(true)
    {
        std::string timeOpt = getOptionString(options, "Time");
        if (!timeOpt.empty()) _time = atof(timeOpt.c_str());
        std::string mpuOpt = getOptionString(options, "ApplyMetersPerUnit");
        if (!mpuOpt.empty() && (mpuOpt == "0" || mpuOpt == "false" || mpuOpt == "off"))
            _applyMetersPerUnit = false;
        _stage = nanousd_open(file.c_str());
        if (!_stage || !nanousd_isvalid(_stage))
        {
            const char* err = _stage ? nanousd_error(_stage) : "failed to open stage";
            OSG_WARN << "[ReaderWriterUSD] Failed to open '" << file << "': "
                     << (err ? err : "unknown error") << std::endl;
            if (_stage) { nanousd_close(_stage); _stage = NULL; }
        }
    }

    USDLoader::~USDLoader()
    {
        if (_stage) nanousd_close(_stage);
    }

    osg::Vec4 USDLoader::getDisplayColor(NanousdPrim prim) const
    { return readDisplayColor(prim); }

    osg::StateSet* USDLoader::findMaterialForPrim(NanousdPrim prim)
    {
        if (!prim) return NULL;
        NanousdPrim cur = prim;
        bool owned = false;
        while (cur)
        {
            const char* relName = "material:binding";
            int n = nanousd_nreltargets(cur, relName);
            if (n <= 0)
            {
                relName = "rel:material:binding";
                n = nanousd_nreltargets(cur, relName);
            }
            if (n > 0)
            {
                const char* target = nanousd_reltarget(cur, relName, 0);
                if (target && target[0])
                {
                    osg::StateSet* ss = getMaterialStateSet(target);
                    if (ss)
                    {
                        if (owned) nanousd_freeprim(cur);
                        return ss;
                    }
                }
            }
            NanousdPrim parent = nanousd_parent(cur);
            if (owned) nanousd_freeprim(cur);
            cur = parent;
            owned = (cur != NULL);
        }
        return NULL;
    }

    osg::StateSet* USDLoader::getMaterialStateSet(const std::string& materialPath)
    {
        std::map<std::string, osg::ref_ptr<osg::StateSet> >::iterator it =
            _materials.find(materialPath);
        if (it != _materials.end()) return it->second.get();
        osg::ref_ptr<osg::StateSet> ss = createMaterialStateSet(*this, materialPath);
        if (ss.valid())
        {
            _materials[materialPath] = ss;
            return ss.get();
        }
        return NULL;
    }

    // Decode an asset referenced by a USD stage; supports local files and USDZ package entries.
    static osg::ref_ptr<osg::Image> loadImageFromAsset(USDLoader& loader,
                                                       const std::string& assetPath)
    {
        if (assetPath.empty()) return NULL;
        NanousdStage stage = loader.getStage();
        char resolvedBuf[4096];
        resolvedBuf[0] = '\0';
        bool hasResolved = nanousd_stage_resolve_asset_path(stage, assetPath.c_str(),
                                                            resolvedBuf, sizeof(resolvedBuf)) != 0 &&
                           resolvedBuf[0] != '\0';
        std::string resolved = hasResolved ? std::string(resolvedBuf) : std::string();
        const std::string& dir = loader.getSceneDirectory();

        if (!resolved.empty() && resolved.find('[') == std::string::npos &&
            osgDB::fileExists(resolved))
            return osgDB::readRefImageFile(resolved, NULL);

        if (!resolved.empty() && resolved.find('[') != std::string::npos)
        {
            unsigned char* data = NULL;
            size_t size = 0;
            if (nanousd_read_asset_bytes(resolved.c_str(), &data, &size) && data && size > 0)
            {
                std::string ext = osgDB::getLowerCaseFileExtension(assetPath);
                osgDB::ReaderWriter* rw = osgDB::Registry::instance()
                    ->getReaderWriterForExtension(ext);
                if (rw)
                {
                    std::string bytes((const char*)data, size);
                    std::istringstream in(bytes, std::ios::in | std::ios::binary);
                    osgDB::ReaderWriter::ReadResult rr = rw->readImage(in, NULL);
                    if (rr.success())
                    {
                        nanousd_free_bytes(data);
                        return osg::ref_ptr<osg::Image>(rr.getImage());
                    }
                }
                nanousd_free_bytes(data);
            }
        }

        std::string candidate = osgDB::isAbsolutePath(assetPath) ? assetPath :
                                (dir.empty() ? assetPath : (dir + "/" + assetPath));
        if (osgDB::fileExists(candidate))
            return osgDB::readRefImageFile(candidate, NULL);
        std::string found = osgDB::findDataFile(assetPath);
        if (!found.empty())
            return osgDB::readRefImageFile(found, NULL);
        return osgDB::readRefImageFile(assetPath, NULL);
    }

    osg::ref_ptr<osg::Texture2D> USDLoader::loadTextureAsset(const std::string& assetPath,
                                                             const std::string& wrapS,
                                                             const std::string& wrapT)
    {
        osg::ref_ptr<osg::Image> image = loadImageFromAsset(*this, assetPath);
        if (!image.valid()) return NULL;
        osg::ref_ptr<osg::Texture2D> tex = new osg::Texture2D;
        tex->setImage(image.get());
        tex->setName(assetPath);
        tex->setFilter(osg::Texture2D::MIN_FILTER, osg::Texture2D::LINEAR_MIPMAP_LINEAR);
        tex->setFilter(osg::Texture2D::MAG_FILTER, osg::Texture2D::LINEAR);
        tex->setWrap(osg::Texture2D::WRAP_S, toWrapMode(wrapS));
        tex->setWrap(osg::Texture2D::WRAP_T, toWrapMode(wrapT));
        tex->setResizeNonPowerOfTwoHint(false);
        return tex;
    }

    osg::ref_ptr<osg::Node> USDLoader::load()
    {
        if (!_stage || !nanousd_isvalid(_stage)) return NULL;

        int ok = 0;
        const char* upAxisStr = nanousd_metadatas(_stage, "upAxis", &ok);
        std::string upAxis = (ok && upAxisStr) ? std::string(upAxisStr) : std::string("Y");
        double mpu = nanousd_metadatad(_stage, "metersPerUnit", &ok);
        if (!ok || mpu <= 0.0) mpu = 1.0;

        // Default: respect stage upAxis and convert Y-up USD to OSG Z-up. Option UpAxis
        // overrides it (0 = Y-up input, 1 = Z-up input). ApplyMetersPerUnit=0 disables scaling.
        bool convertYtoZ = (upAxis == "Y" || upAxis == "y");
        if (!_upAxisOption.empty())
            convertYtoZ = (_upAxisOption == "0" || _upAxisOption == "Y" || _upAxisOption == "y");
        bool applyMetersPerUnit = _applyMetersPerUnit;

        int nflat = nanousd_traverse_flat(_stage, NULL, 0);
        std::vector<NanousdFlatPrim> flat;
        if (nflat > 0)
        {
            flat.resize((size_t)nflat);
            int got = nanousd_traverse_flat(_stage, &flat[0], nflat);
            if (got > 0) flat.resize((size_t)got); else flat.clear();
        }

        std::vector<std::vector<int> > children(flat.size());
        std::vector<int> roots;
        for (size_t i = 0; i < flat.size(); ++i)
        {
            if (flat[i].flags & (NANOUSD_FLAT_PRIM_PROTOTYPE | NANOUSD_FLAT_PRIM_IN_PROTOTYPE))
                continue;
            int p = flat[i].parent_index;
            if (p >= 0 && (size_t)p < flat.size()) children[(size_t)p].push_back((int)i);
            else roots.push_back((int)i);
        }

        // Recursive builder using the flat record tree.
        std::function<osg::ref_ptr<osg::Node>(int)> buildRec;
        buildRec = [&](int index) -> osg::ref_ptr<osg::Node>
        {
            const NanousdFlatPrim& rec = flat[(size_t)index];
            NanousdPrim prim = nanousd_primpath(_stage, rec.path);
            std::string typeName = rec.type_name ? std::string(rec.type_name) : std::string();
            if (prim)
            {
                if (!nanousd_isactive(prim))
                { nanousd_freeprim(prim); return NULL; }
                int visOk = 0;
                const char* vis = nanousd_attrib_token(prim, "visibility", &visOk);
                if (visOk && vis && std::strcmp(vis, "invisible") == 0)
                { nanousd_freeprim(prim); return NULL; }
                if (typeName.empty())
                { const char* tn = nanousd_typename(prim); if (tn) typeName = tn; }
            }

            USDObjectBuildResult result;
            USDObjectBuilder builder;
            if (!typeName.empty() &&
                USDSchemaRegistry::instance().findBuilder(prim, typeName, builder) && builder)
                result = builder(*this, prim, typeName);

            osg::Matrixd local;
            bool hasTransform = false;
            if (prim)
            {
                double m[16];
                int resetStack = 0;
                if (nanousd_get_local_transform(prim, _time, m, &resetStack))
                {
                    osg::Matrixd lm; lm.set(m);
                    if (!isIdentityMatrix(lm)) { local = lm; hasTransform = true; }
                }
            }

            osg::ref_ptr<osg::Group> container;
            if (hasTransform)
            {
                osg::ref_ptr<osg::MatrixTransform> mt = new osg::MatrixTransform;
                mt->setMatrix(local); mt->setDataVariance(osg::Object::STATIC);
                container = mt;
            }
            else container = new osg::Group;
            container->setName(leafName(rec.path));

            if (result.node.valid()) container->addChild(result.node.get());
            if (!result.skipChildren)
            {
                for (size_t ci = 0; ci < children[(size_t)index].size(); ++ci)
                {
                    osg::ref_ptr<osg::Node> child = buildRec(children[(size_t)index][ci]);
                    if (child.valid()) container->addChild(child.get());
                }
            }
            if (prim) nanousd_freeprim(prim);
            if (container->getNumChildren() == 0) return NULL;
            return container.get();
        };

        osg::ref_ptr<osg::Group> sceneRoot = new osg::Group;
        sceneRoot->setName(osgDB::getSimpleFileName(_file));
        for (size_t i = 0; i < roots.size(); ++i)
        {
            osg::ref_ptr<osg::Node> n = buildRec(roots[i]);
            if (n.valid()) sceneRoot->addChild(n.get());
        }

        osg::Matrixd rootMatrix;
        bool hasRootMatrix = false;
        if (applyMetersPerUnit && std::fabs(mpu - 1.0) > 1e-12)
        {
            rootMatrix.set(osg::Matrixd::scale(mpu, mpu, mpu).ptr());
            hasRootMatrix = true;
        }
        if (convertYtoZ)
        {
            osg::Matrixd rot = osg::Matrixd::rotate(osg::Y_AXIS, osg::Z_AXIS);
            rootMatrix = hasRootMatrix ? (rootMatrix * rot) : rot;
            hasRootMatrix = true;
        }
        if (hasRootMatrix && !isIdentityMatrix(rootMatrix))
        {
            osg::ref_ptr<osg::MatrixTransform> rootTransform = new osg::MatrixTransform;
            rootTransform->setName("USD_RootAxis");
            rootTransform->setMatrix(rootMatrix);
            rootTransform->addChild(sceneRoot.get());
            return rootTransform.get();
        }
        return sceneRoot.get();
    }

    osg::ref_ptr<osg::Node> loadUSD(const std::string& file, const osgDB::Options* options)
    {
        osg::ref_ptr<USDLoader> loader = new USDLoader(file, options);
        return loader->load();
    }
}
