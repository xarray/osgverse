#ifndef MANA_WASM_SHARED_GAUSSIANSCENE_HPP
#define MANA_WASM_SHARED_GAUSSIANSCENE_HPP

#include <string>

#include <osg/Group>
#include <osgDB/Options>
#include <osgDB/ReadFile>
#include <osgDB/Registry>
#include <osgGA/StateSetManipulator>
#include <osgGA/TrackballManipulator>
#include <osgViewer/Viewer>
#include <osgViewer/ViewerEventHandlers>

#include <modeling/GaussianGeometry.h>
#include <pipeline/Utilities.h>
#include <readerwriter/Utilities.h>
#include "DemoCommon.h"

namespace wasm_demo
{
    /** Load the preloaded Gaussian splat scene and configure the viewer (sorter,
        pre-draw callback, event handlers). The caller only has to create the
        graphics context/window and run the frame loop. Returns NULL on failure. */
    inline osg::ref_ptr<osg::Group> setupGaussianScene(osgViewer::Viewer* viewer,
                                                       const char* tag = "GaussianWASM")
    {
        osgDB::Registry::instance()->addFileExtensionAlias("splat", "verse_3dgs");

        std::string modelFile = ::BASE_DIR + "/models/3dgs_parrot.splat";
        osg::ref_ptr<osgDB::Options> options = new osgDB::Options("RenderMethod=TEX2D");
        osg::ref_ptr<osg::Node> scene = osgDB::readNodeFile(modelFile, options.get());
        if (!scene)
        {
            reportSceneStatus(tag, ("Unable to load " + modelFile).c_str(), false);
            return NULL;
        }

        osgVerse::GlobalReadFileCallback* callback = osgVerse::getGlobalFileCallback();
        osgVerse::GaussianSorter* sorter = (callback && callback->getGaussian()) ?
            static_cast<osgVerse::GaussianSorter*>(callback->getGaussian()->sorterBase.get()) : NULL;
        if (!sorter)
        {
            reportSceneStatus(tag, "The global Gaussian sorter is unavailable", false);
            return NULL;
        }

        scene->setCullCallback(osgVerse::GaussianGeometry::createUniformCallback());
        osg::ref_ptr<osg::Group> root = new osg::Group;
        root->addChild(scene.get());

        viewer->getCamera()->setClearColor(osg::Vec4(0.055f, 0.065f, 0.09f, 1.0f));
        viewer->getCamera()->setPreDrawCallback(new osgVerse::GaussianSortCallback(sorter));
        viewer->addEventHandler(new osgViewer::StatsHandler);
        viewer->addEventHandler(new osgGA::StateSetManipulator(
            viewer->getCamera()->getOrCreateStateSet()));
        viewer->addEventHandler(new DemoStatusHandler);
        viewer->setCameraManipulator(new osgGA::TrackballManipulator);
        viewer->setThreadingModel(osgViewer::Viewer::SingleThreaded);
        viewer->setSceneData(root.get());

        reportSceneStatus(tag, "Parrot loaded - TEX2D instancing", true);
        return root;
    }
}

#endif
