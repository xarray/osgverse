// Video decode/encode example on the GPU using the NVIDIA (osgdb_codec_nv), Moore Threads
// (osgdb_codec_mt) or VAAPI (osgdb_codec_va) codec plugin. The frame path is:
//
//   Decode: demuxer (.mp4/.verse_video/.verse_ffmpeg) -> GpuResourceReaderBase (CuvidResourceReader
//           using NvDecoder) -> CUDA kernel converts NV12/YUV444/P016 to BGRA32 -> CUDA-GL PBO
//           interop uploads to ExternalTexture2D.
//   Encode: GpuResourceWriterBase (CuvidResourceWriter using NvEncoderCuda) captures the GL back
//           buffer into a PBO, maps it through CUDA-GL interop, converts RGBA8 -> NV12 with
//           RGBA32ToNv12() from pipeline/CudaUtils/ColorSpace.cu, encodes with NVENC and sends
//           Annex-B packets to the muxer.
//
// Usage:
//   osgVerse_Test_Video --file <movie> [--frames N] [scene files...]       # decode/play
//   osgVerse_Test_Video --record --file <out.mp4> [--codec H264|H265] [--frames N] [scene files...]
//   osgVerse_Test_Video --test <image>                                     # test texture upload
// Options:
//   --file <path>      Input movie/stream (decode) or output MP4 path (record); default output is
//                      record.mp4. For decode, .verse_video/.verse_ffmpeg force the demuxer plugin;
//                      plain .mp4/.m4v are aliased to verse_video in pipeline/Utilities.cpp.
//                      ONVIF camera example (demux compressed stream for hardware decode):
//                      --file 192.168.1.13.device_onvif -O "Output=Demuxer Username=admin Password=xxx"
//   -O <options>       Reader options passed to osgDB::readObjectFile for the input stream.
//   --record           Encode the rendered scene with GPU encoder (encoder.codec_nv; codec_va
//                      fallback when built without CUDA).
//   --codec <name>     H264 (default) or H265 for recording; mapped to Options "Codec".
//   --frames <N>       Stop automatically after N rendered frames (useful for automated tests).
//   --test <image>     Upload a test image through GpuResourceReaderBase to verify GL/CUDA interop.
// Scene files are loaded with osgDB::readNodeFiles(), falling back to axes.osgt.
//
// Recording uses pseudo files:
//   encoder.codec_nv  + Options: Context=CUcontext, Codec=H264|H265, Bitrate=<bps>, FrameRate=<fps>
//   muxer.mp4.verse_video + Options: Output=<file>, Codec=H264|H265, FrameRate=<fps>
// The writer is attached as the camera final draw callback; on exit closeResource() flushes the
// encoder (EndEncode), closes the muxer and the CUDA context is destroyed afterwards.
//
// Typical test procedure (CUDA build, e.g. build/verse_core; run from <build>/bin):
//   export OSG_LIBRARY_PATH=$PWD
//   export LD_LIBRARY_PATH=/home/wangrui/Public/Dependencies/x86_64/lib:$LD_LIBRARY_PATH
//   # 1) GPU encode H264/H265 to MP4:
//   ./osgVerse_Test_Video --record --file /tmp/record.mp4 --frames 120 \
//       /home/wangrui/Public/osgverse/assets/models/Sponza.osgb
//   ./osgVerse_Test_Video --record --file /tmp/record_h265.mp4 --codec H265 --frames 70 \
//       /home/wangrui/Public/osgverse/assets/models/Sponza.osgb
//   # 2) Validate container/codec/colour tags:
//   ffprobe -v error -show_entries \
//       format=duration:stream=codec_name,width,height,pix_fmt,color_range,color_space,nb_frames \
//       -of default=nw=1 /tmp/record.mp4
//   #    Expect h264 1920x1080 yuv420p, color_range=tv, color_space=bt709 (HEVC for --codec H265),
//   #    and log lines "[CuvidResourceWriter] NVENC initialized..." / "Encoded 100 frames ...".
//   # 3) Decode the recording through NVDEC (expect "Session Initialization Time: ..." and
//   #    "[CuvidResourceReader] Video Input Information" in the log):
//   ./osgVerse_Test_Video --file /tmp/record.mp4 --frames 30
//   # 4) Optional frame dump/warnings check:
//   ffmpeg -v error -i /tmp/record.mp4 -frames:v 1 -y /tmp/record_frame.png
//   # 5) Test input image + GPU texture upload:
//   ./osgVerse_Test_Video --test /path/to/image.jpg
//
// Notes:
//   - Needs an X display (DISPLAY=:0) and an NVIDIA GPU/driver with NVENC/NVDEC; CUDA build needs
//     a compatible CUDA host compiler (this project uses g++-11 for CUDA in build/verse_core).
//   - PBO->CUDA registration uses CU_GRAPHICS_REGISTER_FLAGS_NONE; READ_ONLY stalled
//     cuGraphicsMapResources on the second frame with driver 580.
//   - Frames are captured at display rate (e.g. 60Hz) while the encoder is configured for 30fps;
//     MP4 sample durations use actual pts deltas so playback speed stays real-time.
//   - Without CUDA, encoding is expected to be unavailable (VAAPI encoder is not implemented yet).

