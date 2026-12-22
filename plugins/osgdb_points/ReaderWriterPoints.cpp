// ---------------------------------------------------------------------------
// Point-cloud sample data for manual testing
//
// Downloaded copies and per-file pass/fail results:
//   work/point_files/manifest.json
// Open a sample through the pseudo extension, for example:
//   osgconv sample.e57.verse_points sample.osgt
//
// E57 (MIT):
//   http://www.libe57.org/data.html
//   https://github.com/openE57/test-dataset/releases/tag/1.0.0
//   bunnyFloat.e57, bunnyInt19.e57, pumpACartesian.e57, pumpASpherical.e57,
//   pumpARowColumnIndex*.e57, pumpAGroupByLine*.e57,
//   pumpAVisualReferenceImage.e57, bunnyData.pts
// PDAL test data (E57/LAS/LAZ/PLY/PTS):
//   https://github.com/PDAL/PDAL/tree/master/test/data
// libLAS test data (LAS/LAZ):
//   https://github.com/libLAS/libLAS/tree/master/test/data
// PCL test data (PCD/PLY):
//   https://github.com/PointCloudLibrary/pcl/tree/master/test
// deck.gl LAZ:
//   https://raw.githubusercontent.com/visgl/deck.gl-data/master/examples/point-cloud-laz/indoor.0.1.laz
// XYZ (unknown license, local testing only):
//   https://imagetostl.com/assets/videogame-monster-xyz/_/original/0/videogame-monster
// CloudCompare BIN V2 archive:
//   https://www.cloudcompare.org/samples/CloudCompareGardenData.7z
// ReCap RCS/RCP (Autodesk Exercise 1):
//   https://autodesk-connected-learning.s3.us-east-2.amazonaws.com/Dataset+Managing+Point+Cloud+Data+in+Recap+-+Exercise+1.zip
// FARO FLS (Autodesk Exercise 2):
//   https://autodesk-connected-learning.s3.us-east-2.amazonaws.com/Dataset+Managing+Point+Cloud+Data+in+Recap+-+Exercise+2.zip
// Leica LGSX samples:
//   https://rcsdk.leica-geosystems.com/sample-data/latest
//   https://downloads.hexagon.com/public/Leica/Sample%20Data/Iglesia%20San%20Sebastial%20de%20los%20Reyes%20BLK360%20G2.lgsx
// Cyclone 3DR sample archive (contains CloneLGSx.lgsx and site.e57):
//   https://cyclone3dr.blob.core.windows.net/download/Cyclone3DRSampleData/BasicTutorials.zip
// EdgeWise C3DB/C3PTX (Moran ducting):
//   https://www.dropbox.com/s/1n9zddg4jghegay/Moran_Ducting.zip?dl=1
// EdgeWise FLS scans (large):
//   https://www.dropbox.com/s/qwet0ixzevxkba1/IndustrialPlant_Scans.zip?dl=1
//   https://www.dropbox.com/s/muijhgr7y09tdou/SteelStructure_Scans.zip?dl=1
//
// Verified E57 coverage:
// - bunnyFloat/bunnyInt19, pumpACartesian, pumpASpherical, RowColumnIndex,
//   3ReturnIndex, GroupByLine and Extensions samples all read;
// - pumpAVisualReferenceImage produces points plus one JPEG panorama.
// Known sample limitations:
// - Pipe_004.fls uses the newer FARO .hls layout without Params;
// - CloneLGSx.lgsx uses a newer LGSX point-block layout;
// - CloudCompareGarden BIN uses BIN dataVersion 22 (reader expects >= 34).
// No public PTG/SBF/SRF/SMF sample was found; synthetic fixtures are in
// work/verify_points_batch2.py.
// ---------------------------------------------------------------------------

#include <osg/Geode>
#include <osg/Geometry>
#include <osg/Group>
#include <osg/Image>
#include <osg/MatrixTransform>
#include <osg/NodeVisitor>
#include <osg/PrimitiveSet>
#include <osg/Quat>
#include <osg/StateSet>
#include <osg/Texture2D>
#include <osg/UserDataContainer>
#include <osg/Version>
#include <osg/ValueObject>
#include <osgDB/FileNameUtils>
#include <osgDB/Options>
#include <osgDB/ReadFile>
#include <osgDB/Registry>
#include <osg/io_utils>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>

#include "PclExport.h"
#include "PclRead.h"

using namespace pclio;

