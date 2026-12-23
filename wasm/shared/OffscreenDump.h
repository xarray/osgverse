#ifndef MANA_WASM_SHARED_OFFSCREENDump_HPP
#define MANA_WASM_SHARED_OFFSCREENDump_HPP

#include <osg/GL>
#include <osg/Image>
#include <osgDB/WriteFile>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>

namespace wasm_demo
{
    /** Read the offscreen buffer with glReadPixels, print mean/luminance stats
        plus a coarse ASCII map, and write the image to the Emscripten MEMFS so it
        can be fetched with cdp_grab.mjs for headless verification. */
    inline void dumpFrame(const char* tag, const char* fileName, int width, int height,
                          const osg::Vec4& clearColor, bool printMap = true)
    {
        osg::ref_ptr<osg::Image> image = new osg::Image;
        image->allocateImage(width, height, 1, GL_RGBA, GL_UNSIGNED_BYTE);
        glPixelStorei(GL_PACK_ALIGNMENT, 1);
        glReadPixels(0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, image->data());
        const unsigned int error = glGetError();
        if (error != GL_NO_ERROR)
            std::printf("[%s] glReadPixels error 0x%x\n", tag, error);

        const unsigned char* data = image->data();
        const size_t pixelCount = size_t(width) * height;
        const int clearR = int(clearColor.r() * 255.0f + 0.5f);
        const int clearG = int(clearColor.g() * 255.0f + 0.5f);
        const int clearB = int(clearColor.b() * 255.0f + 0.5f);
        double sum[3] = { 0.0, 0.0, 0.0 };
        double minLum = 1.0e9, maxLum = -1.0e9;
        size_t nonClear = 0;
        for (size_t i = 0; i < pixelCount; ++i)
        {
            const unsigned char* p = data + i * 4;
            for (int c = 0; c < 3; ++c) sum[c] += p[c];
            const double lum = (0.2126 * p[0] + 0.7152 * p[1] + 0.0722 * p[2]) / 255.0;
            minLum = std::min(minLum, lum); maxLum = std::max(maxLum, lum);
            if (std::abs(int(p[0]) - clearR) > 8 || std::abs(int(p[1]) - clearG) > 8 ||
                std::abs(int(p[2]) - clearB) > 8)
                ++nonClear;
        }
        std::printf("[%s] readback: mean=(%.1f,%.1f,%.1f) minLum=%.3f maxLum=%.3f nonClear=%.1f%%\n",
                    tag, sum[0] / pixelCount, sum[1] / pixelCount, sum[2] / pixelCount,
                    minLum, maxLum, 100.0 * double(nonClear) / double(pixelCount));

        if (printMap)
        {
            static const char* kRamp = " .:-=+*#%@";
            const int cols = 64, rows = 24;
            std::printf("[%s] map:\n", tag);
            for (int row = rows - 1; row >= 0; --row)
            {
                std::string line;
                for (int col = 0; col < cols; ++col)
                {
                    const int x = std::min(width - 1, (col * width + width / 2) / cols);
                    const int y = std::min(height - 1, (row * height + height / 2) / rows);
                    const unsigned char* p = data + (size_t(y) * width + x) * 4;
                    const double lum = (0.2126 * p[0] + 0.7152 * p[1] + 0.0722 * p[2]) / 255.0;
                    const int level = std::max(0, std::min(9, int(lum * 9.999)));
                    line += kRamp[level];
                }
                std::printf("  |%s|\n", line.c_str());
            }
        }

        if (osgDB::writeImageFile(*image, fileName))
            std::printf("[%s] frame written to %s\n", tag, fileName);
        else
            std::printf("[%s] could not write %s\n", tag, fileName);
    }
}

#endif
