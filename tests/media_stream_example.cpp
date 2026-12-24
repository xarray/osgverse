// Cloud rendering example / player for the ZLMediaKit media streaming plugin (osgdb_verse_ms):
//
//   Player (default):          osgVerse_Test_Media_Stream --stream rtmp://127.0.0.1:1935/live/stream
//   Pusher only:               osgVerse_Test_Media_Stream --pusher --stream rtmp://host/live/stream scene.osgb
//   Pusher + built-in server:  osgVerse_Test_Media_Stream --pusher --server scene.osgb
//                              (serves assets/tests/webrtc/index.html on http://<host>:8080/ by default)
//   GPU pusher + server:       osgVerse_Test_Media_Stream --pusher --server --gpu scene.osgb
//                              (optional --gpu-codec h265)
//
// The browser page is a pure WebRTC viewer (ZLMRTCClient.js) that sends mouse events through the
// RTC data channel ("move,btn,x,y" / "press,btn,x,y" / "release,btn,x,y" / "wheel,1,0,0").
// ReaderWriterZLMedia receives the SCTP messages through the on_mk_rtc_sctp_received event and
// queues them in the media server archive ("rtcp"); CaptureCallback polls them every frame and
// dispatches them into the viewer event queue. The old WebSocket command channel is still
// available with --ws-port <port> (0 = disabled).
//
// With --gpu, frames are captured/encoded by the NVENC encoder plugin (encoder.codec_nv) through
// GpuResourceWriterBase and pushed as pre-encoded H264/H265 packets; otherwise a CPU readback +
// ZLMediaKit software encoding path is used.
//
// Options:
//   --pusher / --player     Capture+push mode or pull+display mode (default: --player).
//   --stream <url>          Stream URL; default rtmp://127.0.0.1:<rtmp-port>/live/stream.
//   --server                Start built-in ZLMediaKit server (HTTP/RTSP/RTMP/WebRTC) in pusher mode.
//   --page <html>           Static page served at / (default finds assets/tests/webrtc/index.html).
//   --http-port/--rtsp-port/--rtmp-port/--rtc-port <port>   Built-in server ports (0 disables).
//   --gpu                   Pusher uses GPU encoding (encoder.codec_nv) when CUDA is available.
//   --gpu-codec <name>      GPU codec: h264 (default) or h265 (maps to Options "Codec").
//   --ws-port <port>        Legacy WebSocket command channel (0 = disabled; page uses data channel).
//
// Data flow:
//   CPU push path:  CaptureCallback glReadPixels(GL_RGB) -> writeImage -> ReaderWriterZLMedia
//                   convertRGBtoYUV(YV12) -> mk_media_input_yuv -> ZLMediaKit H264 encoder.
//   GPU push path:  CuvidResourceWriter (GL PBO -> CUDA-GL interop -> RGBA32ToNv12 -> NvEncoderCuda)
//                   -> MediaStreamMuxer packs EncodedFrameObject -> ReaderWriterZLMedia
//                   mk_media_input_h264/h265.
//   RTCP events:    on_mk_rtc_sctp_received queues messages -> readObject("rtcp") ->
//                   dispatchStreamCommand -> osgGA::EventQueue (x from left, y from bottom).
//
// Typical test procedure (run from a build bin dir, e.g. build/verse_core/bin, with DISPLAY=:0):
//   export OSG_LIBRARY_PATH=$PWD
//   export LD_LIBRARY_PATH=/home/wangrui/Public/Dependencies/x86_64/lib:$LD_LIBRARY_PATH
//   P=/home/wangrui/Public/osgverse/assets/tests/webrtc/index.html
//   S=/home/wangrui/Public/osgverse/assets/models/Sponza.osgb
//   # 1) CPU path with built-in server + WebRTC page:
//   stdbuf -oL -eL ./osgVerse_Test_Media_Stream --pusher --server --page $P $S 2>&1 | tee cpu.log
//   # 2) GPU (NVENC) path:
//   stdbuf -oL -eL ./osgVerse_Test_Media_Stream --pusher --server --gpu --page $P $S 2>&1 | tee gpu.log
//      Expect "[MediaStream] GPU encoding enabled (H264)" and periodic
//      "[CuvidResourceWriter] Encoded N frames (800x600, H264, ...)" in gpu.log.
//   # 3) Browser WebRTC test: open http://127.0.0.1:8080/ and click Start (or use headless Chrome
//      with --remote-debugging-port to click the button and inspect the page). Verify:
//      video.videoWidth=800, videoHeight=600, readyState=4, currentTime increases,
//      RTC connectionState="connected", datachannel.readyState="open".
//   # 4) Data channel interaction: drag the mouse on the video element; the page sends
//      press/move/release messages that must rotate the OSG camera (view matrix changes).
//   # 5) External stream pull check (RTMP; RTSP requires auth):
//   ffmpeg -v error -i rtmp://127.0.0.1:1935/live/stream -frames:v 1 -y frame.png
//      Compare CPU and GPU frames (mean colours/size should be close; a vertical flip mismatch can
//      be detected by comparing top/bottom halves against the CPU frame).
//   # 6) Player mode (second process or after stopping pusher):
//   ./osgVerse_Test_Media_Stream --stream rtmp://127.0.0.1:1935/live/stream
//   # 7) Legacy WebSocket commands (optional): run pusher with --ws-port 9998 and send
//      "press,0,0.5,0.5" / "move,0,0.55,0.6" / "release,0,0.55,0.6" to ws://127.0.0.1:9998.
//
// Notes:
//   - stdout from the example is block-buffered when redirected; use stdbuf -oL (or run on a tty)
//     to see log lines immediately.
//   - Use the same working directory layout as the build (shaders are looked up relative to
//     ../bin in some examples); missing shader warnings do not affect streaming.
//   - Built-in server + local mk_media_create source with the same RTMP URL logs a harmless
//     "Publish.BadName" warning (onMkRegisterMediaSource tries to re-publish to itself); local
//     source registration, WebRTC and RTMP/RTSP playback still work.
//   - Typical ports: HTTP 8080, RTSP 8554, RTMP 1935, RTC 8000; if ports are busy, stop old
//     processes or override with --http-port/--rtsp-port/--rtmp-port/--rtc-port.

