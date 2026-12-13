#include <readerwriter/Ctl1BuildingFilter.h>
#include <vector>

namespace osgVerse
{
    namespace
    {
        struct SkipCircle { float x, y, radius, maxHeight, maxArea; };
        std::vector<SkipCircle>& skipCircles()
        {
            static std::vector<SkipCircle> s_circles;
            return s_circles;
        }
    }

    void Ctl1BuildingFilter::addSkip(float x, float y, float radius, float maxHeight, float maxArea)
    {
        SkipCircle c; c.x = x; c.y = y; c.radius = radius;
        c.maxHeight = maxHeight; c.maxArea = maxArea;
        skipCircles().push_back(c);
    }

    void Ctl1BuildingFilter::clear()
    {
        skipCircles().clear();
    }

    bool Ctl1BuildingFilter::shouldSkip(float x, float y, float height, float area)
    {
        const std::vector<SkipCircle>& circles = skipCircles();
        for (size_t i = 0; i < circles.size(); ++i)
        {
            const SkipCircle& c = circles[i];
            if (height > c.maxHeight || area > c.maxArea) continue;
            float dx = x - c.x, dy = y - c.y;
            if (dx * dx + dy * dy <= c.radius * c.radius) return true;
        }
        return false;
    }
}
