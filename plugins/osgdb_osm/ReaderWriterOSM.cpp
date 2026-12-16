#include <osg/io_utils>
#include <osg/ValueObject>
#include <osg/Geometry>
#include <osgDB/FileNameUtils>
#include <osgDB/FileUtils>
#include <osgDB/Registry>
#include <osgUtil/Tessellator>

#include <pipeline/Drawer2D.h>
#include <readerwriter/FeatureDefinition.h>
#include <readerwriter/Utilities.h>
#include "mini_osm/osm_reader.h"

#include <cstdlib>

class ReaderWriterOSM : public osgDB::ReaderWriter
{
public:
    ReaderWriterOSM()
    {
        supportsExtension("verse_osm", "osgVerse pseudo-loader");
        supportsExtension("osm", "OpenStreetMap XML format");
        supportsExtension("pbf", "OpenStreetMap PBF format");
        supportsOption("IncludeFeatures", "Add FeatureCollection as UserData of the result Geometry/Image. Default: 0");
        supportsOption("ImageWidth", "Image resolution. Default: 512");
        supportsOption("ImageHeight", "Image resolution. Default: 512");
        supportsOption("FilterKey", "Filter objects by key");
        supportsOption("FilterValue", "Filter objects by value (used with FilterKey)");
        supportsOption("ECEF", "Convert output geometry to ECEF (EPSG:4978) from OSM WGS84 lat/lon coordinates. readNode only, ignored by readImage: default 0");
    }

    virtual const char* className() const
    {
        return "[osgVerse] OpenStreetMap data format reader";
    }

    virtual ReadResult readObject(const std::string& path, const Options* options) const
    {
        std::string ext;
        std::string fileName = getRealFileName(path, ext);
        if (fileName.empty()) return ReadResult::FILE_NOT_HANDLED;

        osg::ref_ptr<osgVerse::FeatureCollection> fc = parseOSMData(fileName, options);
        if (!fc) return ReadResult::FILE_NOT_HANDLED;
        return fc.get();
    }

    virtual ReadResult readNode(const std::string& path, const Options* options) const
    {
        std::string ext;
        std::string fileName = getRealFileName(path, ext);
        if (fileName.empty()) return ReadResult::FILE_NOT_HANDLED;

        osg::ref_ptr<osgVerse::FeatureCollection> fc = parseOSMData(fileName, options);
        if (!fc) return ReadResult::FILE_NOT_HANDLED;

        osg::ref_ptr<osg::Geode> geode = new osg::Geode;
        osg::ref_ptr<osg::Geometry> geom;
        for (size_t i = 0; i < fc->features.size(); ++i)
        {
            if (!geom)
            {
                geom = new osg::Geometry;
                geode->addDrawable(geom.get());
                geom->setUseDisplayList(false);
                geom->setUseVertexBufferObjects(true);
            }

            osgVerse::Feature* feature = fc->features[i];
            osgVerse::addFeatureToGeometry(*feature, geom.get(), true);
            if (geom->getNumPrimitiveSets() > 1024) geom = NULL;
        }

        if (osgVerse::isFeatureECEFOption(options))
        {
            std::string crs; fc->getUserValue("CRS", crs);
            osgVerse::convertNodeToECEF(*geode, crs);
        }

        if (options)
        {
            int toInc = atoi(options->getPluginStringData("IncludeFeatures").c_str());
            if (toInc > 0) geode->setUserData(fc.get());
        }
        return geode.get();
    }