#include <osg/io_utils>
#include <osg/ImageStream>
#include <osg/Texture2D>
#include <osg/UserDataContainer>
#include <osg/MatrixTransform>
#include <osgDB/Archive>
#include <osgDB/FileNameUtils>
#include <osgDB/Options>
#include <osgDB/ReadFile>
#include <osgDB/WriteFile>
#include <osgGA/TrackballManipulator>
#include <osgUtil/CullVisitor>
#include <osgViewer/Viewer>
#include <osgViewer/ViewerEventHandlers>
#include <pipeline/ExternalTexture2D.h>
#include <pipeline/Pipeline.h>
#include <readerwriter/Utilities.h>
#include <cstdlib>
#include <iostream>
#include <sstream>
#include <vector>

#include <libhv/all/server/WebSocketServer.h>
#ifndef _DEBUG
#include <backward.hpp>  // for better debug info
namespace backward { backward::SignalHandling sh; }
#endif

static void printUsage(const char* name)
{
    std::cout << "Usage: " << name << " [options] [scene files...]\n"
              << "Modes (default: --player):\n"
              << "  --pusher                 Capture the scene and push it to --stream\n"
              << "  --player                 Pull and display the stream from --stream\n"
              << "Options:\n"
              << "  --stream <url>           Stream URL (default: rtmp://127.0.0.1:<rtmp-port>/live/stream)\n"
              << "  --gpu                    Use GPU encoding (NVENC) in --pusher mode when available\n"
              << "  --gpu-codec <name>       GPU codec: h264 (default) or h265\n"
              << "  --server                 Start the built-in ZLMediaKit server in --pusher mode\n"
              << "  --page <html>            HTML page served at / (default: assets/tests/webrtc/index.html)\n"
              << "  --http-port <port>       Built-in HTTP port, 0 disables (default 8080)\n"
              << "  --rtsp-port <port>       Built-in RTSP port, 0 disables (default 8554)\n"
              << "  --rtmp-port <port>       Built-in RTMP port, 0 disables (default 1935)\n"
              << "  --rtc-port <port>        Built-in WebRTC port, 0 disables (default 8000)\n"
              << "  --ws-port <port>         Legacy WebSocket command port, 0 disables (default 0)\n"
              << "  --help                   Show this help\n";
}

