/* UtilitiesAgent.cpp -- agent (AI automation) view & capture helpers, split from
   UtilitiesEx.cpp so the core utilities stay lean. It provides ScreenSnapshotCallback
   (framerate-independent GL read-back screenshots) and configureViewerForAgent()
   (head-less window size / camera / keystrokes / automatic quit driver). */
#include <osg/io_utils>
#include <osg/Version>
#include <osg/Geometry>
#include <osgDB/FileUtils>
#include <osgDB/FileNameUtils>
#include <osgDB/ReadFile>
#include <osgDB/WriteFile>
#include <osgViewer/GraphicsWindow>
#include <osgViewer/Viewer>
#include <osgGA/CameraManipulator>
#include <osgGA/EventQueue>
#include <iostream>
#include <iomanip>
#include <sstream>

#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STB_IMAGE_WRITE_STATIC  // keep the implementation file-local: other modules of the
                                // engine also embed stb_image_write in the same binary
#include "3rdparty/stb/stb_image_write.h"
#include "Global.h"
#include "Utilities.h"

using namespace osgVerse;

/************** ScreenSnapshotCallback **************/
ScreenSnapshotCallback::ScreenSnapshotCallback(bool c, int fps)
: _lastTime(0), _count(0), _capturing(c) { _image = new osg::Image; setCaptureFrequency(fps); }

namespace
{
    /** Write a captured RGBA screenshot with the bundled stb library. This avoids the libpng
        based osgdb_png plugin, which crashed (png_write_row reading an invalid buffer) for some
        images and is an extra runtime dependency for such a small feature */
    bool writeImageWithStb(const osg::Image& image, const std::string& file)
    {
        std::string ext = osgDB::getLowerCaseFileExtension(file);
        if (ext != "png" && ext != "jpg" && ext != "jpeg" &&
            ext != "bmp" && ext != "tga") return false;
        if (image.getDataType() != GL_UNSIGNED_BYTE || image.data() == NULL) return false;

        int w = image.s(), h = image.t();
        int comp = osg::Image::computeNumComponents(image.getPixelFormat());
        if (w < 1 || h < 1 || comp < 1 || comp > 4) return false;

        // stb expects the first row to be the top one
        const unsigned char* pixels = image.data();
        int rowStep = (int)image.getRowStepInBytes();
        osg::ref_ptr<osg::Image> flipped;
        if (image.getOrigin() == osg::Image::BOTTOM_LEFT)
        {
            flipped = new osg::Image(image, osg::CopyOp::DEEP_COPY_IMAGES);
            flipped->flipVertical();
            pixels = flipped->data(); rowStep = (int)flipped->getRowStepInBytes();
        }

        int r = 0;
        if (ext == "png") r = stbi_write_png(file.c_str(), w, h, comp, pixels, rowStep);
        else if (ext == "jpg" || ext == "jpeg")
            r = stbi_write_jpg(file.c_str(), w, h, comp, pixels, 90);
        else if (ext == "bmp") r = stbi_write_bmp(file.c_str(), w, h, comp, pixels);
        else if (ext == "tga") r = stbi_write_tga(file.c_str(), w, h, comp, pixels);
        return r != 0;
    }
}

void ScreenSnapshotCallback::flush(const std::string& prefix)
{
    if (_outputList.empty())
    {
        OSG_WARN << "[ScreenSnapshotCallback] Nothing to write: no frame has been captured yet "
                 << "(is the callback really attached to the drawn camera, and is capturing on?)"
                 << std::endl;
        return;
    }

    for (std::map<std::string, osg::ref_ptr<osg::Image>>::iterator it = _outputList.begin();
         it != _outputList.end(); ++it)
    {
        std::string file = prefix + it->first;
        bool ok = writeImageWithStb(*(it->second), file);  // stb first, no plugin required
        if (!ok) ok = osgDB::writeImageFile(*(it->second), file);
        if (ok)
            OSG_NOTICE << "[ScreenSnapshotCallback] Wrote " << file << std::endl;
        else
            OSG_WARN << "[ScreenSnapshotCallback] Failed to write " << file
                     << " (unsupported pixel format or extension?)" << std::endl;
    }
    _outputList.clear();
}