#include <osg/io_utils>
#include <osg/Geometry>
#include <osg/MatrixTransform>
#include <osgDB/Options>
#include <osgDB/ReadFile>
#include <osgDB/WriteFile>
#include <osgGA/TrackballManipulator>
#include <osgUtil/CullVisitor>
#include <osgViewer/Viewer>
#include <osgViewer/ViewerEventHandlers>

#include <pipeline/ExternalTexture2D.h>
#include <pipeline/Pipeline.h>
#include <pipeline/Utilities.h>
#include <readerwriter/GraphicsWindowSDL.h>
#include <readerwriter/GraphicsWindowGLFW.h>
#include <readerwriter/Utilities.h>
#include <iostream>
#include <sstream>

#ifndef _DEBUG
#include <backward.hpp>  // for better debug info
namespace backward { backward::SignalHandling sh; }
#endif

#ifdef OSG_LIBRARY_STATIC
USE_OSG_PLUGINS()
USE_VERSE_PLUGINS()
#endif
USE_GRAPICSWINDOW_IMPLEMENTATION(SDL)
USE_GRAPICSWINDOW_IMPLEMENTATION(GLFW)

static osgVerse::GraphicsWindowHandle* getEglHandle(osg::GraphicsContext* gc)
{
#ifdef VERSE_WITH_SDL
    osgVerse::GraphicsWindowSDL* sdl = dynamic_cast<osgVerse::GraphicsWindowSDL*>(gc);
    if (sdl) return sdl->getHandle();
#endif
    osgVerse::GraphicsWindowGLFW* glfw = dynamic_cast<osgVerse::GraphicsWindowGLFW*>(gc);
    if (glfw) return glfw->getHandle(); return NULL;
}