static std::string findWebrtcPage()
{
    std::vector<std::string> candidates;
    const char* env = getenv("VERSE_TEST_DATA_DIR");
    if (env && *env) candidates.push_back(std::string(env) + "/tests/webrtc/index.html");
    candidates.push_back("../webrtc/index.html");
    candidates.push_back("webrtc/index.html");
    candidates.push_back("../../../assets/tests/webrtc/index.html");
    candidates.push_back("../../assets/tests/webrtc/index.html");
    candidates.push_back("assets/tests/webrtc/index.html");
    for (size_t i = 0; i < candidates.size(); ++i)
    {
        if (osgDB::fileExists(candidates[i]))
        {
            std::string found = osgDB::findDataFile(candidates[i]);
            return found.empty() ? candidates[i] : found;
        }
    }
    return std::string();
}

// Normalized page coordinates: x in [0, 1] from the left, y in [0, 1] from the bottom
static void dispatchStreamCommand(osgGA::EventQueue* eq, const std::string& payload,
                                  int width, int height)
{
    if (!eq || payload.empty()) return;
    osgDB::StringList values; osgDB::split(payload, values, ',');
    if (values.empty()) return;

    const std::string& cmd = values[0];
    int button = 0; float nx = 0.0f, ny = 0.0f;
    if (values.size() >= 4)
    { button = atoi(values[1].c_str()); nx = (float)atof(values[2].c_str()); ny = (float)atof(values[3].c_str()); }
    else if (values.size() >= 3)  // legacy WebSocket payload: cmd,x,y
    { nx = (float)atof(values[1].c_str()); ny = (float)atof(values[2].c_str()); }
    else if (cmd == "wheel" && values.size() >= 2)
        button = atoi(values[1].c_str());
    else
        return;

    osgGA::GUIEventAdapter::MouseButtonMask mask = osgGA::GUIEventAdapter::LEFT_MOUSE_BUTTON;
    if (button == 1) mask = osgGA::GUIEventAdapter::MIDDLE_MOUSE_BUTTON;
    else if (button == 2) mask = osgGA::GUIEventAdapter::RIGHT_MOUSE_BUTTON;

    float x = nx * width, y = ny * height;
    if (cmd == "wheel")
    {
        eq->mouseScroll(button > 0 ? osgGA::GUIEventAdapter::SCROLL_UP
                                   : osgGA::GUIEventAdapter::SCROLL_DOWN);
    }
    else if (cmd == "move") eq->mouseMotion(x, y);
    else if (cmd == "press") eq->mouseButtonPress(x, y, mask);
    else if (cmd == "release") eq->mouseButtonRelease(x, y, mask);
}

static void getWindowSize(osgViewer::View* view, int& width, int& height)
{
    width = 800; height = 600;
    if (!view) return;
    osg::Camera* cam = view->getCamera();
    osg::GraphicsContext* gc = cam ? cam->getGraphicsContext() : NULL;
    if (gc && gc->getTraits())
    { width = gc->getTraits()->width; height = gc->getTraits()->height; }
}

class HttpApiCallback : public osgVerse::UserCallback
{
public:
    HttpApiCallback(const std::string& name, const std::string& htmlFile)
        : osgVerse::UserCallback(name)
    {
        if (!htmlFile.empty())
        {
            _htmlFolder = osgDB::getFilePath(htmlFile);
            if (_htmlFolder.empty()) _htmlFolder = ".";
            _htmlFile = osgDB::getSimpleFileName(htmlFile);
        }
    }