namespace
{
ReadOptions optionsFromOSG(const osgDB::Options* options)
{
    ReadOptions result;
    if (!options) return result;
    std::string value = options->getPluginStringData("MaxPoints");
    if (!value.empty()) result.maxPoints = std::max(0LL, (long long)std::atoll(value.c_str()));
    value = options->getPluginStringData("SubsampleStep");
    if (!value.empty()) result.subsampleStep = (unsigned int)std::max(1, std::atoi(value.c_str()));
    value = options->getPluginStringData("NoTransform");
    if (value == "1" || lowerCase(value) == "true") result.applyTransform = false;
    result.textColumns = options->getPluginStringData("TextColumns");
    result.textDelimiter = options->getPluginStringData("TextDelimiter");
    value = options->getPluginStringData("TextCommentPrefix");
    if (!value.empty()) result.textCommentPrefix = value;
    value = options->getPluginStringData("TextCoordinateScale");
    if (!value.empty()) result.textCoordinateScale = std::atof(value.c_str());
    value = options->getPluginStringData("Strict");
    result.strict = (value == "1" || lowerCase(value) == "true");
    value = options->getPluginStringData("ExcludeFilteredPoints");
    result.excludeFilteredPoints = (value == "1" || lowerCase(value) == "true");
    value = options->getPluginStringData("EdgeWiseCoordinateScale");
    if (!value.empty()) result.edgeWiseCoordinateScale = std::atof(value.c_str());
    value = options->getPluginStringData("MaxCoordinateMagnitude");
    if (!value.empty()) result.maxCoordinateMagnitude = std::atof(value.c_str());
    value = options->getPluginStringData("PanoramaRadius");
    if (!value.empty()) result.panoramaRadius = std::atof(value.c_str());
    value = options->getPluginStringData("Bounds");
    if (!value.empty())
    {
        std::string normalized = value;
        for (size_t i = 0; i < normalized.size(); ++i)
            if (normalized[i] == ',') normalized[i] = ' ';
        std::vector<std::string> tokens = splitWhitespace(normalized);
        if (tokens.size() == 6)
        {
            double v[6] = { 0.0, 0.0, 0.0, 0.0, 0.0, 0.0 };
            bool ok = true;
            for (size_t i = 0; i < 6; ++i)
                if (!parseDouble(tokens[i], v[i])) { ok = false; break; }
            if (ok)
            {
                result.hasBounds = true;
                result.boundsFilter = Bounds(Vec3(v[0], v[1], v[2]), Vec3(v[3], v[4], v[5]));
            }
        }
    }
    value = options->getPluginStringData("Classification");
    if (!value.empty())
    {
        long long code = 0;
        if (parseInteger(trim(value), code) && code >= 0 && code <= 255)
        {
            result.hasClassification = true;
            result.classificationFilter = (uint8_t)code;
        }
    }
    value = options->getPluginStringData("Blocks");
    if (!value.empty())
    {
        std::string normalized = trim(value);
        size_t sep = normalized.find_first_of(":,");
        std::string startText = sep == std::string::npos ? normalized : normalized.substr(0, sep);
        std::string countText = sep == std::string::npos ? std::string() : normalized.substr(sep + 1);
        long long start = 0, count = -1;
        if (parseInteger(trim(startText), start) && start >= 0 &&
            (countText.empty() || (parseInteger(trim(countText), count) && count >= 0)))
        {
            result.hasBlocks = true;
            result.blockStart = start;
            result.blockCount = countText.empty() ? -1 : count;
        }
    }
    value = options->getPluginStringData("MaxDegreeOfParallelism");
    if (!value.empty())
    {
        int threads = std::atoi(value.c_str());
        if (threads > 1) result.maxDegreeOfParallelism = threads;
    }
    return result;
}

ExportOptions exportOptionsFromOSG(const osgDB::Options* options)
{
    ExportOptions result;
    // Reader options select points from the source cloud. They must not be
    // applied a second time to the points collected from the OSG scene.
    ReadOptions parsed = optionsFromOSG(options);
    result.readOptions = ReadOptions();
    result.readOptions.edgeWiseCoordinateScale = parsed.edgeWiseCoordinateScale;
    if (!options) return result;
    std::string value = options->getPluginStringData("Version");
    if (!value.empty()) result.version = std::atoi(value.c_str());
    value = options->getPluginStringData("PointFormat");
    if (!value.empty()) result.pointFormat = std::atoi(value.c_str());
    value = options->getPluginStringData("Scale");
    if (!value.empty()) result.scale = std::atof(value.c_str());
    value = options->getPluginStringData("Offset");
    if (!value.empty())
    {
        std::vector<std::string> tokens = splitWhitespace(value);
        if (tokens.size() == 3)
        {
            result.offset = Vec3(std::atof(tokens[0].c_str()), std::atof(tokens[1].c_str()),
                                 std::atof(tokens[2].c_str()));
            result.hasOffset = true;
        }
    }
    value = options->getPluginStringData("WriteCoordinateSystem");
    result.writeCoordinateSystem = (value == "1" || lowerCase(value) == "true");
    result.wkt = options->getPluginStringData("WKT");
    if (result.wkt.empty()) result.wkt = options->getPluginStringData("CoordinateSystem");
    value = options->getPluginStringData("PlyFormat");
    if (!value.empty()) result.plyFormat = value;
    value = options->getPluginStringData("PcdFormat");
    if (!value.empty()) result.pcdFormat = value;
    value = options->getPluginStringData("PcdDoublePrecision");
    result.pcdDoublePrecision = (value == "1" || lowerCase(value) == "true");
    value = options->getPluginStringData("PcdAlpha");
    result.pcdIncludeAlpha = (value == "1" || lowerCase(value) == "true");
    value = options->getPluginStringData("PtsSignedIntensity");
    result.ptsSignedIntensity = (value == "1" || lowerCase(value) == "true");
    value = options->getPluginStringData("E57ByteIntensity");
    result.e57ByteIntensity = (value == "1" || lowerCase(value) == "true");
    return result;
}

class PointsCollector : public osg::NodeVisitor
{
public:
    PointsCollector() : osg::NodeVisitor(osg::NodeVisitor::TRAVERSE_ALL_CHILDREN),
                        _matrix(osg::Matrixd::identity()), sourceKind(0), hasSourceInfo(false) {}
    std::vector<Point> points;
    std::string coordinateSystem, sourceVersion, sourcePointDataFormat;
    int sourceKind;
    bool hasSourceInfo;

