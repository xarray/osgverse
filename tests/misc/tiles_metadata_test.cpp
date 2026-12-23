/* tiles_metadata_test.cpp -- headless checks for ContextCapture metadata.xml handling in
   plugins/osgdb_3dtiles:
     * XML parsing of <SRS> and <SRSOrigin> (including BOM/whitespace/attribute forms)
     * EPSG code recognition and origin conversion via modeling/Math.h Coordinate
     * Transverse Mercator / Gauss-Kruger (CGCS2000 EPSG:4549 and friends)
     * local ENU -> Earth ECEF root transform produced by the verse_tiles reader
     * unsupported coordinate systems report "Not implemented" without a transform

   Set VERSE_TILES_TEST_DATASET to a ContextCapture folder (e.g. the Nanzhuang dataset) to
   additionally verify the real metadata.xml through the reader plugin. */
#include <osg/CoordinateSystemNode>
#include <osg/Group>
#include <osg/MatrixTransform>
#include <osg/ValueObject>
#include <osgDB/ConvertUTF>
#include <osgDB/FileUtils>
#include <osgDB/ReadFile>
#include <cmath>
#include <fstream>
#include <iostream>
#include <string>

#include <pipeline/Global.h>
#include <pipeline/Utilities.h>
#include <readerwriter/Utilities.h>
#include "MetadataXml.h"

using namespace osgVerse;

static bool near(double a, double b, double eps) { return std::fabs(a - b) <= eps; }

static bool writeTextFile(const std::string& file, const std::string& content)
{
    std::ofstream out(file.c_str(), std::ios::out | std::ios::binary);
    if (!out) return false;
    out.write(content.data(), content.size());
    return out.good();
}

static void testMetadataParsing(Test::Context& ctx)
{
    const std::string xml =
        "\xEF\xBB\xBF<?xml version=\"1.0\" encoding=\"utf-8\"?>\r\n"
        "<ModelMetadata version=\"1\">\r\n"
        "  <!--Spatial Reference System-->\r\n"
        "  <SRS>  EPSG:4549  </SRS>\r\n"
        "  <!--Origin in Spatial Reference System-->\r\n"
        "  <SRSOrigin>574855,4095190,0</SRSOrigin>\r\n"
        "  <Texture><ColorSource>Visible</ColorSource></Texture>\r\n"
        "</ModelMetadata>\r\n";
    TilesMetadata::Metadata md;
    ctx.check(TilesMetadata::parseMetadata(xml, md), "metadata: parse succeeds with BOM/comments/attributes");
    ctx.check(md.hasSRS && md.srs == "EPSG:4549", "metadata: SRS is trimmed and preserved");
    ctx.check(md.hasOrigin && near(md.origin.x(), 574855.0, 1e-6) &&
              near(md.origin.y(), 4095190.0, 1e-6) && near(md.origin.z(), 0.0, 1e-6),
              "metadata: SRSOrigin is parsed as three numbers");
    ctx.check(!TilesMetadata::parseMetadata("<Other/>", md), "metadata: missing ModelMetadata is rejected");

    ctx.check(TilesMetadata::parseEpsgCode("EPSG:4549") == 4549 &&
              TilesMetadata::parseEpsgCode(" epsg:4549 ") == 4549 &&
              TilesMetadata::parseEpsgCode("urn:ogc:def:crs:EPSG::4549") == 4549 &&
              TilesMetadata::parseEpsgCode("CRS84") == 4326,
              "metadata: EPSG code formats are recognized");
}