    virtual bool run(osg::Object* object, Parameters& in, Parameters& out) const
    {
        if (in.empty()) return false;
        osgVerse::StringObject* so = static_cast<osgVerse::StringObject*>(in[0].get());
        if (!so || so->values.size() < 2) return false;
        if (!so->values[1].empty() || _htmlFile.empty()) return false;  // only plain static paths

        std::string request = so->values[0];
        if (request.empty() || request == "/") request = _htmlFile;
        else if (request[0] == '/') request.erase(0, 1);
        if (request.find("..") != std::string::npos) return false;

        osg::ref_ptr<osgVerse::StringObject> result = new osgVerse::StringObject;
        result->values.push_back(request);
        result->values.push_back(_htmlFolder);
        out.push_back(result.get());
        return true;
    }

protected:
    std::string _htmlFile, _htmlFolder;
};

struct MediaServerConfig
{
    bool enabled;
    std::string pageFile;
    int httpPort, rtspPort, rtmpPort, rtcPort;
    MediaServerConfig() : enabled(false), httpPort(8080), rtspPort(8554), rtmpPort(1935), rtcPort(8000) {}
};

// Pushes encoded packets from GpuResourceWriterBase to the ZLMediaKit plugin as EncodedFrameObject
class MediaStreamMuxer : public osgVerse::GpuResourceWriterBase::Muxer
{
public:
    MediaStreamMuxer(osgDB::ReaderWriter* rw, const std::string& url)
        : _writer(rw), _url(url), _codec(osgVerse::CODEC_H264), _width(0), _height(0),
          _packetCount(0), _failCount(0) {}

    virtual osgVerse::VideoCodecType getVideoCodec() { return _codec; }
    virtual int getWidth() { return _width; }
    virtual int getHeight() { return _height; }
    virtual double getFrameRate() const { return 30.0; }

    virtual void setVideoInfo(osgVerse::VideoCodecType codec, int width, int height)
    { _codec = codec; _width = width; _height = height; }

    virtual bool mux(const unsigned char* data, size_t bytes, long long dts, long long pts, bool keyFrame)
    {
        if (!_writer.valid() || !data || bytes == 0 || _width <= 0 || _height <= 0) return false;
        osg::ref_ptr<osgVerse::EncodedFrameObject> frame = new osgVerse::EncodedFrameObject(
            _codec == osgVerse::CODEC_HEVC ? osgVerse::EncodedFrameObject::FRAME_H265
                                           : osgVerse::EncodedFrameObject::FRAME_H264,
            _width, _height, (unsigned long long)dts);
        frame->getData().assign(data, data + bytes);
        osgDB::ReaderWriter::WriteResult result = _writer->writeObject(*frame, _url);
        if (!result.success())
        {
            if ((_failCount++ % 100) == 0)
                OSG_WARN << "[MediaStreamMuxer] Failed to push encoded frame: " << result.message() << std::endl;
            return false;
        }
        ++_packetCount;
        return true;
    }

protected:
    osg::ref_ptr<osgDB::ReaderWriter> _writer;
    std::string _url;
    osgVerse::VideoCodecType _codec;
    int _width, _height;
    size_t _packetCount, _failCount;
};

class CaptureCallback : public osg::Camera::DrawCallback
{
public:
    CaptureCallback(osgViewer::View* v, const std::string& streamURL,
                    const MediaServerConfig& serverConfig,
                    osgVerse::GpuResourceWriterBase* gpuWriter = NULL)
        : _view(v), _streamURL(streamURL), _width(800), _height(600), _frameCount(0),
          _gpuWriter(gpuWriter)
    {
        _msWriter = osgDB::Registry::instance()->getReaderWriterForExtension("verse_ms");
        if (!_msWriter.valid())
        {
            OSG_WARN << "[CaptureCallback] Invalid reader/writer verse_ms?" << std::endl;
            return;
        }

        if (serverConfig.enabled)
        {
            osg::ref_ptr<osgDB::Options> options = new osgDB::Options;
            if (serverConfig.httpPort > 0)
                options->setPluginStringData("http", std::to_string(serverConfig.httpPort));
            if (serverConfig.rtspPort > 0)
                options->setPluginStringData("rtsp", std::to_string(serverConfig.rtspPort));
            if (serverConfig.rtmpPort > 0)
                options->setPluginStringData("rtmp", std::to_string(serverConfig.rtmpPort));
            if (serverConfig.rtcPort > 0)
                options->setPluginStringData("rtc", std::to_string(serverConfig.rtcPort));

            _msServer = _msWriter->openArchive(
                "TestServer", osgDB::ReaderWriter::CREATE, 4096, options.get()).getArchive();
            if (_msServer.valid())
            {
                if (!serverConfig.pageFile.empty())
                    _msServer->getOrCreateUserDataContainer()->addUserObject(
                        new HttpApiCallback("HttpAPI", serverConfig.pageFile));
                else
                    OSG_WARN << "[CaptureCallback] No WebRTC page found, use --page <html>" << std::endl;
            }
            else
                OSG_WARN << "[CaptureCallback] Failed to start the built-in media server" << std::endl;
        }
    }