    virtual void apply(osg::MatrixTransform& node)
    {
        osg::Matrixd previous = _matrix;
        _matrix = node.getMatrix() * _matrix;
        traverse(node);
        _matrix = previous;
    }

    virtual void apply(osg::Geode& geode)
    {
        for (unsigned int i = 0; i < geode.getNumDrawables(); ++i)
            collect(dynamic_cast<osg::Geometry*>(geode.getDrawable(i)));
    }

protected:
    void appendIndex(const osg::Geometry* geometry, const osg::PrimitiveSet* primitive,
                     unsigned int vertexCount, std::vector<unsigned int>& indices) const
    {
        const osg::DrawArrays* drawArrays = dynamic_cast<const osg::DrawArrays*>(primitive);
        if (drawArrays)
        {
            unsigned int first = (unsigned int)drawArrays->getFirst();
            unsigned int count = (unsigned int)drawArrays->getCount();
            for (unsigned int i = 0; i < count && first + i < vertexCount; ++i) indices.push_back(first + i);
            return;
        }
        const osg::DrawElementsUInt* elementsUInt = dynamic_cast<const osg::DrawElementsUInt*>(primitive);
        if (elementsUInt)
        {
            for (size_t i = 0; i < elementsUInt->size(); ++i)
                if ((*elementsUInt)[i] < vertexCount) indices.push_back((unsigned int)(*elementsUInt)[i]);
            return;
        }
        const osg::DrawElementsUShort* elementsUShort = dynamic_cast<const osg::DrawElementsUShort*>(primitive);
        if (elementsUShort)
        {
            for (size_t i = 0; i < elementsUShort->size(); ++i)
                if ((*elementsUShort)[i] < vertexCount) indices.push_back((unsigned int)(*elementsUShort)[i]);
            return;
        }
        const osg::DrawElementsUByte* elementsUByte = dynamic_cast<const osg::DrawElementsUByte*>(primitive);
        if (elementsUByte)
        {
            for (size_t i = 0; i < elementsUByte->size(); ++i)
                if ((*elementsUByte)[i] < vertexCount) indices.push_back((unsigned int)(*elementsUByte)[i]);
        }
    }

    void collect(const osg::Geometry* geometry)
    {
        if (!geometry || geometry->getNumPrimitiveSets() == 0) return;
        std::string cs;
        if (geometry->getUserValue("VersePointCoordinateSystem", cs) && !cs.empty())
            coordinateSystem = cs;
        int kind = 0;
        if (geometry->getUserValue("VersePointSourceKind", kind))
        {
            sourceKind = kind;
            hasSourceInfo = true;
        }
        if (geometry->getUserValue("VersePointSourceVersion", cs)) sourceVersion = cs;
        if (geometry->getUserValue("VersePointSourcePointDataFormat", cs))
            sourcePointDataFormat = cs;
        const osg::Array* vertices = geometry->getVertexArray();
        if (!vertices) return;
        unsigned int count = (unsigned int)vertices->getNumElements();
        std::vector<unsigned int> indices;
        for (unsigned int i = 0; i < geometry->getNumPrimitiveSets(); ++i)
        {
            const osg::PrimitiveSet* primitive = geometry->getPrimitiveSet(i);
            if (primitive && primitive->getMode() == GL_POINTS) appendIndex(geometry, primitive, count, indices);
        }
        if (indices.empty()) return;

        const osg::Vec3Array* va3 = dynamic_cast<const osg::Vec3Array*>(vertices);
        const osg::Vec3dArray* vad3 = dynamic_cast<const osg::Vec3dArray*>(vertices);
        const osg::Vec4Array* va4 = dynamic_cast<const osg::Vec4Array*>(vertices);
        const osg::Vec4dArray* vad4 = dynamic_cast<const osg::Vec4dArray*>(vertices);
        if (!va3 && !vad3 && !va4 && !vad4) return;

        const osg::Array* colors = geometry->getColorArray();
        const osg::Vec4Array* ca4 = dynamic_cast<const osg::Vec4Array*>(colors);
        const osg::Vec3Array* ca3 = dynamic_cast<const osg::Vec3Array*>(colors);
        const osg::Vec4ubArray* ca4ub = dynamic_cast<const osg::Vec4ubArray*>(colors);
        const osg::Vec3ubArray* ca3ub = dynamic_cast<const osg::Vec3ubArray*>(colors);
        const osg::Array* normals = geometry->getNormalArray();
        const osg::Vec3Array* na3 = dynamic_cast<const osg::Vec3Array*>(normals);
        const osg::UserDataContainer* udc = geometry->getUserDataContainer();
        const osg::Vec2ubArray* classArray = udc ? dynamic_cast<const osg::Vec2ubArray*>(
            udc->getUserObject("VersePointClassification")) : NULL;
        const osg::FloatArray* intensityArray = udc ? dynamic_cast<const osg::FloatArray*>(
            udc->getUserObject("VersePointIntensity")) : NULL;

        for (size_t i = 0; i < indices.size(); ++i)
        {
            unsigned int index = indices[i];
            osg::Vec3d local;
            if (va3) local = (*va3)[index];
            else if (vad3) local = (*vad3)[index];
            else if (va4) local = osg::Vec3d((*va4)[index].x(), (*va4)[index].y(), (*va4)[index].z());
            else local = osg::Vec3d((*vad4)[index].x(), (*vad4)[index].y(), (*vad4)[index].z());
            osg::Vec3d world = osg::Vec3d(local) * _matrix;

            Point point;
            point.position = Vec3(world.x(), world.y(), world.z());
            if (!finite(point.position)) continue;
            if (ca4 || ca3 || ca4ub || ca3ub)
            {
                unsigned int colorIndex = (colors->getBinding() == osg::Array::BIND_PER_VERTEX &&
                                           index < colors->getNumElements()) ? index : 0;
                point.hasColor = true;
                if (ca4)
                {
                    const osg::Vec4& c = (*ca4)[colorIndex];
                    point.color = Color(clampByte(c.x() * 255.0), clampByte(c.y() * 255.0),
                                        clampByte(c.z() * 255.0), clampByte(c.w() * 255.0));
                }
                else if (ca3)
                {
                    const osg::Vec3& c = (*ca3)[colorIndex];
                    point.color = Color(clampByte(c.x() * 255.0), clampByte(c.y() * 255.0),
                                        clampByte(c.z() * 255.0));
                }
                else if (ca4ub)
                {
                    const osg::Vec4ub& c = (*ca4ub)[colorIndex];
                    point.color = Color(c.r(), c.g(), c.b(), c.a());
                }
                else
                {
                    const osg::Vec3ub& c = (*ca3ub)[colorIndex];
                    point.color = Color(c.r(), c.g(), c.b());
                }
            }
            if (na3 && index < na3->size())
            {
                const osg::Vec3& n = (*na3)[index];
                point.hasNormal = true;
                point.normal = Vec3(n.x(), n.y(), n.z());
            }
            if (classArray && index < classArray->size())
            {
                const osg::Vec2ub& c = (*classArray)[index];
                point.hasClassification = true;
                point.hasClassificationFlags = true;
                point.classification = c.x();
                point.classificationFlags = c.y();
            }
            if (intensityArray && index < intensityArray->size())
            {
                point.hasIntensity = true;
                point.intensity = (*intensityArray)[index];
            }
            point.index = (uint64_t)points.size();
            points.push_back(point);
        }
    }