static void testCoordinateTransforms(Test::Context& ctx)
{
    // Coordinate::convertLLAtoUTM/convertUTMtoLLA use the same (lat, lon, alt) order as
    // convertLLAtoECEF and support arbitrary TM parameters.
    {
        Coordinate::UTM utm(32651);
        osg::Vec3d lla(osg::inDegrees(37.0), osg::inDegrees(120.0), 12.5);
        osg::Vec3d coord = Coordinate::convertLLAtoUTM(lla, utm);
        ctx.check(near(coord.x(), 233037.879830, 0.02) && near(coord.y(), 4099080.693447, 0.02) &&
                  near(coord.z(), 12.5, 1e-9),
                  "Coordinate: UTM 51N forward projection uses (lat, lon) order");
        osg::Vec3d back = Coordinate::convertUTMtoLLA(coord, utm);
        ctx.check(near(back.x(), lla.x(), 1e-10) && near(back.y(), lla.y(), 1e-10) &&
                  near(back.z(), lla.z(), 1e-9),
                  "Coordinate: UTM inverse matches forward projection");

        TilesMetadata::CoordinateResult res;
        bool ok = TilesMetadata::convertOrigin("EPSG:32651",
            osg::Vec3d(coord.x(), coord.y(), 0.0), res);
        ctx.check(ok && near(osg::RadiansToDegrees(res.lla[0]), 37.0, 1e-5) &&
                  near(osg::RadiansToDegrees(res.lla[1]), 120.0, 1e-5),
                  "coordinate: EPSG:32651 UTM origin converts to the same location");
    }

    // The sample dataset: EPSG:4549 (CGCS2000 / 3-degree Gauss-Kruger CM 120E),
    // SRSOrigin 574855,4095190,0 -> Nanzhuang, Shanqiandian, Shandong (~36.9851N, 120.8408E)
    {
        TilesMetadata::CoordinateResult res;
        bool ok = TilesMetadata::convertOrigin("EPSG:4549", osg::Vec3d(574855, 4095190, 0), res);
        ctx.check(ok, "coordinate: EPSG:4549 origin converts");
        if (ok)
        {
            double lat = osg::RadiansToDegrees(res.lla[0]);
            double lon = osg::RadiansToDegrees(res.lla[1]);
            ctx.check(near(lat, 36.98511943, 1e-5) && near(lon, 120.84078490, 1e-5) &&
                      near(res.lla[2], 0.0, 1e-6),
                      "coordinate: EPSG:4549 origin is near Nanzhuang village");

            // The local ENU -> ECEF matrix must place local (0,0,0) on the ellipsoid and map
            // local +Z to the up direction.
            osg::Vec3d trans = res.localToECEF.getTrans();
            osg::EllipsoidModel ellipsoid;
            double x = 0.0, y = 0.0, z = 0.0;
            ellipsoid.convertLatLongHeightToXYZ(res.lla[0], res.lla[1], 0.0, x, y, z);
            ctx.check((trans - osg::Vec3d(x, y, z)).length() < 1e-3,
                      "coordinate: local origin maps to WGS84 ECEF");
            osg::Vec3d up(res.localToECEF(2, 0), res.localToECEF(2, 1), res.localToECEF(2, 2));
            osg::Vec3d east(res.localToECEF(0, 0), res.localToECEF(0, 1), res.localToECEF(0, 2));
            osg::Vec3d north(res.localToECEF(1, 0), res.localToECEF(1, 1), res.localToECEF(1, 2));
            ctx.check(up * (trans / trans.length()) > 0.999 &&
                      near(up.length(), 1.0, 1e-6) && near(east.length(), 1.0, 1e-6) &&
                      near(north.length(), 1.0, 1e-6) && std::fabs(east * north) < 1e-6,
                      "coordinate: ENU matrix is orthonormal with +Z up");
        }
    }

    // ContextCapture ENU anchor: "ENU:latitude,longitude" with SRSOrigin as local offset
    {
        TilesMetadata::CoordinateResult res;
        bool ok = TilesMetadata::convertOrigin(
            "ENU:48.21221,124.61605", osg::Vec3d(0, 0, 0), res);
        ctx.check(ok && near(osg::RadiansToDegrees(res.lla[0]), 48.21221, 1e-6) &&
                  near(osg::RadiansToDegrees(res.lla[1]), 124.61605, 1e-6),
                  "coordinate: ENU:lat,lon anchor converts to the expected location");
        if (ok)
        {
            osg::Vec3d trans = res.localToECEF.getTrans();
            osg::EllipsoidModel ellipsoid;
            double x = 0.0, y = 0.0, z = 0.0;
            ellipsoid.convertLatLongHeightToXYZ(res.lla[0], res.lla[1], 0.0, x, y, z);
            ctx.check((trans - osg::Vec3d(x, y, z)).length() < 1e-3,
                      "coordinate: ENU local origin maps to WGS84 ECEF");
        }
    }

    // EPSG:4528 is the same 3-degree Gauss-Kruger CM 120E but with zone-prefixed false
    // easting (zone 40 -> 40,500,000), so adding 40,000,000 gives the same location.
    {
        TilesMetadata::CoordinateResult ref, zone;
        TilesMetadata::convertOrigin("EPSG:4549", osg::Vec3d(574855, 4095190, 0), ref);
        bool ok = TilesMetadata::convertOrigin(
            "EPSG:4528", osg::Vec3d(574855 + 40000000.0, 4095190, 0), zone);
        ctx.check(ok && ref.ok && near(zone.lla[0], ref.lla[0], 1e-9) &&
                  near(zone.lla[1], ref.lla[1], 1e-9),
                  "coordinate: CGCS2000 zone false easting matches CM variant");
    }

    // Web Mercator and geographic variants
    {
        osg::Vec3d lla(osg::inDegrees(36.98511943), osg::inDegrees(120.84078490), 25.0);
        osg::Vec3d wm = Coordinate::convertLLAtoWebMercator(lla);
        TilesMetadata::CoordinateResult res;
        bool ok = TilesMetadata::convertOrigin(
            "EPSG:3857", osg::Vec3d(wm.y(), wm.x(), wm.z()), res);
        ctx.check(ok && near(osg::RadiansToDegrees(res.lla[0]), 36.98511943, 1e-6) &&
                  near(osg::RadiansToDegrees(res.lla[1]), 120.84078490, 1e-6) &&
                  near(res.lla[2], 25.0, 1e-6),
                  "coordinate: EPSG:3857 easting/northing converts to same location");
    }
    {
        TilesMetadata::CoordinateResult a, b;
        bool okA = TilesMetadata::convertOrigin(
            "EPSG:4326", osg::Vec3d(120.84078490, 36.98511943, 0), a);
        bool okB = TilesMetadata::convertOrigin(
            "EPSG:4326", osg::Vec3d(36.98511943, 120.84078490, 0), b);
        ctx.check(okA && okB && near(a.lla[0], b.lla[0], 1e-9) && near(a.lla[1], b.lla[1], 1e-9),
                  "coordinate: EPSG:4326 lon/lat order is handled");
    }

    // Unsupported systems: clear failure message, no transform
    {
        TilesMetadata::CoordinateResult epsgRes;
        bool ok = TilesMetadata::convertOrigin("EPSG:999999", osg::Vec3d(1, 2, 3), epsgRes);
        ctx.check(!ok && !epsgRes.ok &&
                  epsgRes.message.find("Not implemented") != std::string::npos,
                  "coordinate: unknown EPSG reports 'Not implemented'");
    }
    {
        TilesMetadata::CoordinateResult localRes;
        bool ok = TilesMetadata::convertOrigin("LOCAL:site", osg::Vec3d(1, 2, 3), localRes);
        ctx.check(!ok && !localRes.ok &&
                  localRes.message.find("Not implemented") != std::string::npos,
                  "coordinate: non-EPSG SRS reports 'Not implemented'");
    }
}