    virtual ~CaptureCallback()
    {
        if (_msServer.valid()) _msServer->close();
    }

    virtual void operator()(osg::RenderInfo& renderInfo) const
    {
#if !defined(OSG_GLES1_AVAILABLE) && !defined(OSG_GLES2_AVAILABLE)
        glReadBuffer(GL_BACK);  // read from back buffer (gc must be double-buffered)
#endif
        osg::Camera* cam = renderInfo.getCurrentCamera();
        osg::GraphicsContext* gc = cam ? cam->getGraphicsContext() : NULL;
        if (gc && gc->getTraits() && gc->getTraits()->width > 0 && gc->getTraits()->height > 0)
        {
            _width = gc->getTraits()->width;
            _height = gc->getTraits()->height;
        }

        // RTC data channel messages received from the browser page are queued by
        // ReaderWriterZLMedia (on_mk_rtc_sctp_received) and retrieved as "rtcp"
        if (_msServer.valid())
        {
            osg::ref_ptr<osgVerse::StringObject> messages =
                static_cast<osgVerse::StringObject*>(_msServer->readObject("rtcp").takeObject());
            if (messages.valid() && _view.valid())
            {
                osgGA::EventQueue* eq = _view->getEventQueue();
                for (size_t i = 0; i < messages->values.size(); ++i)
                {
                    std::string message = messages->values[i];
                    size_t colon = message.find(':');
                    if (colon != std::string::npos) message = message.substr(colon + 1);
                    while (!message.empty() && (message.back() == '\n' || message.back() == '\r'))
                        message.erase(message.size() - 1);
                    if (message.compare(0, 4, "move") != 0)
                    {
                        OSG_INFO << "[CaptureCallback] DataChannel: " << message << std::endl;
                    }
                    dispatchStreamCommand(eq, message, _width, _height);
                }
            }
        }

        if (_gpuWriter.valid())
        {
            (*_gpuWriter)(renderInfo);
        }
        else if (_msWriter.valid())
        {
            osg::ref_ptr<osg::Image> image = new osg::Image;
            image->readPixels(0, 0, _width, _height, GL_RGB, GL_UNSIGNED_BYTE);
            image->flipVertical();  // low-performance, just for example here
            _msWriter->writeImage(*image, _streamURL);
            if ((_frameCount % 100) == 0)
                OSG_NOTICE << "[CaptureCallback] Pushed frame " << _frameCount
                           << " (" << _width << "x" << _height << ") to " << _streamURL << std::endl;
            ++_frameCount;
        }
    }

protected:
    osg::observer_ptr<osgViewer::View> _view;
    osg::ref_ptr<osgDB::ReaderWriter> _msWriter;
    osg::ref_ptr<osgDB::Archive> _msServer;
    std::string _streamURL;
    mutable int _width, _height;
    mutable unsigned long long _frameCount;
    osg::ref_ptr<osgVerse::GpuResourceWriterBase> _gpuWriter;
};