    virtual ReadResult readImage(const std::string& path, const Options* options) const
    {
        std::string ext;
        std::string fileName = getRealFileName(path, ext);
        if (fileName.empty()) return ReadResult::FILE_NOT_HANDLED;

        osg::ref_ptr<osgVerse::FeatureCollection> fc = parseOSMData(fileName, options);
        if (!fc || !fc->bound.valid()) return ReadResult::FILE_NOT_HANDLED;

        std::string wStr = options ? options->getPluginStringData("ImageWidth") : "512";
        std::string hStr = options ? options->getPluginStringData("ImageHeight") : "512";
        int w = atoi(wStr.c_str()), h = atoi(hStr.c_str());
        if (w < 1) w = 512;
        if (h < 1) h = 512;

        osg::ref_ptr<osgVerse::Drawer2D> drawer = new osgVerse::Drawer2D;
        if (options)
        {
            int toInc = atoi(options->getPluginStringData("IncludeFeatures").c_str());
            if (toInc > 0) drawer->setUserData(fc.get());
        }
        drawer->allocateImage(w, h, 1, GL_RGBA, GL_UNSIGNED_BYTE);
        drawer->setPixelBufferObject(new osg::PixelBufferObject(drawer.get()));
        drawer->start(false);
        drawer->fillBackground(osg::Vec4(0.0f, 0.0f, 0.0f, 0.0f));

        const osg::BoundingBox& bb = fc->bound;
        osg::Vec2 off(-bb.xMin(), -bb.yMin());
        osg::Vec2 sc(static_cast<float>(w) / (bb.xMax() - bb.xMin()),
                     static_cast<float>(h) / (bb.yMax() - bb.yMin()));
        osgVerse::DrawerStyleData fillStyle(osg::Vec4(1.0f, 1.0f, 1.0f, 1.0f), true);
        for (size_t i = 0; i < fc->features.size(); ++i)
        {
            osgVerse::Feature* feature = fc->features[i];
            osgVerse::drawFeatureToImage(*feature, drawer.get(), off, sc, &fillStyle);
        }
        drawer->finish();
        return drawer.get();
    }

protected:
    struct Filter
    {
        std::string key;
        std::string value;

        bool passes(const osgVerse::MiniOSM::Span<const osgVerse::MiniOSM::Tag>& tags) const
        {
            if (key.empty()) return true;
            osgVerse::MiniOSM::StringRef found;
            for (size_t i = 0; i < tags.size; ++i)
            {
                if (tags[i].key == key.c_str())
                {
                    found = tags[i].value;
                    break;
                }
            }
            if (!found.data) return false;
            return value.empty() || found == value.c_str();
        }
    };

    static osgVerse::MiniOSM::StringRef findTag(
        const osgVerse::MiniOSM::Span<const osgVerse::MiniOSM::Tag>& tags, const char* key)
    {
        for (size_t i = 0; i < tags.size; ++i)
            if (tags[i].key == key) return tags[i].value;
        return osgVerse::MiniOSM::StringRef();
    }

    static std::string geometryType(const osgVerse::MiniOSM::Span<const osgVerse::MiniOSM::Tag>& tags)
    {
        osgVerse::MiniOSM::StringRef area = findTag(tags, "area");
        if (area.data && area == "yes") return "polygon";

        static const char* polygonTags[] = {
            "building", "landuse", "natural", "waterway", "amenity",
            "leisure", "tourism", "shop", "office", "craft",
            "historic", "military", "aeroway", "boundary", "place"
        };
        for (size_t i = 0; i < sizeof(polygonTags) / sizeof(polygonTags[0]); ++i)
            if (findTag(tags, polygonTags[i]).data) return "polygon";
        return "line";
    }

    static void storeTags(const osgVerse::MiniOSM::Span<const osgVerse::MiniOSM::Tag>& tags,
                          osgVerse::Feature* feature)
    {
        for (size_t i = 0; i < tags.size; ++i)
        {
            std::string key = std::string("tag_") + tags[i].key.str();
            feature->setUserValue(key, tags[i].value.str());
        }
    }

    class OSMDataHandler : public osgVerse::MiniOSM::Handler
    {
    public:
        OSMDataHandler(osgVerse::FeatureCollection* collection,
                       const osgVerse::MiniOSM::Reader& reader, const Filter& filter)
            : _collection(collection), _reader(reader), _filter(filter) {}

