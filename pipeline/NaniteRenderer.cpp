#include "NaniteRenderer.h"
#include <osg/io_utils>
#include <osg/Notify>
#include <osg/PolygonMode>
#include <osg/StateSet>
#include <osg/Shader>
#include <osgDB/ReadFile>
#include <pipeline/ShaderLibrary.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace osgVerse
{
    static osg::Vec4 hsvToColor(float h, float s = 0.72f, float v = 0.98f)
    {
        h = h - std::floor(h);
        float i = std::floor(h * 6.0f), f = h * 6.0f - i;
        float p = v * (1.0f - s), q = v * (1.0f - s * f), t = v * (1.0f - s * (1.0f - f));
        switch (int(i) % 6)
        {
        case 0: return osg::Vec4(v, t, p, 1.0f);
        case 1: return osg::Vec4(q, v, p, 1.0f);
        case 2: return osg::Vec4(p, v, t, 1.0f);
        case 3: return osg::Vec4(p, q, v, 1.0f);
        case 4: return osg::Vec4(t, p, v, 1.0f);
        default: return osg::Vec4(v, p, q, 1.0f);
        }
    }

    osg::Vec4 naniteClusterColor(unsigned int id)
    {
        unsigned int h = id * 2654435761u;  // golden ratio hash for stable per-cluster colors
        return hsvToColor(float(h & 0xffffu) / 65535.0f);
    }

    osg::Vec4 naniteLevelColor(int depth)
    {
        return hsvToColor(0.618034f * float(depth) + 0.05f);
    }

    NaniteFallbackRenderer::NaniteFallbackRenderer(NaniteGeometry* geometry, const Options& options,
                                                   const std::string& shaderDir)
        : _dag(geometry), _options(options), _root(new osg::Group),
          _program(new osg::Program), _modelRadius(1.0f), _useInstancing(false), _valid(false)
    {
        if (!_dag.valid() || _dag->getClusters().empty())
        {
            OSG_WARN << "[Nanite] Fallback renderer needs a built NaniteGeometry" << std::endl;
            return;
        }

        int instanceCount = std::max(1, std::min(_options.instances, MAX_INSTANCES));
        _useInstancing = (instanceCount > 1);

        osg::Shader* vs = osgDB::readShaderFile(osg::Shader::VERTEX, shaderDir + "nanite/fallback.vert.glsl");
        osg::Shader* fs = osgDB::readShaderFile(osg::Shader::FRAGMENT, shaderDir + "nanite/fallback.frag.glsl");
        if (!vs || !fs)
        {
            OSG_WARN << "[Nanite] Failed to load fallback shaders under " << shaderDir << "nanite/" << std::endl;
            return;
        }
        _program->addShader(vs); _program->addShader(fs);
        ShaderLibrary::instance()->updateProgram(*_program, NULL, 0);

        // Build the fixed cut levels (level 0 is the finest / full detail).
        _levelErrors = _dag->makeFixedCutErrors(_options.levels);
        _levels.resize(_levelErrors.size());
        _levelTriangles.resize(_levelErrors.size(), 0);
        _levelClusters.resize(_levelErrors.size(), 0);

        osg::ref_ptr<osg::PolygonMode> poly = new osg::PolygonMode(
            osg::PolygonMode::FRONT_AND_BACK,
            _options.wireframe ? osg::PolygonMode::LINE : osg::PolygonMode::FILL);

        for (size_t k = 0; k < _levelErrors.size(); ++k)
        {
            std::vector<unsigned int> cut;
            _dag->collectCutByError(_levelErrors[k], cut);
            NaniteCutMesh mesh = _dag->buildCutMesh(cut);

            Level& level = _levels[k];
            level.error = _levelErrors[k];
            level.clusters = unsigned(cut.size());
            level.triangles = mesh.triangles;
            _levelTriangles[k] = mesh.triangles;
            _levelClusters[k] = unsigned(cut.size());

            size_t vertexCount = mesh.vertices.size();
            level.vertices = new osg::Vec3Array(vertexCount);
            level.normals = new osg::Vec3Array(vertexCount);
            level.uvs = new osg::Vec2Array(vertexCount);
            level.colors = new osg::Vec4Array(vertexCount);
            for (size_t i = 0; i < vertexCount; ++i)
            {
                const NaniteVertex& v = mesh.vertices[i];
                (*level.vertices)[i] = osg::Vec3(v.px, v.py, v.pz);
                (*level.normals)[i] = osg::Vec3(v.nx, v.ny, v.nz);
                (*level.uvs)[i] = osg::Vec2(v.tx, v.ty);
                if (_options.colorMode == COLOR_DEPTH)
                    (*level.colors)[i] = naniteLevelColor(mesh.levels[i]);
                else if (_options.colorMode == COLOR_WHITE)
                    (*level.colors)[i] = osg::Vec4(1.0f, 1.0f, 1.0f, 1.0f);
                else
                    (*level.colors)[i] = naniteClusterColor(mesh.clusterIds[i]);
            }

            level.primitive = new osg::DrawElementsUInt(GL_TRIANGLES);
            level.primitive->resize(mesh.indices.size());
            if (!mesh.indices.empty())
                std::memcpy(&(*level.primitive)[0], mesh.indices.data(),
                            sizeof(unsigned int) * mesh.indices.size());

            osg::Geometry* geom = new osg::Geometry;
            geom->setUseDisplayList(false);
            geom->setUseVertexBufferObjects(true);
            geom->setCullingActive(false);  // instanced copies may be outside the base bounds
            geom->setVertexArray(level.vertices.get());
            geom->setNormalArray(level.normals.get(), osg::Array::BIND_PER_VERTEX);
            geom->setTexCoordArray(0, level.uvs.get());
            geom->setColorArray(level.colors.get(), osg::Array::BIND_PER_VERTEX);
            geom->addPrimitiveSet(level.primitive.get());
            level.geometry = geom;

            level.geode = new osg::Geode;
            level.geode->addDrawable(geom);
            level.geode->setCullingActive(false);
            level.geode->setNodeMask(0);

            osg::StateSet* ss = level.geode->getOrCreateStateSet();
            ss->setAttributeAndModes(_program.get(), osg::StateAttribute::ON);
            ss->setAttributeAndModes(poly.get(), osg::StateAttribute::ON);
            ss->addUniform(new osg::Uniform("lightDir",
                osg::Vec3(_options.lightDir[0], _options.lightDir[1], _options.lightDir[2])));
            ss->addUniform(new osg::Uniform("shadeMix", _options.unlit ? 0.0f : 1.0f));
            ss->addUniform(new osg::Uniform("useInstancing", _useInstancing ? 1 : 0));

            osg::Uniform* matrices = ss->getOrCreateUniform(
                "instanceMatrices", osg::Uniform::FLOAT_MAT4, MAX_INSTANCES);
            for (int i = 0; i < MAX_INSTANCES; ++i)
                matrices->setElement(unsigned(i), osg::Matrix::identity());
            level.matrices = matrices;
            _root->addChild(level.geode.get());

            if (_options.verbose)
            {
                std::printf("[Nanite] fixed cut %zu: error=%.6g clusters=%u triangles=%u\n",
                            k, level.error, level.clusters, level.triangles);
            }
        }

        // Instances: one copy by default; with --instances N copies are laid out on an XZ grid.
        const osg::BoundingBoxd& bb = _dag->getBoundingBox();
        osg::Vec3d bbCenter = bb.center();
        _modelRadius = float(std::max(bb.radius(), 1e-4));
        int cols = int(std::ceil(std::sqrt(double(instanceCount))));
        int rows = (instanceCount + cols - 1) / cols;
        double spacing = std::max(std::max(bb.xMax() - bb.xMin(), bb.zMax() - bb.zMin()), 1.0) * 1.15;
        for (int i = 0; i < instanceCount; ++i)
        {
            int col = i % cols, row = i / cols;
            osg::Vec3d offset((col - (cols - 1) * 0.5) * spacing, 0.0,
                              (row - (rows - 1) * 0.5) * spacing);
            _instanceMatrices.push_back(osg::Matrix::translate(
                osg::Vec3(float(offset.x()), float(offset.y()), float(offset.z()))));
            _instanceCenters.push_back(osg::Vec3(float(bbCenter.x() + offset.x()),
                                                  float(bbCenter.y() + offset.y()),
                                                  float(bbCenter.z() + offset.z())));
        }
        _bounds = bb;
        if (instanceCount > 1)
        {
            _bounds.init();
            for (size_t i = 0; i < _instanceMatrices.size(); ++i)
            {
                osg::Vec3d offset = _instanceMatrices[i].getTrans();
                for (int c = 0; c < 8; ++c)
                {
                    osg::Vec3d corner = bb.corner(c) + offset;
                    _bounds.expandBy(corner);
                }
            }
        }
        _valid = true;
    }

    void NaniteFallbackRenderer::update(const osg::Vec3& eye, float projScale, float znear, int viewportHeight)
    {
        _stats = Stats();
        _stats.levelInstances.assign(_levels.size(), 0);
        if (!_valid || _levels.empty()) return;

        const int levelCount = int(_levels.size());
        std::vector<int> counts(levelCount, 0);
        const float invHalfProj = 1.0f / std::max(projScale * 0.5f, 1e-6f);
        const float height = float(std::max(viewportHeight, 1));

        for (size_t i = 0; i < _instanceMatrices.size(); ++i)
        {
            int selected = 0;
            if (_options.fixedLevel >= 0)
                selected = std::min(std::max(_options.fixedLevel, 0), levelCount - 1);
            else
            {
                float d = (_instanceCenters[i] - eye).length();
                float dist = std::max(d - _modelRadius, znear);
                float errorBudget = (_options.pixelError / height) * dist * invHalfProj;
                for (int k = 1; k < levelCount; ++k)
                {
                    if (_levelErrors[k] <= errorBudget * (1.0f + 1e-5f)) selected = k;
                    else break;
                }
            }

            int slot = counts[selected]++;
            if (slot < MAX_INSTANCES)
                _levels[selected].matrices->setElement(unsigned(slot), _instanceMatrices[i]);
            counts[selected] = std::min(counts[selected], MAX_INSTANCES);
        }

        int activeLevels = 0, singleLevel = -1;
        for (int k = 0; k < levelCount; ++k)
        {
            Level& level = _levels[k];
            level.instanceCount = counts[k];
            bool active = (counts[k] > 0);
            level.geode->setNodeMask(active ? 0xffffffffu : 0u);
            if (_useInstancing && active)
                level.primitive->setNumInstances(counts[k]);
            if (active)
            {
                activeLevels++;
                singleLevel = k;
                _stats.triangles += level.triangles * unsigned(counts[k]);
                _stats.clusters += level.clusters * unsigned(counts[k]);
                _stats.totalInstances += counts[k];
            }
            _stats.levelInstances[k] = counts[k];
        }
        _stats.activeLevels = activeLevels;
        _stats.level = (activeLevels == 1) ? singleLevel : -1;
        _lastEye = eye;
    }
}