void ScreenSnapshotCallback::operator()(const osg::Camera & camera) const
{
    int width = 800, height = 600; if (!_capturing) return;
#if !defined(OSG_GLES1_AVAILABLE) && !defined(OSG_GLES2_AVAILABLE)
    glReadBuffer(GL_BACK);  // read from back buffer (gc must be double-buffered)
#endif
    const osg::GraphicsContext* gc = camera.getGraphicsContext();
    if (gc && gc->getTraits())
    {
        width = gc->getTraits()->width;
        height = gc->getTraits()->height;
    }

    osg::Timer_t t0 = osg::Timer::instance()->tick();
    if (_interval <= osg::Timer::instance()->delta_m(_lastTime, t0))
    {
        _image->readPixels(0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE);
        if (!_filePrefix.empty())
        {
            ScreenSnapshotCallback* nonconst = const_cast<ScreenSnapshotCallback*>(this);
            std::stringstream oss; oss << "_" << std::setw(4) << std::setfill('0') << _count;
            nonconst->_outputList[_filePrefix + oss.str() + ".png"] =
                static_cast<osg::Image*>(_image->clone(osg::CopyOp::DEEP_COPY_ALL));  // FIXME: write out in thread
        }
        _lastTime = t0; _count++;
    }
}

/************** Agent (AI) view & capture helper **************/
namespace
{
    /** The per-frame driver of the agent automation: it waits for the scene to settle, optionally
        sends a few key strokes, then enables the snapshot callback for one or more frames and
        finally quits the viewer. It lives in an event handler (instead of a plain draw callback)
        so that it is able to post synthetic key events to the same event queue the user would use,
        which is what makes it possible to toggle features (clustering on/off, shadows...) and see
        the difference in the captured images without editing the test case again */
    class AgentFrameHandler : public osgGA::GUIEventHandler
    {
    public:
        AgentFrameHandler(osgViewer::View* viewer, ScreenSnapshotCallback* cb,
                          int captureFrame, const std::vector<int>& keys, bool toQuit,
                          bool captureAll = false)
        :   _viewer(viewer), _callback(cb), _captureFrame(captureFrame), _keys(keys),
            _toQuit(toQuit), _frame(0), _keysSent(false), _capturing(false), _finished(false),
            _captureAll(captureAll) {}

        virtual bool handle(const osgGA::GUIEventAdapter& ea, osgGA::GUIActionAdapter& aa)
        {
            if (ea.getEventType() != osgGA::GUIEventAdapter::FRAME || _finished) return false;
            if (!_callback.valid()) return false; else _frame++;

            // Log the average frame rate of every completed block, so long automation runs
            // expose performance trends (e.g. paging slowdowns) that an overall average hides
            if (_frame % 120 == 0)
            {
                double now = ea.getTime();
                if (_lastBlockTime > 0.0)
                {
                    double fps = 120.0 / (now - _lastBlockTime);
                    osgViewer::ViewerBase* vb = dynamic_cast<osgViewer::ViewerBase*>(&aa);
                    unsigned int paged = 0;
                    osgViewer::View* v = dynamic_cast<osgViewer::View*>(&aa);
                    if (v && v->getDatabasePager())
                        paged = v->getDatabasePager()->getRequestsInProgress();
                    OSG_NOTICE << "[Agent] frames " << (_frame - 119) << "-" << _frame << ": fps = "
                               << std::fixed << std::setprecision(1) << fps
                               << (vb ? (vb->getThreadingModel() == osgViewer::ViewerBase::SingleThreaded ? " (st)" : " (mt)") : "")
                               << ", pager busy = " << paged << std::endl;
                }
                _lastBlockTime = now;
            }

            // Record every frame from frame 10 on (--agent-record), so inter-frame
            // differences can be measured during camera motion, not only at the final pose
            if (_captureAll)
            {
                if (_frame == 10 && !_capturing) { _callback->setCapturing(true); _capturing = true; }
                if (_frame >= _captureFrame + 4 && _capturing)
                {
                    _callback->setCapturing(false); _callback->flush(""); _finished = true;
                    OSG_NOTICE << "[Agent] Recorded frames saved as '" << _callback->getFilePrefix()
                               << "_<index>.png'" << std::endl;
                    if (_toQuit)
                    {
                        osgViewer::ViewerBase* vb = dynamic_cast<osgViewer::ViewerBase*>(&aa);
                        if (vb) vb->setDone(true);
                    }
                }
                return false;
            }

            // Keys are sent a couple of frames before the capture, so their effects (which may
            // need a frame each: state switching, buffer resizing, TAA history dropping...) are
            // fully applied to the image we are about to read
            if (_frame == _captureFrame && !_keysSent)
            {
                osgGA::EventQueue* eq = _viewer.valid() ? _viewer->getEventQueue() : NULL;
                if (eq)
                {
                    for (size_t i = 0; i < _keys.size(); ++i)
                    { eq->keyPress(_keys[i]); eq->keyRelease(_keys[i]); }
                }
                _keysSent = true;
            }

            if (_frame == _captureFrame + 2 && !_capturing)
            { _callback->setCapturing(true); _capturing = true; }
            else if (_capturing && _frame >= _captureFrame + 4)
            {
                _callback->setCapturing(false); _callback->flush("");
                _finished = true;
                OSG_NOTICE << "[Agent] Snapshot saved as '" << _callback->getFilePrefix()
                           << "_<index>.png'" << std::endl;
                if (_toQuit)
                {
                    osgViewer::ViewerBase* vb =
                        dynamic_cast<osgViewer::ViewerBase*>(&aa);
                    if (vb) vb->setDone(true);
                }
            }
            return false;
        }

