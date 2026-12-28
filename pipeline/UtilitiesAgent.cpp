/* UtilitiesAgent.cpp -- agent (AI automation) view & capture helpers, split from
   UtilitiesEx.cpp so the core utilities stay lean. It provides ScreenSnapshotCallback
   (framerate-independent GL read-back screenshots) and configureViewerForAgent()
   (head-less window size / camera / keystrokes / automatic quit driver).

   The pieces are deliberately separable for machine driven development and testing:
   parseAgentOptions() only consumes the command line, applyAgentOptions() wires the viewer, and
   AgentRunState / getAgentExitCode() / writeAgentReport() let a caller (ctest, CI or an AI agent)
   find out what really happened without scraping the log. */
#include <osg/io_utils>
#include <osg/Version>
#include <osg/Geometry>
#include <osg/Viewport>
#include <osgDB/FileUtils>
#include <osgDB/FileNameUtils>
#include <osgDB/ReadFile>
#include <osgDB/WriteFile>
#include <osgViewer/GraphicsWindow>
#include <osgViewer/Viewer>
#include <osgGA/CameraManipulator>
#include <osgGA/EventQueue>
#include <algorithm>
#include <cstdlib>
#include <fstream>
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
: _failedCount(0), _lastTime(0), _count(0), _capturing(c)
{ _image = new osg::Image; setCaptureFrequency(fps); }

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
        {
            _writtenFiles.push_back(file);
            OSG_NOTICE << "[ScreenSnapshotCallback] Wrote " << file << std::endl;
        }
        else
        {
            ++_failedCount;
            OSG_WARN << "[ScreenSnapshotCallback] Failed to write " << file
                     << " (unsupported pixel format or extension?)" << std::endl;
        }
    }
    _outputList.clear();
}