    osg::Matrixd _matrix;
};

osg::Node* createPanoramaNode(const Panorama& panorama, double radius)
{
    osg::ref_ptr<osg::Image> image;
    if (panorama.imageType == "rgb8" && !panorama.imageData.empty() &&
        panorama.width > 0 && panorama.height > 0)
    {
        image = new osg::Image;
        image->setImage(panorama.width, panorama.height, 1, GL_RGBA, GL_RGBA, GL_UNSIGNED_BYTE,
                        (unsigned char*)&panorama.imageData[0], osg::Image::NO_DELETE, 1);
        image->setOrigin(osg::Image::TOP_LEFT);
    }
    else if (!panorama.imageData.empty())
    {
        std::string extension = (panorama.imageType == "png") ? "png" : "jpg";
        const char* tempDirectory = std::getenv("TEMP");
        if (!tempDirectory) tempDirectory = std::getenv("TMP");
        if (!tempDirectory) tempDirectory = ".";
        std::ostringstream name;
        name << "verse_panorama_" << std::chrono::steady_clock::now().time_since_epoch().count()
             << "." << extension;
        std::string tempPath = std::string(tempDirectory) + "/" + name.str();
        FILE* file = std::fopen(tempPath.c_str(), "wb");
        if (file)
        {
            std::fwrite(&panorama.imageData[0], 1, panorama.imageData.size(), file);
            std::fclose(file);
            image = osgDB::readImageFile(tempPath);
            std::remove(tempPath.c_str());
            if (image.valid()) image->setOrigin(osg::Image::TOP_LEFT);
        }
    }
    if (!image.valid() && !panorama.imagePath.empty())
        image = osgDB::readImageFile(panorama.imagePath);
    if (!image.valid()) return NULL;

    const int longitudeSegments = 64;
    const int latitudeSegments = 32;
    const double Pi = 3.14159265358979323846;
    osg::ref_ptr<osg::Vec3Array> vertices = new osg::Vec3Array;
    osg::ref_ptr<osg::Vec3Array> normals = new osg::Vec3Array;
    osg::ref_ptr<osg::Vec2Array> texcoords = new osg::Vec2Array;
    for (int lat = 0; lat <= latitudeSegments; ++lat)
    {
        double v = (double)lat / (double)latitudeSegments;
        double phi = -Pi * 0.5 + v * Pi;
        for (int lon = 0; lon <= longitudeSegments; ++lon)
        {
            double u = (double)lon / (double)longitudeSegments;
            double theta = -Pi + u * 2.0 * Pi;
            osg::Vec3d direction(std::cos(phi) * std::sin(theta),
                                 std::cos(phi) * std::cos(theta), std::sin(phi));
            vertices->push_back(osg::Vec3(direction * radius));
            normals->push_back(osg::Vec3(-direction));
            texcoords->push_back(osg::Vec2((float)u, (float)v));
        }
    }
    osg::ref_ptr<osg::DrawElementsUInt> indices = new osg::DrawElementsUInt(GL_TRIANGLES);
    for (int lat = 0; lat < latitudeSegments; ++lat)
    {
        for (int lon = 0; lon < longitudeSegments; ++lon)
        {
            unsigned int a = (unsigned int)(lat * (longitudeSegments + 1) + lon);
            unsigned int b = a + 1;
            unsigned int c = a + (unsigned int)longitudeSegments + 1;
            unsigned int d = c + 1;
            indices->push_back(a); indices->push_back(c); indices->push_back(b);
            indices->push_back(b); indices->push_back(c); indices->push_back(d);
        }
    }

    osg::ref_ptr<osg::Geometry> geometry = new osg::Geometry;
    geometry->setName("Panorama_" + panorama.id);
    geometry->setUseDisplayList(false);
    geometry->setUseVertexBufferObjects(true);
    geometry->setVertexArray(vertices.get());
    geometry->setNormalArray(normals.get(), osg::Array::BIND_PER_VERTEX);
    geometry->setTexCoordArray(0, texcoords.get());
    geometry->addPrimitiveSet(indices.get());

    osg::ref_ptr<osg::Texture2D> texture = new osg::Texture2D(image.get());
    texture->setWrap(osg::Texture::WRAP_S, osg::Texture::CLAMP_TO_EDGE);
    texture->setWrap(osg::Texture::WRAP_T, osg::Texture::CLAMP_TO_EDGE);
    texture->setFilter(osg::Texture::MIN_FILTER, osg::Texture::LINEAR);
    texture->setFilter(osg::Texture::MAG_FILTER, osg::Texture::LINEAR);
    osg::ref_ptr<osg::StateSet> stateset = new osg::StateSet;
    stateset->setTextureAttributeAndModes(0, texture.get(), osg::StateAttribute::ON);
    stateset->setMode(GL_CULL_FACE, osg::StateAttribute::OFF);
    stateset->setUserValue("VersePanoramaId", panorama.id);
    stateset->setUserValue("VersePanoramaProjection", panorama.projection);
    stateset->setUserValue("VersePanoramaImageType", panorama.imageType);
    stateset->setUserValue("VersePanoramaPosition", osg::Vec3d(panorama.position.x,
                          panorama.position.y, panorama.position.z));
    stateset->setUserValue("VersePanoramaQuaternion", osg::Vec4d(panorama.quaternion[0],
                          panorama.quaternion[1], panorama.quaternion[2], panorama.quaternion[3]));
    if (!panorama.description.empty())
        stateset->setUserValue("VersePanoramaDescription", panorama.description);
    if (!panorama.associatedScanId.empty())
        stateset->setUserValue("VersePanoramaAssociatedScan", panorama.associatedScanId);
    if (!panorama.sensorVendor.empty())
        stateset->setUserValue("VersePanoramaSensorVendor", panorama.sensorVendor);
    if (!panorama.sensorModel.empty())
        stateset->setUserValue("VersePanoramaSensorModel", panorama.sensorModel);
    if (!panorama.sensorSerialNumber.empty())
        stateset->setUserValue("VersePanoramaSensorSerial", panorama.sensorSerialNumber);
    if (panorama.hasPixelWidth)
        stateset->setUserValue("VersePanoramaPixelWidth", panorama.pixelWidth);
    if (panorama.hasPixelHeight)
        stateset->setUserValue("VersePanoramaPixelHeight", panorama.pixelHeight);
    if (panorama.hasFocalLength)
        stateset->setUserValue("VersePanoramaFocalLength", panorama.focalLength);
    if (panorama.hasPrincipalPointX)
        stateset->setUserValue("VersePanoramaPrincipalPointX", panorama.principalPointX);
    if (panorama.hasPrincipalPointY)
        stateset->setUserValue("VersePanoramaPrincipalPointY", panorama.principalPointY);
    if (panorama.hasRadius)
        stateset->setUserValue("VersePanoramaRadius", panorama.radius);
    if (panorama.hasMask)
    {
        stateset->setUserValue("VersePanoramaHasMask", true);
        stateset->setUserValue("VersePanoramaMaskType", panorama.maskImageType);
    }
    geometry->setStateSet(stateset.get());

    osg::ref_ptr<osg::Geode> geode = new osg::Geode;
    geode->setName(panorama.name.empty() ? std::string("Panorama") : panorama.name);
    geode->addDrawable(geometry.get());
    osg::Quat rotation(panorama.quaternion[1], panorama.quaternion[2],
                       panorama.quaternion[3], panorama.quaternion[0]);
    osg::MatrixTransform* transform = new osg::MatrixTransform;
    transform->setMatrix(osg::Matrixd::rotate(rotation) *
                         osg::Matrixd::translate(panorama.position.x, panorama.position.y,
                                                 panorama.position.z));
    transform->addChild(geode.get());
    return transform;
}

osg::Node* buildScene(const Document& document, const ReadOptions& options)
{
    std::vector<Point> points;
    document.readAllPoints(points, options);
    if (points.empty() && document.panoramas.empty()) return NULL;

    osg::ref_ptr<osg::Group> root = new osg::Group;
    root->setName(document.filePath);
    if (!points.empty())
    {
        osg::ref_ptr<osg::Vec3Array> vertices = new osg::Vec3Array;
        osg::ref_ptr<osg::Vec3Array> normals = new osg::Vec3Array;
        osg::ref_ptr<osg::Vec4ubArray> colors = new osg::Vec4ubArray;
        osg::ref_ptr<osg::Vec2ubArray> classArray = new osg::Vec2ubArray;
        osg::ref_ptr<osg::FloatArray> intensityArray = new osg::FloatArray;
        vertices->reserve(points.size()); normals->reserve(points.size()); colors->reserve(points.size());
        classArray->reserve(points.size()); intensityArray->reserve(points.size());
        bool hasColors = false, hasNormals = false, hasGrid = false;
        bool hasClassification = false, hasIntensity = false;
        int64_t firstRow = 0, lastRow = 0, firstColumn = 0, lastColumn = 0;
        size_t rowCount = 0, columnCount = 0;
        for (size_t i = 0; i < points.size(); ++i)
        {
            const Point& point = points[i];
            if (point.hasGridIndex)
            {
                if (!hasGrid)
                {
                    hasGrid = true;
                    firstRow = lastRow = point.rowIndex;
                    firstColumn = lastColumn = point.columnIndex;
                }
                else
                {
                    if (point.rowIndex < firstRow) firstRow = point.rowIndex;
                    if (point.rowIndex > lastRow) lastRow = point.rowIndex;
                    if (point.columnIndex < firstColumn) firstColumn = point.columnIndex;
                    if (point.columnIndex > lastColumn) lastColumn = point.columnIndex;
                }
            }
            vertices->push_back(osg::Vec3((float)point.position.x, (float)point.position.y,
                                          (float)point.position.z));
            colors->push_back(osg::Vec4ub(255, 255, 255, 255));
            if (point.hasColor)
            {
                hasColors = true;
                (*colors)[colors->size() - 1] = osg::Vec4ub(point.color.r, point.color.g,
                                                            point.color.b, point.color.a);
            }
            if (point.hasNormal)
            {
                hasNormals = true;
                normals->push_back(osg::Vec3((float)point.normal.x, (float)point.normal.y,
                                             (float)point.normal.z));
            }
            classArray->push_back(osg::Vec2ub(point.hasClassification ? point.classification : 0,
                                              point.hasClassificationFlags ? point.classificationFlags : 0));
            if (point.hasClassification || point.hasClassificationFlags) hasClassification = true;
            intensityArray->push_back(point.hasIntensity ? point.intensity : 0.0f);
            if (point.hasIntensity) hasIntensity = true;
        }

        osg::ref_ptr<osg::Geometry> geometry = new osg::Geometry;
        geometry->setName(document.filePath);
        geometry->setUseDisplayList(false);
        geometry->setUseVertexBufferObjects(true);
        if (hasGrid)
        {
            rowCount = (size_t)(lastRow >= firstRow ? (lastRow - firstRow + 1) : 0);
            columnCount = (size_t)(lastColumn >= firstColumn ? (lastColumn - firstColumn + 1) : 0);
            geometry->setUserValue("VersePointHasGrid", true);
            geometry->setUserValue("VersePointGridRows", (unsigned int)rowCount);
            geometry->setUserValue("VersePointGridColumns", (unsigned int)columnCount);
            geometry->setUserValue("VersePointFirstRow", (double)firstRow);
            geometry->setUserValue("VersePointFirstColumn", (double)firstColumn);
        }
        if (!document.coordinateSystem.empty())
            geometry->setUserValue("VersePointCoordinateSystem", document.coordinateSystem);
        geometry->setUserValue("VersePointSourceKind", (int)document.kind);
        std::map<std::string, std::string>::const_iterator versionItr =
            document.metadata.find("Version");
        if (versionItr != document.metadata.end())
            geometry->setUserValue("VersePointSourceVersion", versionItr->second);
        if (!document.scans.empty())
        {
            std::map<std::string, std::string>::const_iterator pointFormat =
                document.scans[0]->properties.find("PointDataFormat");
            if (pointFormat != document.scans[0]->properties.end())
                geometry->setUserValue("VersePointSourcePointDataFormat", pointFormat->second);
            std::map<std::string, std::string>::const_iterator rowMin =
                document.scans[0]->properties.find("RowMinimum");
            std::map<std::string, std::string>::const_iterator rowMax =
                document.scans[0]->properties.find("RowMaximum");
            std::map<std::string, std::string>::const_iterator colMin =
                document.scans[0]->properties.find("ColumnMinimum");
            std::map<std::string, std::string>::const_iterator colMax =
                document.scans[0]->properties.find("ColumnMaximum");
            if (rowMin != document.scans[0]->properties.end())
                geometry->setUserValue("VersePointDeclaredRowMinimum", rowMin->second);
            if (rowMax != document.scans[0]->properties.end())
                geometry->setUserValue("VersePointDeclaredRowMaximum", rowMax->second);
            if (colMin != document.scans[0]->properties.end())
                geometry->setUserValue("VersePointDeclaredColumnMinimum", colMin->second);
            if (colMax != document.scans[0]->properties.end())
                geometry->setUserValue("VersePointDeclaredColumnMaximum", colMax->second);
        }
        geometry->setVertexArray(vertices.get());
#if OSG_VERSION_GREATER_THAN(3, 1, 8)
        if (hasColors && colors->size() == vertices->size())
            geometry->setColorArray(colors.get(), osg::Array::BIND_PER_VERTEX);
        if (hasNormals && normals->size() == vertices->size())
            geometry->setNormalArray(normals.get(), osg::Array::BIND_PER_VERTEX);
#else
        if (hasColors && colors->size() == vertices->size())
        {
            geometry->setColorArray(colors.get());
            geometry->setColorBinding(osg::Geometry::BIND_PER_VERTEX);
        }
        if (hasNormals && normals->size() == vertices->size())
        {
            geometry->setNormalArray(normals.get());
            geometry->setNormalBinding(osg::Geometry::BIND_PER_VERTEX);
        }
#endif
        geometry->addPrimitiveSet(new osg::DrawArrays(GL_POINTS, 0, (GLsizei)vertices->size()));
        if (hasClassification && classArray->size() == vertices->size())
        {
            classArray->setName("VersePointClassification");
            geometry->getOrCreateUserDataContainer()->addUserObject(classArray.get());
        }
        if (hasIntensity && intensityArray->size() == vertices->size())
        {
            intensityArray->setName("VersePointIntensity");
            geometry->getOrCreateUserDataContainer()->addUserObject(intensityArray.get());
        }
        osg::ref_ptr<osg::Geode> geode = new osg::Geode;
        geode->addDrawable(geometry.get());
        root->addChild(geode.get());
    }

    double radius = options.panoramaRadius > 0.0 ? options.panoramaRadius : 1.0;
    for (size_t i = 0; i < document.panoramas.size(); ++i)
    {
        osg::Node* panorama = createPanoramaNode(document.panoramas[i], radius);
        if (panorama) root->addChild(panorama);
    }
    if (root->getNumChildren() == 0) return NULL;
    return root.release();
}
}

