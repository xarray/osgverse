#include <osg/io_utils>
#include <osg/Version>
#include <osg/Image>
#include <osg/ImageSequence>
#include <osg/ValueObject>
#include <osgDB/FileNameUtils>
#include <osgDB/FileUtils>
#include <osgDB/Registry>
#include <fstream>
#include <cstring>
#include <readerwriter/LoadTextureKTX.h>

class ReaderWriterKTX : public osgDB::ReaderWriter
{
public:
    ReaderWriterKTX()
    {
        supportsExtension("verse_ktx", "osgVerse pseudo-loader");
        supportsExtension("ktx", "KTX texture file");
        supportsExtension("ktx2", "KTX2 texture file");
        supportsOption("SavingCubeMap", "Save KTX cubemap data: default=0");
        supportsOption("UseBASISU", "Save with BASISU encoder: default=0");
        supportsOption("UseUASTC", "Save with UASTC (1), or ETC1S (0): default=0");
        supportsOption("ThreadCount", "Number of threads used for compression: default=1");
        supportsOption("CompressLevel", "Encoding speed vs. quality tradeoff [0-5]: default=1");
        supportsOption("QualityLevel", "Compression quality [1,255]: default=128");
    }

    virtual const char* className() const
    {
        return "[osgVerse] KTX texture reader";
    }

    virtual ReadResult readImage(const std::string& path, const Options* options) const
    {
        std::string ext; std::string fileName = getRealFileName(path, ext);
        if (fileName.empty()) return ReadResult::FILE_NOT_HANDLED;

        // External textures are referenced relative to the model being read; resolve them
        // through the database path list so the tile tree works from any working directory
        std::string realName = osgDB::findDataFile(fileName, options);
        if (realName.empty() && osgDB::getLowerCaseFileExtension(path) == "verse_ktx")
        {   // Some exported datasets keep the pseudo suffix in the actual file name
            realName = osgDB::findDataFile(path, options);
            if (realName.empty() && osgDB::fileExists(path)) realName = path;
        }
        if (realName.empty()) return ReadResult::FILE_NOT_FOUND;
        fileName = realName;

        if (osgVerse::isKtxPassThrough())
        {
            std::ifstream in(fileName.c_str(), std::ios::in | std::ios::binary);
            if (!in) return ReadResult::FILE_NOT_FOUND;
            std::vector<unsigned char> data((std::istreambuf_iterator<char>(in)),
                                            std::istreambuf_iterator<char>());
            return ReadResult(createPassThroughImage(data.empty() ? NULL : &data[0], data.size()));
        }

        std::vector<osg::ref_ptr<osg::Image>> images = osgVerse::loadKtx(fileName, options);
        if (images.size() > 1)
        {
            osg::ref_ptr<osg::ImageSequence> seq = new osg::ImageSequence;
            for (size_t i = 0; i < images.size(); ++i) seq->addImage(images[i]);
            return seq.get();
        }
        return images.empty() ? ReadResult::ERROR_IN_READING_FILE : ReadResult(images[0]);
    }

    virtual ReadResult readImage(std::istream& fin, const Options* options = NULL) const
    {
        if (osgVerse::isKtxPassThrough())
        {
            std::vector<unsigned char> data((std::istreambuf_iterator<char>(fin)),
                                            std::istreambuf_iterator<char>());
            return ReadResult(createPassThroughImage(data.empty() ? NULL : &data[0], data.size()));
        }

        std::vector<osg::ref_ptr<osg::Image>> images = osgVerse::loadKtx2(fin, options);
        if (images.size() > 1)
        {
            osg::ref_ptr<osg::ImageSequence> seq = new osg::ImageSequence;
            for (size_t i = 0; i < images.size(); ++i) seq->addImage(images[i]);
            return seq.get();
        }
        return images.empty() ? ReadResult::ERROR_IN_READING_FILE : ReadResult(images[0]);
    }

    virtual WriteResult writeImage(const osg::Image& image, const std::string& path,
                                   const Options* options) const
    {
        std::string ext; std::string fileName = getRealFileName(path, ext);
        if (fileName.empty()) return WriteResult::FILE_NOT_HANDLED;
        if (writeRawPayload(image, fileName)) return WriteResult::FILE_SAVED;

        osg::Image* imagePtr = const_cast<osg::Image*>(&image);
        osg::ImageSequence* seq = dynamic_cast<osg::ImageSequence*>(imagePtr);
        std::vector<osg::Image*> imageList;
        if (seq)
        {
            bool useCubemap = false;
            if (options)
            {
                std::string scm = options->getPluginStringData("SavingCubeMap");
                std::transform(scm.begin(), scm.end(), scm.begin(), tolower);
                useCubemap = (scm == "true" || atoi(scm.c_str()) > 0);
            }
#if OSG_VERSION_GREATER_THAN(3, 2, 0)
            for (size_t i = 0; i < seq->getNumImageData(); ++i)
#else
            for (size_t i = 0; i < seq->getNumImages(); ++i)
#endif
                imageList.push_back(seq->getImage(i));

            bool result = osgVerse::saveKtx(fileName, useCubemap, options, imageList);
            return result ? WriteResult::FILE_SAVED : WriteResult::ERROR_IN_WRITING_FILE;
        }
        else
            imageList.push_back(imagePtr);

        bool result = osgVerse::saveKtx(fileName, false, options, imageList);
        return result ? WriteResult::FILE_SAVED : WriteResult::ERROR_IN_WRITING_FILE;
    }

