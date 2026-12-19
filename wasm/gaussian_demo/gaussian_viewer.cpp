#include <SDL.h>
#include <emscripten.h>
#include <emscripten/html5.h>
#include <osg/io_utils>
#include <osg/MatrixTransform>
#include <osgDB/ReadFile>
#include <osgDB/Registry>
#include <osgGA/StateSetManipulator>
#include <osgGA/TrackballManipulator>
#include <osgViewer/Viewer>
#include <osgViewer/ViewerEventHandlers>
#include <modeling/GaussianGeometry.h>
#include <pipeline/Utilities.h>
#include <readerwriter/Utilities.h>
#include <wrappers/Export.h>

USE_OSG_PLUGINS()
USE_VERSE_PLUGINS()
USE_VERSE_WRAPPERS()
USE_GRAPICSWINDOW_IMPLEMENTATION(SDL)

osg::ref_ptr<osgViewer::Viewer> g_viewer;
void loop() { g_viewer->frame(); }

namespace
{
    void reportSceneStatus(const char* text, bool loaded)
    {
        EM_ASM({
            const message = UTF8ToString($0);
            if (typeof window.osgVerseSetStatus === 'function') window.osgVerseSetStatus(message);
            const status = document.getElementById('status');
            if (status) status.textContent = message;
            window.osgVerseSceneLoaded = $1 !== 0;
            window.osgVerseFrames = 0;
            console.log('[GaussianWASM] ' + message);
        }, text, loaded ? 1 : 0);
    }

    class DemoStatusHandler : public osgGA::GUIEventHandler
    {
    public:
        DemoStatusHandler() : _frames(0) {}

        virtual bool handle(const osgGA::GUIEventAdapter& ea, osgGA::GUIActionAdapter&)
        {
            if (ea.getEventType() != osgGA::GUIEventAdapter::FRAME) return false;
            ++_frames;
            if (_frames == 1 || _frames == 5 || _frames == 30 || (_frames % 60) == 0)
            {
                EM_ASM({
                    window.osgVerseFrames = $0;
                    if ($0 >= 5)
                    {
                        window.osgVerseDemoReady = true;
                        if (window.osgVerseSceneLoaded && typeof window.osgVerseSetStatus === 'function')
                            window.osgVerseSetStatus(window.osgVerseLoadedMessage);
                    }
                }, _frames);
            }
            return false;
        }

    protected:
        int _frames;
    };
}

int main(int argc, char** argv)
{
    osgVerse::globalInitialize(argc, argv, osgVerse::defaultInitParameters());
    osg::setNotifyHandler(new osgVerse::ConsoleHandler);
    osgVerse::updateOsgBinaryWrappers();
    osgDB::Registry::instance()->addFileExtensionAlias("splat", "verse_3dgs");

    osg::ref_ptr<osgDB::Options> options = new osgDB::Options("RenderMethod=TEX2D");
    osg::ref_ptr<osg::Node> scene = osgDB::readNodeFile(
        "assets/models/3dgs_parrot.splat", options.get());
    if (!scene)
    {
        reportSceneStatus("Unable to load assets/models/3dgs_parrot.splat", false);
        return 1;
    }

    osgVerse::GaussianSorter* sorter = static_cast<osgVerse::GaussianSorter*>(
        osgVerse::getGlobalFileCallback()->getGaussian()->sorterBase.get());
    if (!sorter)
    {
        reportSceneStatus("The global Gaussian sorter is unavailable", false);
        return 1;
    }

    scene->setCullCallback(osgVerse::GaussianGeometry::createUniformCallback());
    osg::ref_ptr<osg::Group> root = new osg::Group;
    root->addChild(scene.get());

    g_viewer = new osgViewer::Viewer;
    g_viewer->getCamera()->setClearColor(osg::Vec4(0.055f, 0.065f, 0.09f, 1.0f));
    g_viewer->getCamera()->setPreDrawCallback(new osgVerse::GaussianSortCallback(sorter));
    g_viewer->addEventHandler(new osgViewer::StatsHandler);
    g_viewer->addEventHandler(new osgGA::StateSetManipulator(
        g_viewer->getCamera()->getOrCreateStateSet()));
    g_viewer->addEventHandler(new DemoStatusHandler);
    g_viewer->setCameraManipulator(new osgGA::TrackballManipulator);
    g_viewer->setThreadingModel(osgViewer::Viewer::SingleThreaded);
    g_viewer->setSceneData(root.get());

    osg::ref_ptr<osg::GraphicsContext::Traits> traits = new osg::GraphicsContext::Traits;
    traits->x = 0; traits->y = 0; traits->width = 960; traits->height = 640;
    traits->alpha = 0; traits->depth = 24; traits->stencil = 0;
    traits->windowDecoration = true; traits->doubleBuffer = true;
    traits->readDISPLAY(); traits->setUndefinedScreenDetailsToDefaultScreen();
    traits->windowingSystemPreference = "SDL";

    osg::ref_ptr<osg::GraphicsContext> gc = osg::GraphicsContext::createGraphicsContext(traits.get());
    if (!gc.valid())
    {
        reportSceneStatus("Unable to create the WebGL graphics context", false);
        return 1;
    }

    g_viewer->getCamera()->setGraphicsContext(gc.get());
    g_viewer->getCamera()->setViewport(0, 0, traits->width, traits->height);
    g_viewer->getCamera()->setDrawBuffer(GL_BACK);
    g_viewer->getCamera()->setReadBuffer(GL_BACK);
    g_viewer->home();
    reportSceneStatus("Parrot loaded - TEX2D instancing", true);

    atexit(SDL_Quit);
    emscripten_set_main_loop(loop, -1, 0);
    return 0;
}
