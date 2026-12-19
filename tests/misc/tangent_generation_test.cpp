/* tangent_generation_test.cpp -- headless regression test for TangentSpaceVisitor.
   A large indexed mesh with many degenerate triangles used to make MikkTSpace's
   O(degenerate * good) epilogue look like an infinite loop; verify the linear-time
   fallback completes and produces valid per-vertex tangents. */
#include <osg/Geode>
#include <osg/Geometry>
#include <osg/PrimitiveSet>
#include <osg/Timer>
#include <cmath>
#include <iostream>
#include <vector>

#include <pipeline/Utilities.h>

static int g_failures = 0;
static void check(bool ok, const char* what)
{
    std::cout << (ok ? "[ OK ] " : "[FAIL] ") << what << "\n";
    if (!ok) ++g_failures;
}

static bool validTangents(const osg::Geometry& geom)
{
    const osg::Vec4Array* tangents =
        dynamic_cast<const osg::Vec4Array*>(geom.getVertexAttribArray(6));
    const osg::Vec3Array* normals = dynamic_cast<const osg::Vec3Array*>(geom.getNormalArray());
    if (!tangents || !normals || tangents->size() != normals->size()) return false;
    for (size_t i = 0; i < tangents->size(); ++i)
    {
        const osg::Vec4& t = (*tangents)[i];
        const osg::Vec3& n = (*normals)[i];
        const float len = std::sqrt(t.x() * t.x() + t.y() * t.y() + t.z() * t.z());
        if (!std::isfinite(len) || std::fabs(len - 1.0f) > 1e-3f) return false;
        if (std::fabs(t.x() * n.x() + t.y() * n.y() + t.z() * n.z()) > 1e-3f) return false;
        if (std::fabs(std::fabs(t.w()) - 1.0f) > 1e-5f) return false;
    }
    return true;
}

static osg::ref_ptr<osg::Geometry> makePathologicalIndexedMesh()
{
    const int grid = 128;                 // 129*129 vertices, 32768 good triangles
    const int goodTris = grid * grid * 2;
    const int badTris = 30000;            // degenerate position triangles
    const unsigned int badBase = (unsigned int)((grid + 1) * (grid + 1));

    osg::ref_ptr<osg::Vec3Array> positions = new osg::Vec3Array;
    osg::ref_ptr<osg::Vec3Array> normals = new osg::Vec3Array;
    osg::ref_ptr<osg::Vec2Array> texcoords = new osg::Vec2Array;
    for (int y = 0; y <= grid; ++y)
        for (int x = 0; x <= grid; ++x)
        {
            positions->push_back(osg::Vec3((float)x, (float)y, 0.0f));
            normals->push_back(osg::Vec3(0.0f, 0.0f, 1.0f));
            texcoords->push_back(osg::Vec2((float)x / grid, (float)y / grid));
        }
    // Bad vertices are referenced only by degenerate triangles and share one position.
    for (int i = 0; i < 3; ++i)
    {
        positions->push_back(osg::Vec3(0.0f, 0.0f, 0.0f));
        normals->push_back(osg::Vec3(0.0f, 0.0f, 1.0f));
        texcoords->push_back(osg::Vec2(0.0f, 0.0f));
    }

    osg::ref_ptr<osg::DrawElementsUInt> indices = new osg::DrawElementsUInt(GL_TRIANGLES);
    indices->reserve((goodTris + badTris) * 3);
    for (int y = 0; y < grid; ++y)
        for (int x = 0; x < grid; ++x)
        {
            unsigned int i0 = (unsigned int)(y * (grid + 1) + x);
            unsigned int i1 = i0 + 1;
            unsigned int i2 = i0 + (unsigned int)(grid + 1);
            unsigned int i3 = i2 + 1;
            indices->push_back(i0); indices->push_back(i1); indices->push_back(i2);
            indices->push_back(i1); indices->push_back(i3); indices->push_back(i2);
        }
    for (int i = 0; i < badTris; ++i)
    {
        // The three distinct indices share a position and are not used by any good triangle.
        indices->push_back(badBase); indices->push_back(badBase + 1); indices->push_back(badBase + 2);
    }

    osg::ref_ptr<osg::Geometry> geom = new osg::Geometry;
    geom->setVertexArray(positions.get());
    geom->setNormalArray(normals.get(), osg::Array::BIND_PER_VERTEX);
    geom->setTexCoordArray(0, texcoords.get());
    geom->addPrimitiveSet(indices.get());
    return geom;
}

static osg::ref_ptr<osg::Geometry> makeSmallIndexedMesh()
{
    osg::ref_ptr<osg::Geometry> geom = new osg::Geometry;
    osg::ref_ptr<osg::Vec3Array> positions = new osg::Vec3Array(4);
    (*positions)[0].set(0, 0, 0); (*positions)[1].set(1, 0, 0);
    (*positions)[2].set(1, 1, 0); (*positions)[3].set(0, 1, 0);
    osg::ref_ptr<osg::Vec3Array> normals = new osg::Vec3Array(4);
    normals->assign(4, osg::Vec3(0, 0, 1));
    osg::ref_ptr<osg::Vec2Array> texcoords = new osg::Vec2Array(4);
    (*texcoords)[0].set(0, 0); (*texcoords)[1].set(1, 0);
    (*texcoords)[2].set(1, 1); (*texcoords)[3].set(0, 1);
    geom->setVertexArray(positions.get());
    geom->setNormalArray(normals.get(), osg::Array::BIND_PER_VERTEX);
    geom->setTexCoordArray(0, texcoords.get());
    osg::ref_ptr<osg::DrawElementsUInt> indices = new osg::DrawElementsUInt(GL_TRIANGLES);
    indices->push_back(0); indices->push_back(1); indices->push_back(2);
    indices->push_back(0); indices->push_back(2); indices->push_back(3);
    geom->addPrimitiveSet(indices.get());
    return geom;
}

int main()
{
    {
        osg::ref_ptr<osg::Geometry> geom = makePathologicalIndexedMesh();
        osg::ref_ptr<osg::Geode> geode = new osg::Geode;
        geode->addDrawable(geom.get());
        osg::Timer_t start = osg::Timer::instance()->tick();
        osgVerse::TangentSpaceVisitor tsv; tsv.setNumThreads(1);
        geode->accept(tsv);
        tsv.flush();
        double seconds = osg::Timer::instance()->delta_s(start, osg::Timer::instance()->tick());
        check(seconds < 5.0, "degenerate-heavy indexed mesh finishes in linear time");
        check(geom->getVertexAttribArray(6) != NULL, "fallback creates tangent attribute 6");
        check(validTangents(*geom), "fallback tangents are finite, unit length, orthogonal and signed");
        std::cout << "  elapsed " << seconds << " s\n";
    }
    {
        osg::ref_ptr<osg::Geometry> geom = makeSmallIndexedMesh();
        osg::ref_ptr<osg::Geode> geode = new osg::Geode;
        geode->addDrawable(geom.get());
        osgVerse::TangentSpaceVisitor tsv; tsv.setNumThreads(1);
        geode->accept(tsv);
        tsv.flush();
        check(geom->getVertexAttribArray(6) != NULL, "normal indexed mesh still creates tangents");
        check(validTangents(*geom), "MikkTSpace tangents remain valid");
    }
    if (g_failures == 0) std::cout << "All tangent generation checks passed.\n";
    else std::cout << g_failures << " check(s) failed.\n";
    return g_failures == 0 ? 0 : 1;
}