    virtual WriteResult writeImage(const osg::Image& image, std::ostream& fout,
                                   const Options* options) const
    {
        int rawSize = 0;
        if (getRawPayloadSize(image, rawSize))
        {
            // Image loaded with osgVerse::ReadKtx_PassThrough: the pixel data is the
            // original KTX2 payload, write it back byte for byte (no re-encoding)
            fout.write((const char*)image.data(), rawSize);
            return WriteResult::FILE_SAVED;
        }

        osg::Image* imagePtr = const_cast<osg::Image*>(&image);
        osg::ImageSequence* seq = dynamic_cast<osg::ImageSequence*>(imagePtr);
        std::vector<osg::Image*> imageList;
        if (seq)
        {
            bool useCubemap = false;
            if (options)
            {
                std::string scm = options->getPluginStringData("SavingCubeMap");
                std::transform(scm.begin(), scm.end(), scm.begin(), tolower);
                useCubemap = (scm == "true" || atoi(scm.c_str()) > 0);
            }
#if OSG_VERSION_GREATER_THAN(3, 2, 0)
            for (size_t i = 0; i < seq->getNumImageData(); ++i)
#else
            for (size_t i = 0; i < seq->getNumImages(); ++i)
#endif
                imageList.push_back(seq->getImage(i));

            bool result = osgVerse::saveKtx2(fout, useCubemap, options, imageList);
            return result ? WriteResult::FILE_SAVED : WriteResult::ERROR_IN_WRITING_FILE;
        }
        else
            imageList.push_back(imagePtr);

        bool result = osgVerse::saveKtx2(fout, false, options, imageList);
        return result ? WriteResult::FILE_SAVED : WriteResult::ERROR_IN_WRITING_FILE;
    }

protected:
    /* Wrap a raw KTX1/KTX2 blob in an opaque osg::Image. Used by the pass-through
       mode so that a re-saving/tiling pass can write the payload back unchanged. */
    static osg::Image* createPassThroughImage(const unsigned char* data, size_t size)
    {
        if (!data || size < 12) return NULL;
        unsigned int w = 1, h = 1;
        static const unsigned char ktx2Id[12] =
            { 0xAB, 'K', 'T', 'X', ' ', '2', '0', 0xBB, '\r', '\n', 0x1A, '\n' };
        if (size >= 80 && memcmp(data, ktx2Id, 12) == 0)
        {
            memcpy(&w, data + 20, sizeof(unsigned int));
            memcpy(&h, data + 24, sizeof(unsigned int));
            if (w == 0) w = 1;
            if (h == 0) h = 1;
        }

        unsigned char* copy = new unsigned char[size];
        memcpy(copy, data, size);
        osg::Image* image = new osg::Image;
        image->setImage((int)w, (int)h, 1, GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE, copy,
                        osg::Image::USE_NEW_DELETE, 1);
        image->setUserValue("RawKtx2Size", (int)size);
        return image;
    }

    /* True only while data() still holds a KTX2 payload. The RawKtx2Size user
       value is serialized with the image, so a decoded image read back from an
       osgb may still carry it; the magic check prevents writing pixels as KTX. */
    static bool getRawPayloadSize(const osg::Image& image, int& rawSize)
    {
        if (!image.getUserValue("RawKtx2Size", rawSize) || rawSize <= 12 || !image.data())
            return false;
        static const unsigned char ktx2Id[12] =
            { 0xAB, 'K', 'T', 'X', ' ', '2', '0', 0xBB, '\r', '\n', 0x1A, '\n' };
        return memcmp(image.data(), ktx2Id, 12) == 0;
    }

    bool writeRawPayload(const osg::Image& image, const std::string& fileName) const
    {
        int rawSize = 0;
        if (!getRawPayloadSize(image, rawSize)) return false;
        std::ofstream out(fileName.c_str(), std::ios::out | std::ios::binary);
        if (!out.good()) return false;
        out.write((const char*)image.data(), rawSize);
        return out.good();
    }

    std::string getRealFileName(const std::string& path, std::string& ext) const
    {
        std::string fileName(path); ext = osgDB::getLowerCaseFileExtension(path);
        if (!acceptsExtension(ext)) return "";

        bool usePseudo = (ext == "verse_ktx");
        if (usePseudo)
        {
            fileName = osgDB::getNameLessExtension(path);
            ext = osgDB::getFileExtension(fileName);
        }
        return fileName;
    }
};

// Now register with Registry to instantiate the above reader/writer.
REGISTER_OSGPLUGIN(verse_ktx, ReaderWriterKTX)