void ScreenSnapshotCallback::operator()(const osg::Camera & camera) const
{
    if (!_capturing) return;

    // Read the camera viewport, not the window: with --agent-size the viewport is exactly what was
    // asked for, while the window may still be the desktop default (or DPI scaled), which used to
    // produce a full-window image with the wanted picture in a small corner
    int x = 0, y = 0, width = 800, height = 600;
    const osg::Viewport* viewport = camera.getViewport();
    if (viewport && viewport->width() >= 1.0 && viewport->height() >= 1.0)
    {
        x = (int)viewport->x(); y = (int)viewport->y();
        width = (int)viewport->width(); height = (int)viewport->height();
    }
    else
    {
        const osg::GraphicsContext* gc = camera.getGraphicsContext();
        if (gc && gc->getTraits()) { width = gc->getTraits()->width; height = gc->getTraits()->height; }
    }
#if !defined(OSG_GLES1_AVAILABLE) && !defined(OSG_GLES2_AVAILABLE)
    glReadBuffer(GL_BACK);  // read from back buffer (gc must be double-buffered)
#endif
    osg::Timer_t t0 = osg::Timer::instance()->tick();
    if (_interval <= osg::Timer::instance()->delta_m(_lastTime, t0))
    {
        _image->readPixels(x, y, width, height, GL_RGBA, GL_UNSIGNED_BYTE);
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

/************** Agent options & run state **************/
AgentOptions::AgentOptions()
:   enabled(false), keepOpen(false), record(false), frames(60), fps(0), width(0), height(0),
    timeoutSeconds(0), orbitDeg(0.0), hasEye(false),
    eye(0.0f, 0.0f, 0.0f), center(0.0f, 0.0f, 0.0f), up(0.0f, 0.0f, 1.0f)
{
}

AgentRunState::AgentRunState()
:   enabled(false), captureRequested(false), captureDone(false), timedOut(false),
    framesRendered(0), failedSnapshots(0), seconds(0.0), exitReason("not-enabled")
{
}

bool AgentRunState::succeeded() const { return captureDone && failedSnapshots == 0; }

AgentRunState& osgVerse::getAgentRunState()
{
    static AgentRunState s_state;
    return s_state;
}

namespace
{
    std::string trimString(const std::string& s)
    {
        std::string::size_type b = s.find_first_not_of(" \t\r\n");
        if (b == std::string::npos) return std::string();
        std::string::size_type e = s.find_last_not_of(" \t\r\n");
        return s.substr(b, e - b + 1);
    }

    /** "c,s,99" -> { 'c', 's', 99 }; single characters are taken as key codes directly, longer
        tokens as numbers, which is what the event queue expects */
    void parseKeyList(const std::string& keys, std::vector<int>& out)
    {
        if (keys.empty()) return;
        std::vector<std::string> tokens; StringAuxiliary::split(keys, tokens, ',');
        for (size_t i = 0; i < tokens.size(); ++i)
        {
            std::string token = trimString(tokens[i]);
            if (token.empty()) continue;
            if (token.size() == 1) out.push_back((int)token[0]);
            else out.push_back((int)atoi(token.c_str()));
        }
    }

    std::string escapeJson(const std::string& s)
    {
        std::string r;
        for (size_t i = 0; i < s.size(); ++i)
        {
            char c = s[i];
            if (c == '"' || c == '\\') { r += '\\'; r += c; }
            else if (c == '\n') r += "\\n";
            else if (c == '\r') r += "\\r";
            else if (c == '\t') r += "\\t";
            else r += c;
        }
        return r;
    }
}

AgentOptions osgVerse::parseAgentOptions(osg::ArgumentParser& arguments)
{
    // Parse (and always consume) all agent options, even when the mode is not enabled, so that
    // they never leak into osgDB::readNodeFiles() and get mistaken for file names
    AgentOptions opts;
    opts.enabled = arguments.read("--agent") || arguments.read("--ai");
    opts.hasEye = arguments.read("--agent-eye", opts.eye.x(), opts.eye.y(), opts.eye.z());
    if (arguments.read("--agent-center", opts.center.x(), opts.center.y(), opts.center.z()))
        opts.hasEye = true;
    arguments.read("--agent-up", opts.up.x(), opts.up.y(), opts.up.z());
    arguments.read("--agent-frames", opts.frames);
    arguments.read("--agent-output", opts.output);
    arguments.read("--agent-fps", opts.fps);
    arguments.read("--agent-size", opts.width, opts.height);
    arguments.read("--agent-keys", opts.keys);
    arguments.read("--agent-orbit", opts.orbitDeg);
    arguments.read("--agent-timeout", opts.timeoutSeconds);
    arguments.read("--agent-report", opts.report);
    opts.keepOpen = arguments.read("--agent-keep");
    opts.record = arguments.read("--agent-record");  // per-frame recording for delta analysis

    // Multi-shot mode: "60:c;120:e" -> shot 1 at frame 60 pressing 'c', shot 2 at frame 120
    // pressing 'e'. Both images come from the same process, so an A/B difference can only come
    // from the toggled feature, not from a different run/cache/window state.
    std::string shotString;
    if (arguments.read("--agent-shots", shotString))
    {
        std::vector<std::string> groups; StringAuxiliary::split(shotString, groups, ';');
        int index = 0;
        for (size_t i = 0; i < groups.size(); ++i)
        {
            std::string group = trimString(groups[i]);
            if (group.empty()) continue;

            AgentShot shot; shot.frame = 0;
            std::string::size_type colon = group.find(':');
            shot.frame = atoi((colon == std::string::npos ? group : group.substr(0, colon)).c_str());
            if (colon != std::string::npos) parseKeyList(group.substr(colon + 1), shot.keys);

            std::stringstream oss; oss << "shot" << (++index);
            shot.name = oss.str();
            opts.shots.push_back(shot);
        }
    }

    if (opts.frames < 1) opts.frames = 1;
    if (opts.shots.empty())
    {
        AgentShot shot; shot.frame = opts.frames;
        parseKeyList(opts.keys, shot.keys);
        opts.shots.push_back(shot);  // the classic single-shot mode
    }
    else
    {
        int last = 0;
        for (size_t i = 0; i < opts.shots.size(); ++i) last = std::max(last, opts.shots[i].frame);
        if (last + 4 > opts.frames) opts.frames = last + 4;
    }
    return opts;
}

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
                          const AgentOptions& options)
        :   _viewer(viewer), _callback(cb), _options(options), _frame(0), _shotIndex(0),
            _shotStart(0), _keysSent(false), _capturing(false), _finished(false),
            _startTime(-1.0), _lastBlockTime(0.0) {}

        virtual bool handle(const osgGA::GUIEventAdapter& ea, osgGA::GUIActionAdapter& aa)
        {
            if (ea.getEventType() != osgGA::GUIEventAdapter::FRAME || _finished) return false;
            if (!_callback.valid()) return false;

            AgentRunState& state = getAgentRunState();
            _frame++; state.framesRendered = _frame;
            if (_startTime < 0.0) _startTime = ea.getTime();
            state.seconds = ea.getTime() - _startTime;

            // The window does not exist before realize(), so --agent-size can only be applied
            // here. It has to be done for real: the pipelines draw into their own cameras whose
            // viewports follow the window, so setting a viewport before realize() was silently
            // overwritten and left a full desktop sized screenshot behind
            if (_frame == 1) applyRequestedSize(&aa);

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

            // A wall-clock limit makes a hung automation run fail instead of blocking CI forever
            if (_options.timeoutSeconds > 0 && state.seconds > _options.timeoutSeconds)
            {
                state.timedOut = true;
                OSG_WARN << "[Agent] Timeout after " << std::fixed << std::setprecision(1)
                         << state.seconds << "s (" << _options.timeoutSeconds
                         << "s allowed), quitting" << std::endl;
                finish("timeout", &aa);
                return false;
            }

            // Record every frame from frame 10 on (--agent-record), so inter-frame
            // differences can be measured during camera motion, not only at the final pose
            if (_options.record)
            {
                if (_frame == 10 && !_capturing)
                { _callback->setFilePrefix(_options.output); _callback->setCapturing(true); _capturing = true; }
                if (_frame >= _options.frames + 4 && _capturing)
                {
                    _callback->setCapturing(false); _callback->flush(""); collectFiles();
                    OSG_NOTICE << "[Agent] Recorded frames saved as '" << _options.output
                               << "_<index>.png'" << std::endl;
                    finish("completed", &aa);
                }
                return false;
            }

            const std::vector<AgentShot>& shots = _options.shots;
            if (_shotIndex >= shots.size()) return false;
            const AgentShot& shot = shots[_shotIndex];

            // Keys are sent a couple of frames before the capture, so their effects (which may
            // need a frame each: state switching, buffer resizing, TAA history dropping...) are
            // fully applied to the image we are about to read. "_shotStart" follows the frame the
            // keys were really sent on, which keeps the timing correct even when a shot can only
            // start after the previous one was flushed.
            if (_frame >= shot.frame && !_keysSent)
            {
                osgGA::EventQueue* eq = _viewer.valid() ? _viewer->getEventQueue() : NULL;
                if (eq)
                {
                    for (size_t i = 0; i < shot.keys.size(); ++i)
                    { eq->keyPress(shot.keys[i]); eq->keyRelease(shot.keys[i]); }
                }
                _keysSent = true; _shotStart = _frame;
            }

            if (_keysSent && _frame >= _shotStart + 2 && !_capturing)
            {
                _callback->setFilePrefix(_options.output +
                    (shot.name.empty() ? "" : "_" + shot.name));
                _callback->setCapturing(true); _capturing = true;
            }
            else if (_capturing && _frame >= _shotStart + 4)
            {
                _callback->setCapturing(false); _callback->flush(""); collectFiles();
                OSG_NOTICE << "[Agent] Snapshot saved as '" << _callback->getFilePrefix()
                           << "_<index>.png'" << std::endl;

                _shotIndex++; _keysSent = false; _capturing = false;
                if (_shotIndex >= shots.size()) finish("completed", &aa);
            }
            return false;
        }

    protected:
        /** Resize the graphics window owning the drawn frame to --agent-size. The main camera is
            usually detached when a pipeline is used, so the last slave with a window is taken. */
        void applyRequestedSize(osgGA::GUIActionAdapter* aa)
        {
            if (_options.width <= 0 || _options.height <= 0) return;
            osgViewer::View* view = dynamic_cast<osgViewer::View*>(aa);
            if (view == NULL) return;

            osgViewer::GraphicsWindow* gw = NULL;
            if (view->getCamera())
                gw = dynamic_cast<osgViewer::GraphicsWindow*>(
                    view->getCamera()->getGraphicsContext());
            for (unsigned int i = 0; i < view->getNumSlaves() && gw == NULL; ++i)
            {
                osg::View::Slave& slave = view->getSlave(i);
                if (slave._camera.valid())
                    gw = dynamic_cast<osgViewer::GraphicsWindow*>(
                        slave._camera->getGraphicsContext());
            }
            if (gw == NULL) return;

            const osg::GraphicsContext::Traits* traits = gw->getTraits();
            if (traits && traits->width == _options.width && traits->height == _options.height)
                return;
            gw->setWindowRectangle(0, 0, _options.width, _options.height);
            gw->resized(0, 0, _options.width, _options.height);
            OSG_NOTICE << "[Agent] Window resized to " << _options.width << "x"
                       << _options.height << std::endl;
        }

        void collectFiles()
        {
            AgentRunState& state = getAgentRunState();
            if (!_callback.valid()) return;
            const std::vector<std::string>& files = _callback->getWrittenFiles();
            state.snapshotFiles.insert(state.snapshotFiles.end(), files.begin(), files.end());
            state.failedSnapshots += _callback->getFailedCount();
            _callback->clearFileHistory();
        }

        void finish(const char* reason, osgGA::GUIActionAdapter* aa)
        {
            AgentRunState& state = getAgentRunState();
            state.exitReason = reason;
            state.captureDone = !state.snapshotFiles.empty();
            if (!_options.report.empty())
            {
                if (!writeAgentReport(_options.report, state))
                    OSG_WARN << "[Agent] Failed to write report: " << _options.report << std::endl;
            }

            _finished = true;
            OSG_NOTICE << "[Agent] Finished (" << reason << "): " << state.snapshotFiles.size()
                       << " image(s), " << state.failedSnapshots << " failure(s), "
                       << state.framesRendered << " frame(s) in " << std::fixed
                       << std::setprecision(1) << state.seconds << "s" << std::endl;
            if (_options.keepOpen || aa == NULL) return;

            osgViewer::ViewerBase* vb = dynamic_cast<osgViewer::ViewerBase*>(aa);
            if (vb) vb->setDone(true);
        }

        osg::observer_ptr<osgViewer::View> _viewer;
        osg::observer_ptr<ScreenSnapshotCallback> _callback;
        AgentOptions _options;
        int _frame, _shotIndex, _shotStart;
        bool _keysSent, _capturing, _finished;
        double _startTime, _lastBlockTime;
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

bool osgVerse::applyAgentOptions(osgViewer::View* viewer, const AgentOptions& options)
{
    if (!options.enabled || viewer == NULL) return false;

    AgentRunState& state = getAgentRunState();
    state = AgentRunState();
    state.enabled = true; state.captureRequested = true; state.exitReason = "pending";

    // 1) Window size. It is best applied before realize(); after that the resize is forwarded to
    // the graphics window (when there is one), but a not-yet-created context simply keeps it
    if (options.width > 0 && options.height > 0)
    {
        osg::GraphicsContext* gc = viewer->getCamera() ? viewer->getCamera()->getGraphicsContext() : NULL;
        osgViewer::GraphicsWindow* gw = dynamic_cast<osgViewer::GraphicsWindow*>(gc);
        if (gw) { gw->setWindowRectangle(0, 0, options.width, options.height);
                  gw->resized(0, 0, options.width, options.height); }
        if (viewer->getCamera())
            viewer->getCamera()->setViewport(new osg::Viewport(0, 0, options.width, options.height));
    }

    // 2) Initial view. The manipulator is preferred so that a later user interaction starts from
    // the same place; without one the camera view matrix is set directly
    if (options.hasEye && viewer->getCamera())
    {
        osg::Matrixd lookAt = osg::Matrixd::lookAt(options.eye, options.center, options.up);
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

    // 3) Output directory of the snapshots, so that an agent can point them at its own folder
    if (!options.output.empty())
    {
        std::string folder = osgDB::getFilePath(options.output);
        if (!folder.empty() && !osgDB::fileExists(folder)) osgDB::makeDirectory(folder);
    }

    // 4) Snapshot callback. It has to be attached to the camera which really draws the image on
    // screen: when a pipeline is in use the main camera is detached (setGraphicsContext(NULL))
    // and one of its slaves (the forward pass, or the last stage) owns the window. The last
    // slave with a graphics context is therefore preferred, and the main camera is the fallback
    // for a plain viewer
    osg::ref_ptr<ScreenSnapshotCallback> callback = new ScreenSnapshotCallback(false, options.fps);
    callback->setFilePrefix(options.output);
    osg::Camera* shotCamera = NULL;
    for (unsigned int i = viewer->getNumSlaves(); i > 0; --i)
    {
        osg::View::Slave& slave = viewer->getSlave(i - 1);
        osg::Camera* cam = slave._camera.get();
        if (!cam || !cam->getGraphicsContext()) continue;
        // Skip RTT slaves (e.g. virtual-shadow page cameras, deferred stages): they share the
        // window context but do not contain the image presented on screen
        if (cam->getRenderTargetImplementation() == osg::Camera::FRAME_BUFFER_OBJECT ||
            !cam->getBufferAttachmentMap().empty()) continue;
        shotCamera = cam; break;
    }
    if (shotCamera == NULL)
    {
        shotCamera = viewer->getCamera();
        for (unsigned int i = viewer->getNumSlaves(); i > 0; --i)
        {
            osg::View::Slave& slave = viewer->getSlave(i - 1);
            if (slave._camera.valid() && slave._camera->getGraphicsContext())
            { shotCamera = slave._camera.get(); break; }
        }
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
    else
    {
        OSG_WARN << "[Agent] No camera to attach the screenshot callback to" << std::endl;
    }

    // 5) Automation driver
    viewer->addEventHandler(new AgentFrameHandler(viewer, callback.get(), options));
    if (options.orbitDeg != 0.0 && options.hasEye)
        viewer->addEventHandler(new AgentOrbitHandler(
            viewer, options.eye, options.center, options.up, options.orbitDeg));

    std::stringstream shots; shots << options.shots.size();
    OSG_NOTICE << "[Agent] Automation enabled: " << shots.str() << " shot(s) -> '"
               << options.output << (options.shots.size() > 1 ? "_shot<N>" : "")
               << "_<index>.png'" << (options.keepOpen ? " (window kept open)" : ", then quit")
               << (options.timeoutSeconds > 0 ? ", timeout" : "") << std::endl;
    return true;
}

bool osgVerse::configureViewerForAgent(osg::ArgumentParser& arguments, osgViewer::View* viewer)
{
    AgentOptions options = parseAgentOptions(arguments);
    return applyAgentOptions(viewer, options);
}

int osgVerse::getAgentExitCode()
{
    const AgentRunState& state = getAgentRunState();
    if (!state.enabled) return 0;
    if (state.timedOut) return 2;
    if (state.failedSnapshots > 0 || !state.succeeded()) return 1;
    return 0;
}

bool osgVerse::writeAgentReport(const std::string& file, const AgentRunState& state)
{
    std::string folder = osgDB::getFilePath(file);
    if (!folder.empty() && !osgDB::fileExists(folder)) osgDB::makeDirectory(folder);

    std::ofstream out(file.c_str());
    if (!out.is_open())
    {
        OSG_WARN << "[Agent] Cannot open report file: " << file << std::endl;
        return false;
    }

    out << "{\n"
        << "  \"enabled\": " << (state.enabled ? "true" : "false") << ",\n"
        << "  \"captureRequested\": " << (state.captureRequested ? "true" : "false") << ",\n"
        << "  \"captureDone\": " << (state.captureDone ? "true" : "false") << ",\n"
        << "  \"succeeded\": " << (state.succeeded() ? "true" : "false") << ",\n"
        << "  \"timedOut\": " << (state.timedOut ? "true" : "false") << ",\n"
        << "  \"exitReason\": \"" << escapeJson(state.exitReason) << "\",\n"
        << "  \"framesRendered\": " << state.framesRendered << ",\n"
        << "  \"failedSnapshots\": " << state.failedSnapshots << ",\n"
        << "  \"seconds\": " << std::fixed << std::setprecision(3) << state.seconds << ",\n"
        << "  \"snapshots\": [";
    for (size_t i = 0; i < state.snapshotFiles.size(); ++i)
        out << (i > 0 ? ", " : "") << "\"" << escapeJson(state.snapshotFiles[i]) << "\"";
    out << "]\n}\n";
    out.close();
    return true;
}
