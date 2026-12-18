#ifndef OSGVERSE_UNITY_SCENE_LOADER_H
#define OSGVERSE_UNITY_SCENE_LOADER_H

#include <osg/Node>
#include <osg/ref_ptr>
#include <string>

namespace osgVerse
{
namespace Unity
{
    struct LoadOptions
    {
        std::string asset;        // scene/prefab path or GUID inside the package/project
        std::string projectRoot;  // optional Unity project root (folder containing Assets/)
        bool debug;               // print loader diagnostics

        LoadOptions() : debug(false) {}
    };

    /** Load a Unity scene/prefab from a .unitypackage or from an extracted Unity project file. */
    osg::ref_ptr<osg::Node> loadUnityFile(const std::string& file, const LoadOptions& options,
                                          std::string& error);
}
}

#endif
