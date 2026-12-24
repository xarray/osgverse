#include <osg/io_utils>
#include <osg/GL>
#include <osg/GLExtensions>
#include <osg/GraphicsContext>
#include <osg/UserDataContainer>
#include <osg/Geometry>
#include <osg/MatrixTransform>
#include <osg/ImageStream>
#include <osgDB/FileNameUtils>
#include <osgDB/FileUtils>
#include <osgDB/Options>
#include <osgDB/Registry>
#include <osgDB/Archive>
#if defined(OSG_GLES2_AVAILABLE) || defined(OSG_GLES3_AVAILABLE) || defined(OSG_GL3_AVAILABLE)
#   define __GL_H__  // don't include GL/gl.h (conflicts with glcorearb.h in core builds)
#endif
#include <cuda.h>
#include <cudaGL.h>
#include <chrono>
#include <cstddef>
#include <cstdlib>

#include "pipeline/CudaUtils/ColorSpace.h"
#include "pipeline/ExternalTexture2D.h"
#include "Utils/NvCodecUtils.h"
#if defined(NV_DECODER)
#   include "NvDecoder/NvDecoder.h"
#   include "Common/AppDecUtils.h"
#endif
#if defined(NV_ENCODER)
#   include "NvEncoder/NvEncoder.h"
#   include "NvEncoder/NvEncoderCuda.h"
#endif
simplelogger::Logger* logger = simplelogger::LoggerFactory::CreateConsoleLogger();

#if defined(NV_DECODER)
class CuvidResourceReader : public osgVerse::GpuResourceReaderBase
{
public:
    CuvidResourceReader(CUcontext cu)
        : osgVerse::GpuResourceReaderBase(cu), _numFrames(0)
    { _decoder = NULL; }

    virtual ~CuvidResourceReader()
    { if (_decoder != NULL) delete _decoder; }

    virtual bool openResource(Demuxer* demuxer)
    {
        if (_decoder != NULL) delete _decoder; _decoder = NULL;
        _demuxer = demuxer; if (!demuxer) return false;

        if (getResourceType() == RES_CUDA)
        {
            CudaResourceHandle* H = static_cast<CudaResourceHandle*>(_handle.get());
            if (_demuxer->getVideoCodec() != osgVerse::CODEC_INVALID)
            {
                _decoder = new NvDecoder(H->cuContext, true, (cudaVideoCodec)_demuxer->getVideoCodec());
                _width = (_demuxer->getWidth() + 1) & ~1; _height = _demuxer->getHeight();
                if (_testImage.valid() && _testImage->valid()) _testImage->scaleImage(_width, _height, 1);
            }
        }
        _numFrames = 0; return true;
    }

    virtual void releaseGpu()
    {
        if (getResourceType() == RES_CUDA)
        {
            _demuxer = NULL;
            if (_decoder != NULL) delete _decoder; _decoder = NULL;
        }
        osgVerse::GpuResourceReaderBase::releaseGpu();
    }

