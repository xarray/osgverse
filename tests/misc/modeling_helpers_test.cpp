#include <osg/io_utils>
#include <cmath>
#include <iostream>
#include <string>
#include <vector>

#include <modeling/Math.h>

// Headless checks for the modeling helpers that had no test coverage (TODO P3.1 rows):
//   * MathExpression  - numeric expression evaluation with variables and error reporting
//   * PointCloudQuery - nearest / radius / polytope queries in both RTree and KdTree mode

static int g_failures = 0;
static void check(bool ok, const std::string& what)
{
    std::cout << (ok ? "[ OK ] " : "[FAIL] ") << what << "\n";
    if (!ok) ++g_failures;
}

static bool nearly(double a, double b, double eps = 1e-6)
{ return std::fabs(a - b) <= eps; }

static void testMathExpression()
{
    {
        osgVerse::MathExpression exp("2 + 3 * 4");
        bool ok = false; double v = exp.evaluate(&ok);
        check(ok && nearly(v, 14.0), "MathExpression: operator precedence (2 + 3 * 4 = 14)");
    }
    {
        osgVerse::MathExpression exp("sqrt(a * a + b * b)");
        exp.setVariable("a", 3.0); exp.setVariable("b", 4.0);
        bool ok = false; double v = exp.evaluate(&ok);
        check(ok && nearly(v, 5.0), "MathExpression: variables and sqrt (sqrt(3^2 + 4^2) = 5)");
    }
    {
        double a = 2.0, b = 0.5;
        osgVerse::MathExpression exp("a / b + 1");
        exp.setVariable("a", a); exp.setVariable("b", b);  // by reference: later changes are seen
        a = 4.0;
        bool ok = false; double v = exp.evaluate(&ok);
        check(ok && nearly(v, 9.0), "MathExpression: variable bound by reference picks up new values");
    }
    {
        osgVerse::MathExpression exp("sin(0) + cos(0)");
        bool ok = false; double v = exp.evaluate(&ok);
        check(ok && nearly(v, 1.0), "MathExpression: trigonometric functions");
    }
    {
        osgVerse::MathExpression exp("1 +");
        bool ok = true; exp.evaluate(&ok);
        check(!ok, "MathExpression: a malformed expression reports ok = false");
    }
}

struct PointData : public osg::Referenced
{
    PointData(int i) : id(i) {}
    int id;
};

static void testPointCloudQuery(osgVerse::PointCloudQuery::Mode mode, const std::string& label)
{
    osgVerse::PointCloudQuery query(mode);  // not osg::Referenced: keep it on the stack
    for (int i = 0; i < 3; ++i)
        query.addPoint(osg::Vec3((float)i * 10.0f, 0.0f, 0.0f), new PointData(i));
    if (mode == osgVerse::PointCloudQuery::KdTreeMode) query.buildIndex();

    std::vector<osgVerse::PointCloudQuery::PointData> result;
    float dist = query.findNearest(osg::Vec3(21.0f, 0.0f, 0.0f), result, 20.0f);
    bool found = !result.empty() && result.front().second.valid()
              && static_cast<PointData*>(result.front().second.get())->id == 2;
    check(found && nearly(dist, 1.0, 1e-3),
          label + ": findNearest returns the closest point (id 2, distance 1)");

    result.clear();
    int count = query.findInRadius(osg::Vec3(0.0f, 0.0f, 0.0f), 11.0f, result);
    check(count == 2 && result.size() == 2, label + ": findInRadius finds 2 of 3 points");

    result.clear();
    dist = query.findNearest(osg::Vec3(100.0f, 0.0f, 0.0f), result, 5.0f);
    check(result.empty(), label + ": findNearest respects maxDistance");
    (void)dist;

    if (mode == osgVerse::PointCloudQuery::RTreeMode)
    {
        osg::Polytope poly;
        poly.add(osg::Plane(osg::Vec3(1.0f, 0.0f, 0.0f), -15.0f));  // x >= 15
        result.clear();
        int inside = query.findInPolytope(poly, result);
        check(inside == 1, label + ": findInPolytope keeps only the point at x = 20");
    }
}

int main(int argc, char** argv)
{
    testMathExpression();
    testPointCloudQuery(osgVerse::PointCloudQuery::RTreeMode, "PointCloudQuery(RTree)");
    testPointCloudQuery(osgVerse::PointCloudQuery::KdTreeMode, "PointCloudQuery(KdTree)");

    std::cout << (g_failures == 0 ? "All modeling helper checks passed.\n"
                                  : std::to_string(g_failures) + " check(s) failed.\n");
    return (g_failures == 0) ? 0 : 1;
}