    protected:
        osg::observer_ptr<osgViewer::View> _viewer;
        osg::observer_ptr<ScreenSnapshotCallback> _callback;
        std::vector<int> _keys;
        int _captureFrame, _frame;
        bool _toQuit, _keysSent, _capturing, _finished;
        bool _captureAll;
        double _lastBlockTime = 0.0;
    };

    // Per-frame camera orbit for dynamic testing (--agent-orbit DEG):
    // the eye rotates around the center about the world Z axis, DEG degrees per frame, between
    // frames 30 and 130, and stays still afterwards (a "settle" window follows the motion)
    class AgentOrbitHandler : public osgGA::GUIEventHandler
    {
    public:
        AgentOrbitHandler(osgViewer::View* viewer, const osg::Vec3d& eye, const osg::Vec3d& center,
                          const osg::Vec3d& up, double degPerFrame)
        :   _viewer(viewer), _center(center), _up(up), _deg(degPerFrame), _angle(0.0)
        {
            osg::Vec3d r = eye - center;
            _radius = r.length();
            _startAzimuth = osg::PI_2;
            if (r.x() != 0.0 || r.y() != 0.0) _startAzimuth = atan2(r.y(), r.x());
            _startZ = r.z();
        }

        virtual bool handle(const osgGA::GUIEventAdapter& ea, osgGA::GUIActionAdapter&)
        {
            if (ea.getEventType() != osgGA::GUIEventAdapter::FRAME) return false;
            _frame++;
            if (_frame < 30 || _frame >= 130 || !_viewer.valid()) return false;
            _angle += _deg;
            double a = (_startAzimuth + _angle * osg::PI / 180.0);
            osg::Vec3d eye(_center.x() + _radius * cos(a), _center.y() + _radius * sin(a),
                           _center.z() + _startZ);
            if (_viewer->getCamera())
                _viewer->getCamera()->setViewMatrix(osg::Matrixd::lookAt(eye, _center, _up));
            return false;
        }

    protected:
        osg::observer_ptr<osgViewer::View> _viewer;
        osg::Vec3d _center, _up;
        double _deg, _angle, _radius, _startAzimuth, _startZ;
        int _frame = 0;
    };
}