static void testReaderPlugin(Test::Context& ctx)
{
    const std::string srs = "EPSG:4549";
    const osg::Vec3d origin(574855.0, 4095190.0, 0.0);
    const std::string xml =
        "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n"
        "<ModelMetadata version=\"1\">\n"
        "  <SRS>" + srs + "</SRS>\n"
        "  <SRSOrigin>574855,4095190,0</SRSOrigin>\n"
        "</ModelMetadata>\n";

    std::string caseDir = ctx.output("metadata_case");
    ctx.check(Test::makeDirectories(caseDir + "/Data"), "plugin: create temporary Data directory");
    std::string file = caseDir + "/metadata.xml";
    ctx.check(writeTextFile(file, xml), "plugin: write temporary metadata.xml");

    osg::ref_ptr<osg::Node> node = osgDB::readNodeFile(file + ".verse_tiles");
    ctx.check(node.valid(), "plugin: metadata.xml.verse_tiles loads");
    if (node.valid())
    {
        std::string srsValue;
        osg::Vec3d originValue;
        ctx.check(node->getUserValue("SRS", srsValue) && srsValue == srs,
                  "plugin: SRS user value is kept on root");
        ctx.check(node->getUserValue("SRSOrigin", originValue) &&
                  (originValue - origin).length() < 1e-6,
                  "plugin: SRSOrigin user value is kept on root");

        osg::MatrixTransform* mt = dynamic_cast<osg::MatrixTransform*>(node.get());
        ctx.check(mt != NULL, "plugin: supported SRS wraps data in an ECEF MatrixTransform");
        if (mt)
        {
            TilesMetadata::CoordinateResult expected;
            TilesMetadata::convertOrigin(srs, origin, expected);
            ctx.check(mt->getNumChildren() == 1, "plugin: transform keeps the Data child group");
            ctx.check((mt->getMatrix().getTrans() - expected.localToECEF.getTrans()).length() < 1e-3,
                      "plugin: root transform translation is the ECEF origin position");
        }
    }

    // Unsupported coordinate system: still loads data group, but does not apply a transform
    std::string unsupportedDir = ctx.output("metadata_unsupported");
    ctx.check(Test::makeDirectories(unsupportedDir + "/Data"), "plugin: create unsupported Data directory");
    std::string badFile = unsupportedDir + "/metadata.xml";
    ctx.check(writeTextFile(badFile,
        "<?xml version=\"1.0\"?><ModelMetadata><SRS>EPSG:999999</SRS>"
        "<SRSOrigin>1,2,3</SRSOrigin></ModelMetadata>"),
        "plugin: write unsupported metadata.xml");
    osg::ref_ptr<osg::Node> badNode = osgDB::readNodeFile(badFile + ".verse_tiles");
    ctx.check(badNode.valid() && dynamic_cast<osg::MatrixTransform*>(badNode.get()) == NULL,
              "plugin: unsupported SRS leaves the data root untransformed");
    if (badNode.valid())
    {
        std::string srsValue;
        ctx.check(badNode->getUserValue("SRS", srsValue) && srsValue == "EPSG:999999",
                  "plugin: unsupported SRS still keeps the SRS user value");
    }
}