        virtual void way(const osgVerse::MiniOSM::Way& way)
        {
            if (!_filter.passes(way.tags)) return;

            osg::ref_ptr<osgVerse::Feature> feature = new osgVerse::Feature;
            if (geometryType(way.tags) == "polygon") feature->setType(GL_POLYGON);
            else feature->setType(GL_LINE_STRIP);

            osg::ref_ptr<osg::Vec3Array> points = new osg::Vec3Array;
            points->reserve(way.nodes.size);
            for (size_t i = 0; i < way.nodes.size; ++i)
            {
                osgVerse::MiniOSM::Location location;
                if (_reader.nodeLocation(way.nodes[i], location))
                    points->push_back(osg::Vec3(location.lat, location.lon, 0.0f));
            }

            if (!points->empty())
            {
                feature->addPoints(points.get());
                storeTags(way.tags, feature.get());
                feature->setUserValue("osm_id", static_cast<unsigned int>(way.id));
                _collection->push_back(feature.get());
            }
        }

        virtual void relation(const osgVerse::MiniOSM::Relation& relation)
        {
            // Relations are available from the parser, but geometry assembly
            // (multipolygons) is outside this reader's current scope.
            (void)relation;
        }

    private:
        osgVerse::FeatureCollection* _collection;
        const osgVerse::MiniOSM::Reader& _reader;
        Filter _filter;
    };

    osgVerse::FeatureCollection* parseOSMData(const std::string& fileName,
                                              const osgDB::ReaderWriter::Options* options) const
    {
        Filter filter;
        if (options)
        {
            filter.key = options->getPluginStringData("FilterKey");
            filter.value = options->getPluginStringData("FilterValue");
        }

        osg::ref_ptr<osgVerse::FeatureCollection> fc = new osgVerse::FeatureCollection;
        fc->setUserValue("CRS", std::string("WGS84LatLon"));
        osgVerse::MiniOSM::Reader reader;
        osgVerse::MiniOSM::Options readOptions;
        readOptions.readNodes = false;
        readOptions.readWays = true;
        readOptions.readRelations = false;
        readOptions.indexNodes = true;

        std::vector<unsigned char> rawData = osgVerse::loadFileData(fileName);
        if (rawData.empty())
        {
            OSG_WARN << "[ReaderWriterOSM] Failed to read file: " << fileName << std::endl;
            return NULL;
        }

        std::vector<unsigned char> data;
        if (!osgVerse::decompressData(rawData.data(), rawData.size(), data))
        {
            OSG_WARN << "[ReaderWriterOSM] Failed to decompress: " << fileName << std::endl;
            return NULL;
        }

        OSMDataHandler handler(fc.get(), reader, filter);
        std::string error;
        if (!reader.readBuffer(data.data(), data.size(), handler, readOptions, error))
        {
            OSG_WARN << "[ReaderWriterOSM] " << error << std::endl;
            return NULL;
        }

        const osgVerse::MiniOSM::Stats& stats = reader.stats();
        if (stats.seconds > 0.0 && stats.bytes > 0)
        {
            OSG_INFO << "[ReaderWriterOSM] " << stats.nodes << " nodes, " << stats.ways
                     << " ways in " << stats.seconds << " s ("
                     << (static_cast<double>(stats.bytes) / (1024.0 * 1024.0)) / stats.seconds
                     << " MB/s)" << std::endl;
        }
        return fc.release();
    }

    std::string getRealFileName(const std::string& path, std::string& ext) const
    {
        std::string fileName(path);
        ext = osgDB::getLowerCaseFileExtension(path);

        // Pseudo path examples: Beijing.osm.pbf.verse_osm, Beijing.osm.gz.verse_osm
        bool usePseudo = (ext == "verse_osm");
        if (usePseudo)
        {
            fileName = osgDB::getNameLessExtension(path);
            ext = osgDB::getLowerCaseFileExtension(fileName);
        }
        else if (!acceptsExtension(ext))
            return "";

        // Handle .osm.pbf, .osm.gz and .osm.xz compound extensions.
        std::string baseExt = osgDB::getLowerCaseFileExtension(osgDB::getNameLessExtension(fileName));
        if (ext == "pbf")
        {
            if (baseExt == "osm") ext = "osm.pbf";
        }
        else if (ext == "gz" || ext == "xz")
        {
            if (baseExt != "osm") return "";
            ext = "osm." + ext;
        }
        else if (ext != "osm")
            return "";
        return fileName;
    }
};

REGISTER_OSGPLUGIN(verse_osm, ReaderWriterOSM)
