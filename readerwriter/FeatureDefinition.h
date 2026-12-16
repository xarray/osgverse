#ifndef MANA_READERWRITER_FEATUREDEFINITION_HPP
#define MANA_READERWRITER_FEATUREDEFINITION_HPP

#include <osg/Geometry>
#include <osg/BoundingBox>
#include <osg/Node>
#include <string>
#include "Export.h"

namespace osgDB { class Options; }

namespace osgVerse
{
    class Drawer2D;
    struct DrawerStyleData;

    class Feature : public osg::Object
    {
    public:
        Feature(GLenum t = GL_NONE, osg::Object* parent = NULL)
            : _parent(parent), _type(t) { if (parent) parent->setUserData(this); }
        Feature(const Feature& f, const osg::CopyOp& copyop = osg::CopyOp::SHALLOW_COPY)
            : osg::Object(f, copyop), _ptList(f._ptList), _parent(f._parent), _bound(f._bound), _type(f._type) {}
        META_Object(osgVerse, Feature)

        void addPoints(osg::Vec3Array* va, bool atFirst = false)
        {
            if (!va) return; if (atFirst) _ptList.insert(_ptList.begin(), va); else _ptList.push_back(va);
            for (size_t i = 0; i < va->size(); ++i) _bound.expandBy((*va)[i]);
        }

        void addPoint(const osg::Vec3& pt, unsigned int index = 0)
        {
            if (_ptList.size() <= index) _ptList.resize(index + 1);
            osg::Vec3Array* va = _ptList[index].get();
            if (!va) { va = new osg::Vec3Array; _ptList[index] = va; }
            va->push_back(pt); _bound.expandBy(pt);
        }

        void removePoints(unsigned int i) { if (i < _ptList.size()) _ptList.erase(_ptList.begin() + i); }
        void clearAllPoints() { _ptList.clear(); }

        osg::Vec3Array* getPoints(unsigned int i = 0) { return (i < _ptList.size()) ? _ptList[i].get() : NULL; }
        const osg::Vec3Array* getPoints(unsigned int i = 0) const { return (i < _ptList.size()) ? _ptList[i].get() : NULL; }

        std::vector<osg::ref_ptr<osg::Vec3Array>>& getPointList() { return _ptList; }
        const std::vector<osg::ref_ptr<osg::Vec3Array>>& getPointList() const { return _ptList; }

        osg::Object* getParent() { return _parent; }
        const osg::Object* getParent() const { return _parent; }

        void resetBound() { _bound = osg::BoundingBox(); }
        const osg::BoundingBox& getBound() const { return _bound; }

        void setType(GLenum t) { _type = t; }
        GLenum getType() const { return _type; }

    protected:
        std::vector<osg::ref_ptr<osg::Vec3Array>> _ptList;
        osg::Object* _parent;
        osg::BoundingBox _bound;
        GLenum _type;  // GL_POINTS, GL_LINES, GL_LINE_STRIP, GL_LINE_LOOP, GL_POLYGON
    };

    struct FeatureCollection : public osg::Object
    {
        std::vector<osg::ref_ptr<Feature>> features; osg::BoundingBox bound;
        void push_back(Feature* feature) { features.push_back(feature); bound.expandBy(feature->getBound()); }

        FeatureCollection() : osg::Object() {}
        FeatureCollection(const FeatureCollection& f, const osg::CopyOp& copyop = osg::CopyOp::SHALLOW_COPY)
        :   osg::Object(f, copyop), features(f.features), bound(f.bound) {}
        META_Object(osgVerse, FeatureCollection)
    };

    /** Render the feature on a 2D drawer image */
    OSGVERSE_RW_EXPORT void drawFeatureToImage(Feature& f, Drawer2D* drawer, const osg::Vec2& offset = osg::Vec2(),
                                               const osg::Vec2& scale = osg::Vec2(1.0f, 1.0f), DrawerStyleData* style = NULL);

    /** Add the feature to an existing geometry */
    OSGVERSE_RW_EXPORT void addFeatureToGeometry(Feature& f, osg::Geometry* geom, bool asNewPrimitiveSet,
                                                 const osg::Vec4& color = osg::Vec4(1.0f, 1.0f, 1.0f, 1.0f));

    /** Whether the "ECEF" (or "ConvertToECEF") plugin option is enabled in 'options' */
    OSGVERSE_RW_EXPORT bool isFeatureECEFOption(const osgDB::Options* options);

    /** Detect a canonical CRS string (EPSG:xxxx) from WKT; returns empty if unknown */
    OSGVERSE_RW_EXPORT std::string detectFeatureCRSFromWKT(const std::string& wkt);

    /** Convert output geometry vertices from source CRS to ECEF (WGS84, EPSG:4978).
        'crs' is a CRS description such as "EPSG:4326", "EPSG:3857", "EPSG:32633",
        "WGS84LatLon" or a WKT string; an empty or unrecognized geographic value defaults
        to WGS84 longitude/latitude degrees (x=longitude, y=latitude). Local/tile CRS and
        unsupported projected CRS are skipped (returns false). Supported inputs:
        - WGS84 geographic degrees (x=lon, y=lat or x=lat, y=lon when CRS explicitly says so)
        - Web Mercator metres (x=easting, y=northing)
        - UTM (EPSG:326xx north / EPSG:327xx south) */
    OSGVERSE_RW_EXPORT bool convertGeometryToECEF(osg::Geometry& geom, const std::string& crs = "");

    /** Same as convertGeometryToECEF() for every geometry under 'node' */
    OSGVERSE_RW_EXPORT bool convertNodeToECEF(osg::Node& node, const std::string& crs = "");
}

#endif