class ReaderWriterPoints : public osgDB::ReaderWriter
{
public:
    ReaderWriterPoints()
    {
        supportsExtension("verse_points", "osgVerse pseudo-loader for point clouds");
        supportsExtension("las", "ASPRS LAS point cloud");
        supportsExtension("laz", "LASzip compressed point cloud");
        supportsExtension("xyz", "Delimited text point cloud");
        supportsExtension("asc", "Delimited text point cloud");
        supportsExtension("txt", "Delimited text point cloud");
        supportsExtension("csv", "Delimited text point cloud");
        supportsExtension("pts", "Leica PTS point cloud");
        supportsExtension("ply", "Stanford PLY point cloud");
        supportsExtension("pcd", "Point Cloud Library PCD point cloud");
        supportsExtension("json", "Point cloud metadata JSON");
        supportsExtension("rcs", "Autodesk ReCap scan");
        supportsExtension("rcp", "Autodesk ReCap project");
        supportsExtension("lgs", "Leica Cyclone LGS project");
        supportsExtension("lgsx", "Leica Cyclone LGSx project");
        supportsExtension("ptg", "Leica Cyclone PTG point grid");
        supportsExtension("fls", "FARO FLS scan");
        supportsExtension("srf", "PinPoint project manifest");
        supportsExtension("smf", "PinPoint scan manifest");
        supportsExtension("c3db", "EdgeWise cluster database");
        supportsExtension("c3ptx", "EdgeWise cluster file");
        supportsExtension("sbf", "SBF point cloud companion header");
        supportsExtension("data", "SBF binary point cloud data");
        supportsExtension("bin", "CloudCompare CC BIN point cloud");
        supportsExtension("e57", "ASTM E57 point cloud and panorama");
        supportsExtension("ptx", "Leica Cyclone PTX point grid");
        supportsOption("MaxPoints=<n>", "Maximum number of points to read");
        supportsOption("SubsampleStep=<n>", "Read every n-th point");
        supportsOption("NoTransform=1", "Keep coordinates in the file's own system");
        supportsOption("Bounds=<xmin> <ymin> <zmin> <xmax> <ymax> <zmax>", "Inclusive crop box in output coordinates");
        supportsOption("Classification=<n>", "Only read points with this classification code");
        supportsOption("Blocks=<start>[:<count>]", "Read a range of point blocks (LGSx)");
        supportsOption("MaxDegreeOfParallelism=<n>", "Decode independent point blocks with up to n threads");
        supportsOption("TextColumns=x,y,z,...", "Explicit delimited text column layout");
        supportsOption("Version=2|4", "LAS version when writing");
        supportsOption("PointFormat=2|6|7|8", "LAS point format when writing");
        supportsOption("Scale=<v>", "LAS coordinate scale when writing");
        supportsOption("Offset=<x> <y> <z>", "LAS coordinate offset when writing");
        supportsOption("Strict=1", "Reject incomplete Leica/PinPoint point data");
        supportsOption("ExcludeFilteredPoints=1", "Exclude PinPoint filtered points");
        supportsOption("EdgeWiseCoordinateScale=<v>", "EdgeWise cluster coordinate scale");
        supportsOption("MaxCoordinateMagnitude=<v>", "PinPoint coordinate plausibility limit");
        supportsOption("PlyFormat=ascii|binary_little_endian|binary_big_endian", "PLY export format");
        supportsOption("PcdFormat=ascii|binary", "PCD export format");
        supportsOption("PcdDoublePrecision=1", "Write PCD coordinates and normals as double precision");
        supportsOption("PcdAlpha=1", "Write packed rgba fields instead of rgb");
        supportsOption("PtsSignedIntensity=1", "Preserve signed PTS intensity values in -2048..2047");
        supportsOption("E57ByteIntensity=1", "Write E57 intensity as scaled 8-bit instead of float32");
        supportsOption("WriteCoordinateSystem=1", "Write the coordinate system record (LAS 1.2 GeoTIFF / E57 metadata)");
        supportsOption("PanoramaRadius=<v>", "Radius of imported FARO/E57 panorama spheres");
    }