bool osgVerse::configureViewerForAgent(osg::ArgumentParser& arguments, osgViewer::View* viewer)
{
    // Parse (and always consume) all agent options, even when the mode is not enabled, so that
    // they never leak into osgDB::readNodeFiles() and get mistaken for file names
    bool enabled = arguments.read("--agent") || arguments.read("--ai");
    int frames = 60, fps = 0, winW = 0, winH = 0;
    std::string output = "agent_snapshot", keyString;
    osg::Vec3 eye(0.0f, 0.0f, 0.0f), center(0.0f, 0.0f, 0.0f), up(0.0f, 0.0f, 1.0f);
    bool hasEye = arguments.read("--agent-eye", eye.x(), eye.y(), eye.z());
    if (arguments.read("--agent-center", center.x(), center.y(), center.z())) hasEye = true;
    arguments.read("--agent-up", up.x(), up.y(), up.z());
    arguments.read("--agent-frames", frames);
    arguments.read("--agent-output", output);
    arguments.read("--agent-fps", fps);
    arguments.read("--agent-size", winW, winH);
    arguments.read("--agent-keys", keyString);
    double orbitDeg = 0.0;
    arguments.read("--agent-orbit", orbitDeg);  // dynamic camera motion for testing
    bool keep = arguments.read("--agent-keep");
    if (!enabled || viewer == NULL) return false;
    if (frames < 1) frames = 1;

    // 1) Window size. It is best applied before realize(); after that the resize is forwarded to
    // the graphics window (when there is one), but a not-yet-created context simply keeps it
    if (winW > 0 && winH > 0)
    {
        osg::GraphicsContext* gc = viewer->getCamera() ? viewer->getCamera()->getGraphicsContext() : NULL;
        osgViewer::GraphicsWindow* gw = dynamic_cast<osgViewer::GraphicsWindow*>(gc);
        if (gw) { gw->setWindowRectangle(0, 0, winW, winH); gw->resized(0, 0, winW, winH); }
        if (viewer->getCamera()) viewer->getCamera()->setViewport(new osg::Viewport(0, 0, winW, winH));
    }

    // 2) Initial view. The manipulator is preferred so that a later user interaction starts from
    // the same place; without one the camera view matrix is set directly
    if (hasEye && viewer->getCamera())
    {
        osg::Matrixd lookAt = osg::Matrixd::lookAt(eye, center, up);
        osgGA::CameraManipulator* manip = viewer->getCameraManipulator();
        if (manip) manip->setByInverseMatrix(lookAt);
        else viewer->getCamera()->setViewMatrix(lookAt);

        // Orbit based manipulators keep their own distance and recompute the eye position from
        // it every frame, so the requested eye would be silently replaced by "center + distance
        // along the view direction". Drop the manipulator in automation mode so that the
        // --agent-eye value is honored exactly (a later user interaction is not expected here).
        viewer->setCameraManipulator(NULL);
        viewer->getCamera()->setViewMatrix(lookAt);
        // Viewer::realize() installs a default TrackballManipulator when there is none and the
        // camera still accepts event focus, which would re-home the camera and silently ignore
        // the requested --agent-eye. No user interaction is expected in automation mode.
        viewer->getCamera()->setAllowEventFocus(false);
    }

    // 3) Snapshot callback. It has to be attached to the camera which really draws the image on
    // screen: when a pipeline is in use the main camera is detached (setGraphicsContext(NULL))
    // and one of its slaves (the forward pass, or the last stage) owns the window. The last
    // slave with a graphics context is therefore preferred, and the main camera is the fallback
    // for a plain viewer
    osg::ref_ptr<ScreenSnapshotCallback> callback = new ScreenSnapshotCallback(false, fps);
    callback->setFilePrefix(output);
    osg::Camera* shotCamera = viewer->getCamera();
    for (unsigned int i = viewer->getNumSlaves(); i > 0; --i)
    {
        osg::View::Slave& slave = viewer->getSlave(i - 1);
        if (slave._camera.valid() && slave._camera->getGraphicsContext())
        { shotCamera = slave._camera.get(); break; }
    }

    if (shotCamera)
    {
        osg::Camera::DrawCallback* existing = shotCamera->getFinalDrawCallback();
        callback->setup(shotCamera, FINAL_DRAW);
        if (existing != NULL && existing != callback.get() &&
            dynamic_cast<CameraDrawCallback*>(existing) == NULL)
        {
            OSG_WARN << "[Agent] The camera <" << shotCamera->getName()
                     << "> already has a final draw callback (" << existing->className()
                     << "), which is not an osgVerse CameraDrawCallback: the screenshot callback "
                     << "can not be chained and screenshots may fail." << std::endl;
        }
        OSG_NOTICE << "[Agent] Screenshot attached to camera <" << shotCamera->getName()
                   << ">" << std::endl;
    }

    // 4) Keys to press before the capture: single characters ("c") or numeric key codes ("99")
    std::vector<int> keys;
    if (!keyString.empty())
    {
        std::vector<std::string> tokens; StringAuxiliary::split(keyString, tokens, ',');
        for (size_t i = 0; i < tokens.size(); ++i)
        {
            if (tokens[i].empty()) continue;
            if (tokens[i].size() == 1) keys.push_back((int)tokens[i][0]);
            else keys.push_back((int)atoi(tokens[i].c_str()));
        }
    }

    // 5) Automation driver
    bool record = arguments.read("--agent-record");  // per-frame recording for delta analysis
    viewer->addEventHandler(new AgentFrameHandler(viewer, callback.get(), frames, keys, !keep, record));
    if (orbitDeg != 0.0 && hasEye)
        viewer->addEventHandler(new AgentOrbitHandler(viewer, eye, center, up, orbitDeg));
    OSG_NOTICE << "[Agent] Automation enabled: capture after " << frames << " frame(s) as '"
               << output << "_<index>.png'" << (keep ? " (window kept open)" : ", then quit")
               << std::endl;
    return true;
}