    virtual void operator()(osg::StateAttribute* sa, osg::NodeVisitor* nv)
    {
        if (_demuxer && !_decoder)
        {
            if (_demuxer->getVideoCodec() == osgVerse::CODEC_INVALID) return;
            if (getResourceType() == RES_CUDA)
            {
                CudaResourceHandle* H = static_cast<CudaResourceHandle*>(_handle.get());
                _decoder = new NvDecoder(H->cuContext, true, (cudaVideoCodec)_demuxer->getVideoCodec());
            }
        }
        
        if (_width < 1 || _height < 1)
        { _width = (_demuxer->getWidth() + 1) & ~1; _height = _demuxer->getHeight(); }

        CUdeviceptr deviceFrame = 0;
        uint8_t *video = NULL, *frame = NULL; long long pts = 0;
        int videoBytes = 0, frameReturned = 0, matrixData = 0, pitch = _width * 4;
        if (!_demuxer || !_decoder || !_vendorStatus) { setState(INVALID); return; }
        if (!_demuxer->demux(&video, &videoBytes, &pts)) { setState(PENDING); return; }

        frameReturned = _decoder->Decode(video, videoBytes);
        if (!_numFrames && frameReturned)
            OSG_NOTICE << "[CuvidResourceReader] " << _decoder->GetVideoInfo() << std::endl;
        if (videoBytes > 0 && !frameReturned)
        {
            OSG_INFO << "[CuvidResourceReader] Failed to decode frame (" << _width << "x"
                     << _height << "), bytes = " << videoBytes << std::endl;
        }

        for (int i = 0; i < frameReturned; i++)
        {
            frame = _decoder->GetFrame();
            if (!getDeviceFrameBuffer(&deviceFrame, &pitch)) continue;
            matrixData = _decoder->GetVideoFormatInfo().video_signal_description.matrix_coefficients;

            cudaVideoSurfaceFormat format = _decoder->GetOutputFormat();
            if (_decoder->GetBitDepth() == 8)
            {
                if (format == cudaVideoSurfaceFormat_YUV444)
                    YUV444ToColor32<BGRA32>(frame, _decoder->GetWidth(), (uint8_t*)deviceFrame, pitch,
                                            _decoder->GetWidth(), _decoder->GetHeight(), matrixData);
                else if (format == cudaVideoSurfaceFormat_NV12)
                    Nv12ToColor32<BGRA32>(frame, _decoder->GetWidth(), (uint8_t*)deviceFrame, pitch,
                                          _decoder->GetWidth(), _decoder->GetHeight(), matrixData);
            }
            else
            {
                if (format == cudaVideoSurfaceFormat_YUV444 || format == cudaVideoSurfaceFormat_YUV444_16Bit)
                    YUV444P16ToColor32<BGRA32>(frame, 2 * _decoder->GetWidth(), (uint8_t*)deviceFrame, pitch,
                                               _decoder->GetWidth(), _decoder->GetHeight(), matrixData);
                else if (format == cudaVideoSurfaceFormat_P016)
                    P016ToColor32<BGRA32>(frame, 2 * _decoder->GetWidth(), (uint8_t*)deviceFrame, pitch,
                                          _decoder->GetWidth(), _decoder->GetHeight(), matrixData);
            }
        }

        if (videoBytes == 0) setState(STOPPED); else setState(PLAYING);
        _numFrames += frameReturned;
    }

protected:
    NvDecoder* _decoder;
    int _numFrames;
};
#endif

#if defined(NV_ENCODER)
class CuvidResourceWriter : public osgVerse::GpuResourceWriterBase
{
public:
    CuvidResourceWriter(CUcontext cu, osgVerse::VideoCodecType codec, int bitrate, int fps)
        : osgVerse::GpuResourceWriterBase(cu), _encoder(NULL), _pbo(0), _cuPboResource(NULL),
          _codec(codec), _bitrate(bitrate > 0 ? bitrate : 4000000), _fps(fps > 0 ? fps : 30),
          _width(0), _height(0), _frameCount(0), _failed(false)
    {}

    virtual ~CuvidResourceWriter()
    { closeResource(); }

    virtual bool openResource(Muxer* muxer)
    {
        if (!muxer) return false;
        _muxer = muxer;
        if (_codec != osgVerse::CODEC_H264 && _codec != osgVerse::CODEC_HEVC)
            _codec = osgVerse::CODEC_HEVC == muxer->getVideoCodec() ? osgVerse::CODEC_HEVC : osgVerse::CODEC_H264;
        double fps = muxer->getFrameRate();
        if (fps > 0.0) _fps = (int)(fps + 0.5);
        return true;
    }

    virtual void closeResource()
    {
        if (_encoder == NULL && _cuPboResource == NULL && !_muxer.valid()) return;
        cuCtxSetCurrent(_cuContext);
        if (_encoder != NULL)
        {
            try
            {
                std::vector<std::vector<uint8_t>> packets;
                _encoder->EndEncode(packets);
                if (_muxer.valid() && !_failed)
                    muxPackets(packets);
            }
            catch (const std::exception& e)
            {
                OSG_WARN << "[CuvidResourceWriter] Failed to flush encoder: " << e.what() << std::endl;
            }
            delete _encoder; _encoder = NULL;
        }
        if (_cuPboResource != NULL)
        {
            cuGraphicsUnregisterResource(_cuPboResource);
            _cuPboResource = NULL;
        }
        if (_pbo != 0 && _gc.valid() && _gc->makeCurrent())
        {
            osg::State* gcState = _gc->getState();
            osg::GLExtensions* ext = gcState ? gcState->get<osg::GLExtensions>() : NULL;
            if (ext) { ext->glDeleteBuffers(1, &_pbo); _pbo = 0; }
        }
        if (_muxer.valid()) _muxer->close();
        setState(STOPPED);
        osgVerse::GpuResourceWriterBase::closeResource();
    }