    virtual const char* className() const { return "[osgVerse] Point Cloud Reader/Writer"; }

    virtual ReadResult readNode(const std::string& path, const osgDB::Options* options) const
    {
        std::string ext;
        std::string fileName = getRealFileName(path, ext, options);
        if (fileName.empty()) return ReadResult::FILE_NOT_HANDLED;
        try
        {
            ReadOptions readOptions = optionsFromOSG(options);
            Document document = pclio::open(fileName, readOptions);
            osg::Node* node = buildScene(document, readOptions);
            if (!node) return ReadResult::ERROR_IN_READING_FILE;
            return node;
        }
        catch (const std::exception& e)
        {
            OSG_NOTICE << "[osgVerse] Cannot read point cloud " << path << ": " << e.what() << std::endl;
            return ReadResult::ERROR_IN_READING_FILE;
        }
    }

    virtual WriteResult writeNode(const osg::Node& node, const std::string& path,
                                  const osgDB::Options* options) const
    {
        std::string ext;
        std::string fileName = getRealFileName(path, ext, options);
        if (fileName.empty()) return WriteResult::FILE_NOT_HANDLED;
        if (ext != "las" && ext != "laz" && ext != "xyz" && ext != "pts" && ext != "json" &&
            ext != "ply" && ext != "pcd" && ext != "c3db" && ext != "c3ptx" &&
            ext != "sbf" && ext != "srf" && ext != "smf" && ext != "e57")
            return WriteResult::FILE_NOT_HANDLED;

        PointsCollector collector;
        const_cast<osg::Node&>(node).accept(collector);
        Document document;
        document.filePath = fileName;
        document.coordinateSystem = collector.coordinateSystem;
        std::shared_ptr<CachedScan> scan(new CachedScan);
        scan->id = "0"; scan->name = stemName(fileName);
        scan->pointCount = (long long)collector.points.size();
        scan->points = collector.points;
        if (collector.hasSourceInfo)
        {
            document.kind = (FileKind)collector.sourceKind;
            if (!collector.sourceVersion.empty())
                document.metadata["Version"] = collector.sourceVersion;
            if (!collector.sourcePointDataFormat.empty())
                scan->properties["PointDataFormat"] = collector.sourcePointDataFormat;
        }
        document.scans.push_back(scan);

        size_t skipped = 0;
        try
        {
            ExportOptions exportOptions = exportOptionsFromOSG(options);
            if (ext == "las" || ext == "laz")
                exportLas(document, fileName, ext == "laz", exportOptions, skipped);
            else if (ext == "xyz")
                exportXyz(document, fileName, exportOptions.readOptions, skipped);
            else if (ext == "pts")
                exportPts(document, fileName, exportOptions, skipped);
            else if (ext == "ply")
                exportPly(document, fileName, exportOptions, skipped);
            else if (ext == "pcd")
                exportPcd(document, fileName, exportOptions, skipped);
            else if (ext == "c3db" || ext == "c3ptx")
                exportEdgeWise(document, fileName, exportOptions, skipped);
            else if (ext == "sbf")
                exportSbf(document, fileName, exportOptions, skipped);
            else if (ext == "srf" || ext == "smf")
                exportPinPoint(document, fileName, exportOptions, skipped);
            else if (ext == "e57")
                exportE57(document, fileName, exportOptions, skipped);
            else
            {
                long long maxSamples = 0;
                if (options)
                {
                    std::string value = options->getPluginStringData("SamplePoints");
                    if (!value.empty()) maxSamples = std::max(0LL, (long long)std::atoll(value.c_str()));
                }
                exportJson(document, fileName, maxSamples, exportOptions.readOptions, skipped);
            }
            if (skipped > 0)
                OSG_NOTICE << "[osgVerse] Skipped " << skipped << " points with non-finite coordinates" << std::endl;
        }
        catch (const std::exception& e)
        {
            OSG_NOTICE << "[osgVerse] Cannot write point cloud " << path << ": " << e.what() << std::endl;
            return WriteResult::ERROR_IN_WRITING_FILE;
        }
        return WriteResult::FILE_SAVED;
    }

protected:
    std::string getRealFileName(const std::string& path, std::string& ext,
                                const osgDB::Options* options) const
    {
        std::string fileName(path);
        ext = osgDB::getLowerCaseFileExtension(path);
        if (!acceptsExtension(ext)) return "";
        if (ext == "verse_points")
        {
            fileName = osgDB::getNameLessExtension(path);
            ext = osgDB::getLowerCaseFileExtension(fileName);
            if (ext.empty())
            {
                ext = options ? options->getPluginStringData("Format") : "";
                if (ext.empty()) ext = "las";
            }
        }
        return fileName;
    }
};

REGISTER_OSGPLUGIN(verse_points, ReaderWriterPoints)
