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
#include <musa.h>
#include <musaGL.h>
#include <chrono>
#include <cstddef>
#include <cstdlib>

#include "pipeline/MusaUtils/ColorSpace.h"
#include "pipeline/ExternalTexture2D.h"
#include "MtDecoder/MtDecoder.h"

// YUV -> BGRA conversion kernels compiled in pipeline/MusaUtils/ColorSpace.mu
template <class COLOR32>
void Nv12ToColor32(uint8_t *dpNv12, int nNv12Pitch, uint8_t *dpBgra, int nBgraPitch,
                   int nWidth, int nHeight, int iMatrix = 0);
template <class COLOR32>
void YUV444ToColor32(uint8_t *dpYUV444, int nPitch, uint8_t *dpBgra, int nBgraPitch,
                     int nWidth, int nHeight, int iMatrix = 0);
template <class COLOR32>
void P016ToColor32(uint8_t *dpP016, int nP016Pitch, uint8_t *dpBgra, int nBgraPitch,
                   int nWidth, int nHeight, int iMatrix = 4);
template <class COLOR32>
void YUV444P16ToColor32(uint8_t *dpYUV444, int nPitch, uint8_t *dpBgra, int nBgraPitch,
                        int nWidth, int nHeight, int iMatrix = 4);

class MtResourceReader : public osgVerse::GpuResourceReaderBase
{
public:
    MtResourceReader(CUcontext cu)
        : osgVerse::GpuResourceReaderBase(cu), _decoder(NULL), _numFrames(0), _eos(false)
    { _pixelFormat = GL_RGBA; }  // kernels output RGBA32, works under GL/GLES/GLCORE

    virtual ~MtResourceReader()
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
                _decoder = new MtDecoder(H->cuContext, true, (musaVideoCodec)_demuxer->getVideoCodec());
                _width = (_demuxer->getWidth() + 1) & ~1; _height = _demuxer->getHeight();
                if (_testImage.valid() && _testImage->valid()) _testImage->scaleImage(_width, _height, 1);
            }
        }
        _numFrames = 0; _eos = false; return true;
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
                _decoder = new MtDecoder(H->cuContext, true, (musaVideoCodec)_demuxer->getVideoCodec());
            }
        }

        if (_width < 1 || _height < 1)
        { _width = (_demuxer->getWidth() + 1) & ~1; _height = _demuxer->getHeight(); }

        CUdeviceptr deviceFrame = 0;
        uint8_t *video = NULL, *frame = NULL; long long pts = 0;
        int videoBytes = 0, frameReturned = 0, matrixData = 0, pitch = _width * 4;
        if (!_demuxer || !_decoder || !_vendorStatus) { setState(INVALID); return; }

        bool gotPacket = _demuxer->demux(&video, &videoBytes, &pts);
        if (gotPacket)
            frameReturned = _decoder->Decode(video, videoBytes);
        else if (!_eos)
        {
            _eos = true;  // end of stream: flush remaining reordered pictures
            frameReturned = _decoder->Decode(NULL, 0);
        }

        if (!_numFrames && frameReturned)
            OSG_NOTICE << "[MtResourceReader] " << _decoder->GetVideoInfo() << std::endl;

        if (frameReturned > 0)
        {
            CudaResourceHandle* H = static_cast<CudaResourceHandle*>(_handle.get());
            muCtxSetCurrent(H->cuContext);
        }
        for (int i = 0; i < frameReturned; i++)
        {
            frame = _decoder->GetFrame();
            if (!getDeviceFrameBuffer(&deviceFrame, &pitch)) continue;
            matrixData = _decoder->GetVideoFormatInfo().video_signal_description.matrix_coefficients;

            musaVideoSurfaceFormat format = _decoder->GetOutputFormat();
            if (_decoder->GetBitDepth() == 8)
            {
                if (format == musaVideoSurfaceFormat_YUV444)
                    YUV444ToColor32<RGBA32>(frame, _decoder->GetWidth(), (uint8_t*)deviceFrame, pitch,
                                            _decoder->GetWidth(), _decoder->GetHeight(), matrixData);
                else if (format == musaVideoSurfaceFormat_NV12)
                    Nv12ToColor32<RGBA32>(frame, _decoder->GetWidth(), (uint8_t*)deviceFrame, pitch,
                                          _decoder->GetWidth(), _decoder->GetHeight(), matrixData);
            }
            else
            {
                if (format == musaVideoSurfaceFormat_YUV444 || format == musaVideoSurfaceFormat_YUV444_16Bit)
                    YUV444P16ToColor32<RGBA32>(frame, 2 * _decoder->GetWidth(), (uint8_t*)deviceFrame, pitch,
                                               _decoder->GetWidth(), _decoder->GetHeight(), matrixData);
                else if (format == musaVideoSurfaceFormat_P016)
                    P016ToColor32<RGBA32>(frame, 2 * _decoder->GetWidth(), (uint8_t*)deviceFrame, pitch,
                                          _decoder->GetWidth(), _decoder->GetHeight(), matrixData);
            }
        }

        if (!gotPacket)
            setState(frameReturned > 0 ? PLAYING : STOPPED);
        else
            setState(PLAYING);
        _numFrames += frameReturned;
    }

protected:
    MtDecoder* _decoder;
    int _numFrames;
    bool _eos;
};

class ReaderWriterCodecMT : public osgDB::ReaderWriter
{
public:
    ReaderWriterCodecMT()
    {
        supportsExtension("codec_mt", "Pseudo file extension, used to select the plugin.");
        supportsOption("Context", "MUSA context to use, must set it to correctly processing data");
    }

    virtual ~ReaderWriterCodecMT()
    {
    }

    virtual const char* className() const
    { return "[osgVerse] Video codec plugin depending on Moore Threads Video Decode SDK"; }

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
                OSG_FATAL << "[ReaderWriterCodecMT] Encoding is not implemented yet" << std::endl;
                return ReadResult::ERROR_IN_READING_FILE;
            }
            else
                container->setReader(new MtResourceReader((CUcontext)context));
            return container.get();
        }
        return ReadResult::FILE_NOT_FOUND;
    }
};

// Now register with Registry to instantiate the above reader/writer.
REGISTER_OSGPLUGIN(codec_mt, ReaderWriterCodecMT)