    virtual void operator()(osg::RenderInfo& renderInfo) const
    {
        if (_failed || !_muxer.valid()) return;
        osg::Camera* cam = renderInfo.getCurrentCamera();
        osg::GraphicsContext* gc = cam ? cam->getGraphicsContext() : NULL;
        int width = 800, height = 600;
        if (gc && gc->getTraits())
        {
            width = gc->getTraits()->width; height = gc->getTraits()->height;
        }
        width &= ~1; height &= ~1;
        if (width < 16 || height < 16) return;

        osg::State* state = renderInfo.getState();
        if (!state) return;
        if (_gc.get() != gc) _gc = gc;
#if OSG_VERSION_GREATER_THAN(3, 3, 2)
        osg::GLExtensions* ext = state->get<osg::GLExtensions>();
#else
        osg::GLBufferObject::Extensions* ext = osg::GLBufferObject::getExtensions(state->getContextID(), true);
#endif
        if (!ext) return;

        if (_encoder == NULL || width != _width || height != _height)
        {
            if (!createResources(width, height, ext))
            {
                _failed = true; setState(STOPPED); return;
            }
        }

        cuCtxSetCurrent(_cuContext);
#if !defined(OSG_GLES1_AVAILABLE) && !defined(OSG_GLES2_AVAILABLE)
        glReadBuffer(GL_BACK);
#endif
        glPixelStorei(GL_PACK_ALIGNMENT, 4);
        ext->glBindBuffer(GL_PIXEL_PACK_BUFFER, _pbo);
        glReadPixels(0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
        ext->glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);

        if (cuGraphicsMapResources(1, &_cuPboResource, 0) != CUDA_SUCCESS)
        {
            OSG_WARN << "[CuvidResourceWriter] Failed to map GL PBO for CUDA" << std::endl;
            return;
        }

        CUdeviceptr srcDev = 0; size_t srcSize = 0;
        cuGraphicsResourceGetMappedPointer(&srcDev, &srcSize, _cuPboResource);
        const NvEncInputFrame* input = _encoder->GetNextInputFrame();
        if (srcDev != 0 && input && input->inputPtr)
        {
            RGBA32ToNv12((uint8_t*)srcDev, width * 4, (uint8_t*)input->inputPtr, (int)input->pitch,
                         width, height, (int)input->chromaOffsets[0], ColorSpaceStandard_BT709, 1);
            cuCtxSynchronize();
        }
        cuGraphicsUnmapResources(1, &_cuPboResource, 0);

        std::vector<std::vector<uint8_t>> packets;
        NV_ENC_PIC_PARAMS picParams = { NV_ENC_PIC_PARAMS_VER };
        if (_frameCount == 0) picParams.encodePicFlags = NV_ENC_PIC_FLAG_FORCEIDR;
        try
        {
            _encoder->EncodeFrame(packets, &picParams);
            muxPackets(packets);
        }
        catch (const std::exception& e)
        {
            OSG_WARN << "[CuvidResourceWriter] Failed to encode frame: " << e.what() << std::endl;
            _failed = true; setState(STOPPED); return;
        }

        ++_frameCount;
        if ((_frameCount % 100) == 0)
        {
            OSG_NOTICE << "[CuvidResourceWriter] Encoded " << _frameCount << " frames ("
                       << width << "x" << height << ", " << (_codec == osgVerse::CODEC_HEVC ? "HEVC" : "H264")
                       << ", last packets = " << packets.size() << ")" << std::endl;
        }
    }

protected:
    static long long currentTimeMs()
    {
        return (long long)std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::system_clock::now().time_since_epoch()).count();
    }

    static bool isKeyFramePacket(osgVerse::VideoCodecType codec, const std::vector<uint8_t>& data)
    {
        for (size_t i = 0; i + 3 < data.size(); ++i)
        {
            if (data[i] == 0 && data[i + 1] == 0 &&
                (data[i + 2] == 1 || (data[i + 2] == 0 && i + 3 < data.size() && data[i + 3] == 1)))
            {
                size_t pos = (data[i + 2] == 1) ? (i + 3) : (i + 4);
                if (pos < data.size())
                {
                    if (codec == osgVerse::CODEC_HEVC)
                    {
                        int type = (data[pos] >> 1) & 0x3F;
                        if (type >= 16 && type <= 21) return true;  // BLA/IDR/CRA
                    }
                    else if ((data[pos] & 0x1F) == 5) return true;  // H264 IDR
                }
            }
        }
        return false;
    }

    void muxPackets(const std::vector<std::vector<uint8_t>>& packets) const
    {
        long long ts = currentTimeMs();
        for (size_t i = 0; i < packets.size(); ++i)
        {
            if (packets[i].empty()) continue;
            bool key = isKeyFramePacket(_codec, packets[i]);
            if (!_muxer->mux(packets[i].data(), packets[i].size(), ts, ts, key))
            {
                OSG_WARN << "[CuvidResourceWriter] Muxer rejected an encoded packet ("
                         << packets[i].size() << " bytes)" << std::endl;
            }
        }
    }

    bool createResources(int width, int height, osg::GLExtensions* ext) const
    {
        cuCtxSetCurrent(_cuContext);
        if (_encoder != NULL) { delete _encoder; _encoder = NULL; }
        if (_cuPboResource != NULL)
        {
            cuGraphicsUnregisterResource(_cuPboResource);
            _cuPboResource = NULL;
        }
        if (_pbo != 0)
        {
            ext->glDeleteBuffers(1, &_pbo);
            _pbo = 0;
        }

        _width = width; _height = height;
        ext->glGenBuffers(1, &_pbo);
        ext->glBindBuffer(GL_PIXEL_PACK_BUFFER, _pbo);
        ext->glBufferData(GL_PIXEL_PACK_BUFFER, (ptrdiff_t)width * height * 4, NULL, GL_STREAM_READ);
        ext->glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
        // NONE is required here: READ_ONLY stalled cuGraphicsMapResources on the second frame
        CUresult result = cuGraphicsGLRegisterBuffer(&_cuPboResource, _pbo, CU_GRAPHICS_REGISTER_FLAGS_NONE);
        if (result != CUDA_SUCCESS)
        {
            OSG_WARN << "[CuvidResourceWriter] Failed to register GL PBO with CUDA: " << (int)result << std::endl;
            ext->glDeleteBuffers(1, &_pbo); _pbo = 0;
            return false;
        }

        try
        {
            _encoder = new NvEncoderCuda(_cuContext, (uint32_t)width, (uint32_t)height,
                                         NV_ENC_BUFFER_FORMAT_NV12, 0, false, false, false);
            NV_ENC_INITIALIZE_PARAMS params = {};
            NV_ENC_CONFIG config = {};
            params.version = NV_ENC_INITIALIZE_PARAMS_VER;
            params.encodeConfig = &config;
            GUID codecGuid = (_codec == osgVerse::CODEC_HEVC) ? NV_ENC_CODEC_HEVC_GUID : NV_ENC_CODEC_H264_GUID;
            _encoder->CreateDefaultEncoderParams(&params, codecGuid, NV_ENC_PRESET_P4_GUID, NV_ENC_TUNING_INFO_LOW_LATENCY);
            params.encodeWidth = width; params.encodeHeight = height;
            params.darWidth = width; params.darHeight = height;
            params.maxEncodeWidth = width; params.maxEncodeHeight = height;
            params.frameRateNum = (uint32_t)_fps; params.frameRateDen = 1;

            NV_ENC_CONFIG* ec = params.encodeConfig;
            ec->gopLength = (uint32_t)(_fps * 2);
            ec->frameIntervalP = 1;
            ec->rcParams.rateControlMode = NV_ENC_PARAMS_RC_CBR;
            ec->rcParams.averageBitRate = (uint32_t)_bitrate;
            ec->rcParams.maxBitRate = (uint32_t)_bitrate;
            ec->rcParams.vbvBufferSize = 0;
            ec->rcParams.vbvInitialDelay = 0;
            ec->rcParams.enableLookahead = 0;
            ec->rcParams.lookaheadDepth = 0;
            ec->rcParams.zeroReorderDelay = 1;

            NV_ENC_CONFIG_H264_VUI_PARAMETERS* vui = NULL;
            if (_codec == osgVerse::CODEC_HEVC)
            {
                ec->encodeCodecConfig.hevcConfig.idrPeriod = ec->gopLength;
                ec->encodeCodecConfig.hevcConfig.repeatSPSPPS = 1;
                vui = &ec->encodeCodecConfig.hevcConfig.hevcVUIParameters;
            }
            else
            {
                ec->encodeCodecConfig.h264Config.idrPeriod = ec->gopLength;
                ec->encodeCodecConfig.h264Config.repeatSPSPPS = 1;
                vui = &ec->encodeCodecConfig.h264Config.h264VUIParameters;
            }
            vui->videoSignalTypePresentFlag = 1;
            vui->videoFormat = NV_ENC_VUI_VIDEO_FORMAT_COMPONENT;
            vui->videoFullRangeFlag = 0;
            vui->colourDescriptionPresentFlag = 1;
            vui->colourPrimaries = NV_ENC_VUI_COLOR_PRIMARIES_BT709;
            vui->transferCharacteristics = NV_ENC_VUI_TRANSFER_CHARACTERISTIC_BT709;
            vui->colourMatrix = NV_ENC_VUI_MATRIX_COEFFS_BT709;

            _encoder->CreateEncoder(&params);
            if (_muxer.valid()) _muxer->setVideoInfo(_codec, width, height);
            setState(RECORDING);
            OSG_NOTICE << "[CuvidResourceWriter] NVENC initialized: "
                       << (_codec == osgVerse::CODEC_HEVC ? "HEVC" : "H264") << " "
                       << width << "x" << height << " @" << _fps << "fps, bitrate = "
                       << _bitrate << " bps" << std::endl;
            return true;
        }
        catch (const std::exception& e)
        {
            OSG_WARN << "[CuvidResourceWriter] NVENC initialization failed: " << e.what() << std::endl;
            if (_encoder != NULL) { delete _encoder; _encoder = NULL; }
            if (_cuPboResource != NULL)
            {
                cuGraphicsUnregisterResource(_cuPboResource);
                _cuPboResource = NULL;
            }
            if (_pbo != 0) { ext->glDeleteBuffers(1, &_pbo); _pbo = 0; }
            return false;
        }
    }

    mutable NvEncoderCuda* _encoder;
    mutable GLuint _pbo;
    mutable CUgraphicsResource _cuPboResource;
    mutable osg::observer_ptr<osg::GraphicsContext> _gc;
    osgVerse::VideoCodecType _codec;
    int _bitrate, _fps;
    mutable int _width, _height;
    mutable unsigned long long _frameCount;
    mutable bool _failed;
};
#endif