int main(int argc, char** argv)
{
    osg::ArgumentParser arguments = osgVerse::globalInitialize(argc, argv, osgVerse::defaultInitParameters());
    std::string file; bool recordeMode = arguments.read("--record");
    std::string testImg; bool testMode = arguments.read("--test", testImg);
    arguments.read("--file", file);
    std::string readerOptions; arguments.read("-O", readerOptions);
    int maxFrames = 0; arguments.read("--frames", maxFrames);
    std::string codecName = "H264"; arguments.read("--codec", codecName);
    if (!recordeMode && !testMode && file.empty())
    {
        std::cout << "Please specify a movie file name or stream URL with --file."
                  << std::endl; return 1;
    }
    if (file.empty() && !testMode) { file = "record.mp4"; recordeMode = true; }

    osg::ref_ptr<osgVerse::ExternalTexture2D> videoTexture;
    osg::ref_ptr<osgVerse::GpuResourceWriterBase> videoWriter;
    osg::ref_ptr<osgVerse::GpuResourceReaderWriterContainer> videoEncoder;
    osg::ref_ptr<osgVerse::GpuResourceDemuxerMuxerContainer> videoMuxer;

    // Initialize viewer first to get possible EGL context data from GraphicsWindow
    osg::ref_ptr<osg::MatrixTransform> root = new osg::MatrixTransform;
    osg::ref_ptr<osg::Node> sceneNode = osgDB::readNodeFiles(arguments);
    if (!sceneNode) sceneNode = osgDB::readNodeFile("axes.osgt");
    if (sceneNode.valid()) root->addChild(sceneNode.get());

    float videoAspect = 16.0f / 9.0f;
    osgViewer::Viewer viewer;
    viewer.addEventHandler(new osgViewer::StatsHandler);
    viewer.addEventHandler(new osgViewer::WindowSizeHandler);
    osg::ref_ptr<osgGA::TrackballManipulator> manipulator = new osgGA::TrackballManipulator;
    manipulator->setHomePosition(osg::Vec3(0.0f, 0.0f, 1.8f), osg::Vec3(), osg::Y_AXIS);
    viewer.setCameraManipulator(manipulator.get());
    viewer.setSceneData(root.get());
    viewer.setUpViewOnSingleScreen(0);
    viewer.setThreadingModel(osgViewer::Viewer::SingleThreaded);

#if defined(VERSE_WITH_CUDA) || defined(VERSE_WITH_MUSA)
    CUcontext inputContext = osgVerse::CudaAlgorithm::initializeContext(0);
#else
    osgVerse::GraphicsWindowHandle* H = getEglHandle(viewer.getCamera()->getGraphicsContext());
    if (!H || (H && !H->eglDisplay))
    {
        OSG_WARN << "No Cuda or EGL context found. No method to play video on GPU device." << std::endl;
        return 0;
    }
    void* inputContext = H->eglDisplay;
#endif

    // Test, encode or decode video
    osgDB::Options* opt = new osgDB::Options; opt->setPluginData("Context", inputContext);
    if (testMode)
    {   // Show a test image to see if external-texture can work
        osg::ref_ptr<osgVerse::GpuResourceReaderBase> defReader = new osgVerse::GpuResourceReaderBase(inputContext);
        defReader->setDefaultTestImage(osgDB::readImageFile(testImg));
        
        // Create the texture
        videoTexture = new osgVerse::ExternalTexture2D;
        videoTexture->setResourceReader(defReader.get());
        videoTexture->setFilter(osg::Texture::MIN_FILTER, osg::Texture::LINEAR);
        videoTexture->setFilter(osg::Texture::MAG_FILTER, osg::Texture::LINEAR);
    }
    else if (recordeMode)
    {   // Encode and output video
        osg::ref_ptr<osgDB::Options> encOptions = new osgDB::Options;
        encOptions->setPluginData("Context", inputContext);
        encOptions->setPluginStringData("Codec", codecName);
        encOptions->setPluginStringData("Bitrate", "6000000");
        encOptions->setPluginStringData("FrameRate", "30");
        osg::Object* encoderObj = NULL;
#if defined(VERSE_WITH_CUDA)
        encoderObj = osgDB::readObjectFile("encoder.codec_nv", encOptions.get());
#elif defined(VERSE_WITH_MUSA)
        encoderObj = osgDB::readObjectFile("encoder.codec_mt", encOptions.get());
#else
        encoderObj = osgDB::readObjectFile("encoder.codec_va", encOptions.get());
#endif
        videoEncoder = dynamic_cast<osgVerse::GpuResourceReaderWriterContainer*>(encoderObj);
        if (!videoEncoder.valid() || !videoEncoder->getWriter())
        {
            OSG_WARN << "No encoder found for video recording" << std::endl;
            return 0;
        }

        osg::ref_ptr<osgDB::Options> muxOptions = new osgDB::Options;
        muxOptions->setPluginStringData("Output", file);
        muxOptions->setPluginStringData("Codec", codecName);
        muxOptions->setPluginStringData("FrameRate", "30");
        osg::Object* muxerObj = osgDB::readObjectFile("muxer.mp4.verse_video", muxOptions.get());
        videoMuxer = dynamic_cast<osgVerse::GpuResourceDemuxerMuxerContainer*>(muxerObj);
        if (!videoMuxer.valid() || !videoMuxer->getMuxer())
        {
            OSG_WARN << "No muxer found for video file: " << file << std::endl;
            return 0;
        }

        videoWriter = videoEncoder->getWriter();
        if (!videoWriter->openResource(videoMuxer->getMuxer()))
            OSG_WARN << "Failed to open video writer: " << file << std::endl;
        viewer.getCamera()->setFinalDrawCallback(videoWriter.get());
    }
    else
    {   // Decode and play video
        osgVerse::GpuResourceReaderWriterContainer* container =
#if defined(VERSE_WITH_CUDA)
            dynamic_cast<osgVerse::GpuResourceReaderWriterContainer*>(osgDB::readObjectFile("decoder.codec_nv", opt));
#elif defined(VERSE_WITH_MUSA)
            dynamic_cast<osgVerse::GpuResourceReaderWriterContainer*>(osgDB::readObjectFile("decoder.codec_mt", opt));
#else
            dynamic_cast<osgVerse::GpuResourceReaderWriterContainer*>(osgDB::readObjectFile("decoder.codec_va", opt));
#endif
        if (!container)
        {
            OSG_WARN << "No decoder found for video playing" << std::endl;
            return 0;
        }

        osg::ref_ptr<osgDB::Options> readerOpts;
        if (!readerOptions.empty()) readerOpts = new osgDB::Options(readerOptions);
        osgVerse::GpuResourceDemuxerMuxerContainer* videoReader = dynamic_cast<osgVerse::GpuResourceDemuxerMuxerContainer*>(
            readerOpts.valid() ? osgDB::readObjectFile(file, readerOpts.get())
                               : osgDB::readObjectFile(file));
        if (!videoReader)
        {
            OSG_WARN << "No demuxer found for video file: " << file << std::endl;
            return 0;
        }
        if (videoReader->getDemuxer() &&
            videoReader->getDemuxer()->getWidth() > 0 && videoReader->getDemuxer()->getHeight() > 0)
            videoAspect = (float)videoReader->getDemuxer()->getWidth() /
                          (float)videoReader->getDemuxer()->getHeight();

        // Create the texture
        videoTexture = new osgVerse::ExternalTexture2D;
        videoTexture->setResourceReader(container->getReader());
        if (!container->getReader()->openResource(videoReader))
            OSG_WARN << "Failed to open video demuxer: " << file << std::endl;
        videoTexture->setFilter(osg::Texture::MIN_FILTER, osg::Texture::LINEAR);
        videoTexture->setFilter(osg::Texture::MAG_FILTER, osg::Texture::LINEAR);

        // Add audio container if needed
        container->getReader()->setAudioContainer(osgVerse::AudioPlayer::instance());
    }

    // Set up scene graph: center the video quad in the XY plane so it faces the default camera
    if (videoTexture.valid())
    {
        float halfH = 0.45f, halfW = halfH * videoAspect;
        if (halfW > 0.8f) { halfW = 0.8f; halfH = halfW / videoAspect; }
        osg::Geometry* quad = osg::createTexturedQuadGeometry(
            osg::Vec3(-halfW, -halfH, 0.0f), osg::X_AXIS * (halfW * 2.0f),
            osg::Y_AXIS * (halfH * 2.0f), 0.0f, 1.0f, 1.0f, 0.0f);
        quad->getOrCreateStateSet()->setTextureAttributeAndModes(0, videoTexture.get());

        osg::ref_ptr<osg::Geode> geode = new osg::Geode;
        geode->addDrawable(quad); root->addChild(geode.get());
#if defined(OSG_GLES2_AVAILABLE) || defined(OSG_GLES3_AVAILABLE) || defined(OSG_GL3_AVAILABLE)
        root->getOrCreateStateSet()->setAttribute(osgVerse::createDefaultProgram("baseTexture"));
        root->getOrCreateStateSet()->addUniform(new osg::Uniform("baseTexture", (int)0));
#endif
    }
    viewer.home();
    int frameCount = 0;
    while (!viewer.done())
    {
        viewer.frame();
        if (maxFrames > 0 && ++frameCount >= maxFrames) break;
    }

    if (videoWriter.valid())
    {
        viewer.getCamera()->setFinalDrawCallback(NULL);
        videoWriter->closeResource();
        videoWriter = NULL; videoMuxer = NULL; videoEncoder = NULL;
    }
    if (videoTexture.valid()) videoTexture->releaseGpuData();
#if defined(VERSE_WITH_CUDA) || defined(VERSE_WITH_MUSA)
    osgVerse::CudaAlgorithm::deinitializeContext(inputContext);
#endif
    return 0;
}