static void testRealDataset(Test::Context& ctx)
{
    std::string dataset = Test::envString("VERSE_TILES_TEST_DATASET");
    if (dataset.empty())
    {
        ctx.note("VERSE_TILES_TEST_DATASET not set; skipping real dataset check");
        return;
    }
    // OSG expects UTF-8 file names; Windows environments may hand out the current code page.
    if (!Utf8StringValidator::check(dataset))
        dataset = osgDB::convertStringFromCurrentCodePageToUTF8(dataset);
    std::string file = dataset + "/metadata.xml";
    if (!osgDB::fileExists(file))
    {
        ctx.note("metadata.xml not found in " + dataset + "; skipping real dataset check");
        return;
    }

    osg::ref_ptr<osg::Node> node = osgDB::readNodeFile(file + ".verse_tiles");
    ctx.check(node.valid(), "dataset: metadata.xml.verse_tiles loads");
    osg::MatrixTransform* mt = node.valid() ? dynamic_cast<osg::MatrixTransform*>(node.get()) : NULL;
    ctx.check(mt != NULL, "dataset: supported metadata produces an ECEF transform root");
    if (!mt) return;
    osg::Group* dataGroup = mt->getNumChildren() > 0
        ? dynamic_cast<osg::Group*>(mt->getChild(0)) : NULL;
    ctx.check(dataGroup != NULL && dataGroup->getNumChildren() > 0,
              "dataset: Data tile entries are attached under the transform root");

    osg::Vec3d trans = mt->getMatrix().getTrans();
    osg::EllipsoidModel ellipsoid;
    double lat = 0.0, lon = 0.0, height = 0.0;
    ellipsoid.convertXYZToLatLongHeight(trans.x(), trans.y(), trans.z(), lat, lon, height);
    double latDeg = osg::RadiansToDegrees(lat), lonDeg = osg::RadiansToDegrees(lon);
    std::cout << "  [dataset] origin placed at lat=" << latDeg << ", lon=" << lonDeg
              << ", height=" << height << std::endl;
    ctx.check(latDeg > 36.8 && latDeg < 37.2 && lonDeg > 120.65 && lonDeg < 121.05,
              "dataset: placed origin is in Shanqiandian, Shandong (Nanzhuang)");
}

int main(int argc, char** argv)
{
    osg::ArgumentParser arguments = osgVerse::globalInitialize(
        argc, argv, osgVerse::defaultInitParameters(osgVerse::NoParameters));
    Test::Context ctx("tiles_metadata");
    ctx.parse(arguments);

    ctx.note("artifacts: " + ctx.outputDir());
    ctx.check(arguments.argc() <= 1, "all command line options are consumed");

    testMetadataParsing(ctx);
    testCoordinateTransforms(ctx);
    testReaderPlugin(ctx);
    testRealDataset(ctx);

    std::cout << (ctx.failures() == 0 ? "All tiles metadata checks passed.\n"
                                      : "Some tiles metadata checks failed.\n");
    return ctx.finish();
}