class ReaderWriterCodecNV : public osgDB::ReaderWriter
{
public:
    ReaderWriterCodecNV()
    {
        supportsExtension("codec_nv", "Pseudo file extension, used to select the plugin.");
        supportsOption("Context", "Cuda context to use, must set it to correctly processing data");
    }

    virtual ~ReaderWriterCodecNV()
    {
    }

    virtual const char* className() const
    { return "[osgVerse] Video codec plugin depending on NVIDIA Video Codec SDK"; }

    virtual ReadResult readObject(const std::string& path, const osgDB::Options* options = NULL) const
    {
        std::string fileName(path);
        std::string ext = osgDB::getLowerCaseFileExtension(path);
        if (!acceptsExtension(ext)) return ReadResult::FILE_NOT_HANDLED;

        const void* context = (options ? options->getPluginData("Context") : NULL);
        if (context != NULL)
        {
            osg::ref_ptr<osgVerse::GpuResourceReaderWriterContainer> container =
                new osgVerse::GpuResourceReaderWriterContainer;
            std::transform(fileName.begin(), fileName.end(), fileName.begin(), tolower);
            if (fileName.find("encode") != std::string::npos)
            {
#if defined(NV_ENCODER)
                osgVerse::VideoCodecType codec = osgVerse::CODEC_H264;
                int bitrate = 4000000, fps = 30;
                if (options)
                {
                    std::string codecName = options->getPluginStringData("Codec");
                    if (codecName == "H265" || codecName == "HEVC" || codecName == "h265" || codecName == "hevc")
                        codec = osgVerse::CODEC_HEVC;
                    std::string bitrateText = options->getPluginStringData("Bitrate");
                    if (!bitrateText.empty()) bitrate = atoi(bitrateText.c_str());
                    std::string fpsText = options->getPluginStringData("FrameRate");
                    if (!fpsText.empty()) fps = atoi(fpsText.c_str());
                }
                if (fileName.find("265") != std::string::npos || fileName.find("hevc") != std::string::npos)
                    codec = osgVerse::CODEC_HEVC;
                container->setWriter(new CuvidResourceWriter((CUcontext)context, codec, bitrate, fps));
#else
                OSG_FATAL << "[ReaderWriterCodecNV] NvEncoder dependency not found" << std::endl;
                return ReadResult::ERROR_IN_READING_FILE;
#endif
            }
            else
            {
#if defined(NV_DECODER)
                container->setReader(new CuvidResourceReader((CUcontext)context));
#else
                OSG_FATAL << "[ReaderWriterCodecNV] NvDecoder dependency not found" << std::endl;
                return ReadResult::ERROR_IN_READING_FILE;
#endif
            }
            return container.get();
        }
        return ReadResult::FILE_NOT_FOUND;
    }
};

// Now register with Registry to instantiate the above reader/writer.
REGISTER_OSGPLUGIN(codec_nv, ReaderWriterCodecNV)