int main(int argc, char** argv)
{
    osg::ArgumentParser arguments = osgVerse::globalInitialize(argc, argv, osgVerse::defaultInitParameters());
    osg::setNotifyHandler(new osgVerse::ConsoleHandler);

    if (arguments.read("--help") || arguments.read("-h"))
    { printUsage(argv[0]); return 0; }

    bool pusherMode = arguments.read("--pusher");
    bool playerMode = arguments.read("--player");
    bool serverMode = arguments.read("--server");
    if (!pusherMode && !playerMode) playerMode = true;
    if (pusherMode && playerMode)
    {
        OSG_WARN << "--pusher and --player are mutually exclusive" << std::endl;
        return 1;
    }

    MediaServerConfig serverConfig;
    serverConfig.enabled = serverMode;
    arguments.read("--http-port", serverConfig.httpPort);
    arguments.read("--rtsp-port", serverConfig.rtspPort);
    arguments.read("--rtmp-port", serverConfig.rtmpPort);
    arguments.read("--rtc-port", serverConfig.rtcPort);
    int wsPort = 0; arguments.read("--ws-port", wsPort);

    std::string pageFile;
    if (arguments.read("--page", pageFile)) serverConfig.pageFile = pageFile;
    else serverConfig.pageFile = findWebrtcPage();

    std::string msAddr;
    if (!arguments.read("--stream", msAddr))
        msAddr = "rtmp://127.0.0.1:" + std::to_string(serverConfig.rtmpPort) + "/live/stream";
    bool gpuEncode = arguments.read("--gpu");
    std::string gpuCodec = "h264"; arguments.read("--gpu-codec", gpuCodec);
    if (serverMode && !pusherMode)
        OSG_WARN << "[MediaStream] --server is only used with --pusher, ignored" << std::endl;
    if (gpuEncode && !pusherMode)
        OSG_WARN << "[MediaStream] --gpu is only used with --pusher, ignored" << std::endl;

    osg::ref_ptr<osg::Node> scene = osgDB::readNodeFiles(arguments);
    if (!scene) scene = osgDB::readNodeFile("cessna.osg");
    if (!scene) { OSG_WARN << "Failed to load scene\n"; return 1; }

    // The scene graph
    osg::ref_ptr<osg::MatrixTransform> sceneRoot = new osg::MatrixTransform;
    sceneRoot->addChild(scene.get());
#if defined(OSG_GLES2_AVAILABLE) || defined(OSG_GLES3_AVAILABLE) || defined(OSG_GL3_AVAILABLE)
    sceneRoot->getOrCreateStateSet()->setAttribute(osgVerse::createDefaultProgram("baseTexture"));
    sceneRoot->getOrCreateStateSet()->addUniform(new osg::Uniform("baseTexture", (int)0));
#endif

    osgViewer::Viewer viewer;
    viewer.addEventHandler(new osgViewer::StatsHandler);
    viewer.setCameraManipulator(new osgGA::TrackballManipulator);
    viewer.setSceneData(sceneRoot.get());
    viewer.setUpViewInWindow(50, 50, 800, 600);

    osg::ref_ptr<osg::ImageStream> stream;
    osg::ref_ptr<osgVerse::GpuResourceReaderWriterContainer> gpuEncoder;
    osg::ref_ptr<MediaStreamMuxer> gpuMuxer;
    osgVerse::GpuResourceWriterBase* gpuWriter = NULL;
    CUcontext cuContext = NULL;
    if (pusherMode)
    {
        if (serverMode)
        {
            OSG_NOTICE << "[MediaStream] Pusher mode with built-in server: stream = " << msAddr
                       << ", http = " << serverConfig.httpPort << ", rtsp = " << serverConfig.rtspPort
                       << ", rtmp = " << serverConfig.rtmpPort << ", rtc = " << serverConfig.rtcPort
                       << ", page = " << (serverConfig.pageFile.empty() ? "<none>" : serverConfig.pageFile)
                       << std::endl;
        }
        else
            OSG_NOTICE << "[MediaStream] Pusher mode: stream = " << msAddr << std::endl;

        if (gpuEncode)
        {
#ifdef VERSE_WITH_CUDA
            cuContext = osgVerse::CudaAlgorithm::initializeContext(0);
            osgDB::ReaderWriter* msWriter =
                osgDB::Registry::instance()->getReaderWriterForExtension("verse_ms");
            if (cuContext && msWriter)
            {
                bool useH265 = (gpuCodec == "h265" || gpuCodec == "hevc" ||
                                gpuCodec == "H265" || gpuCodec == "HEVC");
                osg::ref_ptr<osgDB::Options> encOptions = new osgDB::Options;
                encOptions->setPluginData("Context", cuContext);
                encOptions->setPluginStringData("Codec", useH265 ? "H265" : "H264");
                encOptions->setPluginStringData("Bitrate", "4000000");
                encOptions->setPluginStringData("FrameRate", "30");
                gpuEncoder = dynamic_cast<osgVerse::GpuResourceReaderWriterContainer*>(
                    osgDB::readObjectFile("encoder.codec_nv", encOptions.get()));
                if (gpuEncoder.valid() && gpuEncoder->getWriter())
                {
                    gpuMuxer = new MediaStreamMuxer(msWriter, msAddr);
                    gpuWriter = gpuEncoder->getWriter();
                    gpuWriter->openResource(gpuMuxer.get());
                    OSG_NOTICE << "[MediaStream] GPU encoding enabled (" << (useH265 ? "HEVC" : "H264")
                               << ") -> " << msAddr << std::endl;
                }
                else
                {
                    OSG_WARN << "[MediaStream] GPU encoder unavailable, fallback to CPU encoding" << std::endl;
                    gpuWriter = NULL;
                }
            }
            else
                OSG_WARN << "[MediaStream] Failed to create CUDA context for GPU encoding" << std::endl;
#else
            OSG_WARN << "[MediaStream] --gpu requires a CUDA-enabled build, fallback to CPU encoding" << std::endl;
#endif
        }

        CaptureCallback* cap = new CaptureCallback(&viewer, msAddr, serverConfig, gpuWriter);
        viewer.getCamera()->setFinalDrawCallback(cap);
    }
    else
    {
        osgDB::ReaderWriter* msWriter =
            osgDB::Registry::instance()->getReaderWriterForExtension("verse_ms");
        if (!msWriter)
        {
            OSG_WARN << "Invalid reader/writer verse_ms?" << std::endl;
            return 1;
        }

        OSG_NOTICE << "[MediaStream] Player mode: stream = " << msAddr << std::endl;
        osgDB::ReaderWriter::ReadResult rr = msWriter->readImage(msAddr);
        osg::ref_ptr<osg::Image> image = rr.takeImage();
        osg::ImageStream* is = dynamic_cast<osg::ImageStream*>(image.get());
        if (!is) { OSG_WARN << "Failed to open media stream " << msAddr << std::endl; return 1; }
        stream = is;
        is->play();

        osg::Geometry* quad = osg::createTexturedQuadGeometry(
            osg::Vec3(-4.0f, 0.0f, 0.0f), osg::X_AXIS * 8.0f, osg::Z_AXIS * 6.0f, 0.0f, 1.0f, 1.0f, 0.0f);
        quad->getOrCreateStateSet()->setTextureAttributeAndModes(0, osgVerse::createTexture2D(is));

        osg::Geode* geode = new osg::Geode;
        geode->addDrawable(quad); sceneRoot->addChild(geode);
    }

    // Optional legacy WebSocket command server (the current HTML page uses the RTC data channel)
    hv::WebSocketService ws;
    hv::WebSocketServer server;
    if (wsPort > 0)
    {
        ws.onmessage = [&viewer](const WebSocketChannelPtr& channel, const std::string& msg)
        {
            osgGA::EventQueue* eq = viewer.getEventQueue();
            int width = 800, height = 600;
            getWindowSize(&viewer, width, height);
            dispatchStreamCommand(eq, msg, width, height);
        };
        server.registerWebSocketService(&ws);
        server.setPort(wsPort);
        server.setThreadNum(4);
        server.start();
        OSG_NOTICE << "[MediaStream] WebSocket command server started at port " << wsPort << std::endl;
    }

    int runResult = viewer.run();
    if (gpuEncoder.valid() && gpuEncoder->getWriter())
        gpuEncoder->getWriter()->closeResource();
    viewer.getCamera()->setFinalDrawCallback(NULL);
    gpuWriter = NULL; gpuMuxer = NULL; gpuEncoder = NULL;
#ifdef VERSE_WITH_CUDA
    if (cuContext) osgVerse::CudaAlgorithm::deinitializeContext(cuContext);
#endif
    return runResult;
}
