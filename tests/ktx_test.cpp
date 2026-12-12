/* ktx_test.cpp -- headless checks for the KTX2 BasisU preconditions.
   The KTX library rejects unsupported inputs internally, but callers need a clear failure instead
   of an empty/uncompressed file that looks successfully compressed. */
#include <osg/Image>
#include <osgDB/Options>
#include <readerwriter/LoadTextureKTX.h>
#include <readerwriter/Utilities.h>
#include <pipeline/Utilities.h>
#include <iostream>
#include <sstream>
#include <vector>
#include "verse_test_utils.h"

static osg::ref_ptr<osg::Image> makeImage(int width, int height, GLint internalFormat,
                                          GLenum pixelFormat, GLenum dataType)
{
    osg::ref_ptr<osg::Image> image = new osg::Image;
    image->allocateImage(width, height, 1, pixelFormat, dataType);
    image->setInternalTextureFormat(internalFormat);

    // A simple non-uniform pattern makes accidental row/format corruption easier to spot.
    const int bytesPerPixel = (int)((image->getPixelSizeInBits() + 7) / 8);
    for (int y = 0; y < height; ++y)
    {
        unsigned char* row = image->data(0, y);
        for (int x = 0; x < width; ++x)
        {
            unsigned char* pixel = row + x * bytesPerPixel;
            for (int c = 0; c < bytesPerPixel; ++c)
                pixel[c] = (unsigned char)((x * 31 + y * 17 + c * 13) & 0xff);
        }
    }
    return image;
}

static osg::ref_ptr<osgDB::Options> basisOptions(bool enabled)
{
    osg::ref_ptr<osgDB::Options> options = new osgDB::Options;
    options->setPluginStringData("UseBASISU", enabled ? "1" : "0");
    options->setPluginStringData("UseUASTC", "0");
    options->setPluginStringData("ThreadCount", "1");
    options->setPluginStringData("CompressLevel", "1");
    options->setPluginStringData("QualityLevel", "64");
    return options;
}

int main(int argc, char** argv)
{
    osg::ArgumentParser arguments =
        osgVerse::globalInitialize(argc, argv, osgVerse::defaultInitParameters());
    verse_test::Context ctx("ktx");
    ctx.parse(arguments);

    // RGBA8 is a valid BasisU input; save/transcode must round-trip without GL.
    osg::ref_ptr<osg::Image> rgba8 =
        makeImage(8, 8, GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE);
    osg::ref_ptr<osgDB::Options> basis = basisOptions(true);
    std::stringstream encoded(std::ios::in | std::ios::out | std::ios::binary);
    std::vector<osg::Image*> oneImage(1, rgba8.get());
    bool saved = osgVerse::saveKtx2(encoded, false, basis.get(), oneImage);
    ctx.check(saved, "RGBA8 + BasisU saves successfully");
    ctx.check(!encoded.str().empty(), "RGBA8 + BasisU writes a KTX2 payload");

    if (saved)
    {
        std::stringstream decoded(encoded.str(), std::ios::in | std::ios::binary);
        std::vector<osg::ref_ptr<osg::Image>> images = osgVerse::loadKtx2(decoded, basis.get());
        ctx.check(images.size() == 1, "RGBA8 KTX2 loads one image");
        if (!images.empty())
        {
            ctx.checkEqual(images[0]->s(), 8, "RGBA8 KTX2 width");
            ctx.checkEqual(images[0]->t(), 8, "RGBA8 KTX2 height");
        }
    }

    // RGBA16 has 16-bit components: KTX2 can store it, but BasisU cannot encode it.
    // This distinguishes the new precondition check from an earlier writer failure.
    osg::ref_ptr<osg::Image> rgba16 =
        makeImage(8, 8, GL_RGBA16, GL_RGBA, GL_UNSIGNED_SHORT);
    std::stringstream rejected(std::ios::in | std::ios::out | std::ios::binary);
    std::vector<osg::Image*> oneHdr(1, rgba16.get());
    bool rejectedSaved = osgVerse::saveKtx2(rejected, false, basis.get(), oneHdr);
    ctx.check(!rejectedSaved, "RGBA16 + BasisU is rejected");
    ctx.check(rejected.str().empty(), "rejected RGBA16 writes no payload");

    // 8-bit SNORM is storable in KTX2 but is outside the BasisU encoder's format whitelist.
    osg::ref_ptr<osg::Image> rgba8snorm =
        makeImage(8, 8, GL_RGBA8_SNORM, GL_RGBA, GL_BYTE);
    std::stringstream rejectedSnorm(std::ios::in | std::ios::out | std::ios::binary);
    std::vector<osg::Image*> oneSnorm(1, rgba8snorm.get());
    bool snormSaved = osgVerse::saveKtx2(rejectedSnorm, false, basis.get(), oneSnorm);
    ctx.check(!snormSaved, "RGBA8_SNORM + BasisU is rejected");
    ctx.check(rejectedSnorm.str().empty(), "rejected RGBA8_SNORM writes no payload");

    // Without BasisU, the same 16-bit image must still use the ordinary writer.
    osg::ref_ptr<osgDB::Options> plain = basisOptions(false);
    std::stringstream uncompressed(std::ios::in | std::ios::out | std::ios::binary);
    bool plainSaved = osgVerse::saveKtx2(uncompressed, false, plain.get(), oneHdr);
    ctx.check(plainSaved, "RGBA16 writes as uncompressed KTX2 when BasisU is off");
    ctx.check(!uncompressed.str().empty(), "uncompressed RGBA16 writes a payload");

    std::cout << (ctx.failures() == 0 ? "All KTX checks passed.\n"
                                      : "Some KTX checks failed.\n");
    return ctx.finish();
}
