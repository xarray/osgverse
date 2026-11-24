#include <osg/Version>
#include <osg/TriangleIndexFunctor>
#include <osgDB/ObjectWrapper>
#include <osgDB/InputStream>
#include <osgDB/OutputStream>
#include <readerwriter/DracoProcessor.h>
#include "../Export.h"
#include <mutex>
using namespace osgVerse;

struct GeometryFinishedObjectReadCallback : public osgDB::FinishedObjectReadCallback
{
    virtual void objectRead(osgDB::InputStream&, osg::Object& obj)
    {
        osg::Geometry& geometry = static_cast<osg::Geometry&>(obj);
        if (!geometry.getUseVertexBufferObjects())
        {
            geometry.setUseDisplayList(false);
            geometry.setUseVertexBufferObjects(true);
        }
    }
};

static std::map<int, int> g_meshOptParameters;
static std::mutex g_meshOptMutex;

namespace osgVerse
{
    OSGVERSE_WRAPPERS_EXPORT void setEncodingMeshOptFlag(EncodingMeshOptFlag flag, int value)
    { g_meshOptMutex.lock(); g_meshOptParameters[(int)flag] = value; g_meshOptMutex.unlock(); }
}

static bool checkCompressedData(const osgVerse::MeshOptGeometry& geom)
{ return true; }

static bool readCompressedData(osgDB::InputStream& is, osgVerse::MeshOptGeometry& geom)
{
    unsigned int dataSize = 0; is >> dataSize;
    if (dataSize == 0) return true;

    std::vector<char> data(dataSize);
    is.readCharArray(&data[0], dataSize);

    MeshOptimizer mo;
    std::stringstream ss(std::ios::in | std::ios::out | std::ios::binary);
    ss.write(&data[0], dataSize);
    return mo.decodeData(ss, &geom);
}

static bool writeCompressedData(osgDB::OutputStream& os, const osgVerse::MeshOptGeometry& geom)
{
    MeshOptimizer mo; g_meshOptMutex.lock();
    for (std::map<int, int>::iterator itr = g_meshOptParameters.begin();
         itr != g_meshOptParameters.end(); ++itr)
    {
        if (itr->first == 0) mo.setEncodeLevel(itr->second);
        else if (itr->first == 1) mo.setEncodeVersion(itr->second);
    }
    g_meshOptMutex.unlock();

    std::stringstream ss(std::ios::in | std::ios::out | std::ios::binary);
    if (mo.encodeData(ss, (osg::Geometry*)&geom))
    {
        std::string data = ss.str();
        unsigned int dataSize = data.size();
        os << dataSize; if (dataSize == 0) return true;
        os.writeCharArray(&data[0], dataSize); return true;
    }
    return false;
}

#if OSG_VERSION_GREATER_THAN(3, 4, 1)
REGISTER_OBJECT_WRAPPER(MeshOptGeometry,
                        new osgVerse::MeshOptGeometry,
                        osgVerse::MeshOptGeometry,  // ignore osg::Geometry to NOT serialize vertices and primitives
                        "osg::Object osg::Node osg::Drawable osgVerse::MeshOptGeometry")
{
    {
        UPDATE_TO_VERSION_SCOPED(154)
            ADDED_ASSOCIATE("osg::Node")
    }
    ADD_USER_SERIALIZER(CompressedData);
    wrapper->addFinishedObjectReadCallback(new GeometryFinishedObjectReadCallback());
}
#else
REGISTER_OBJECT_WRAPPER(MeshOptGeometry,
                        new osgVerse::MeshOptGeometry,
                        osgVerse::MeshOptGeometry,  // ignore osg::Geometry to NOT serialize vertices and primitives
                        "osg::Object osg::Drawable osgVerse::MeshOptGeometry")
{
    ADD_USER_SERIALIZER(CompressedData);
    wrapper->addFinishedObjectReadCallback(new GeometryFinishedObjectReadCallback());
}
#endif
