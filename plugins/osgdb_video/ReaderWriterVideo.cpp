#include <osg/io_utils>
#include <osg/UserDataContainer>
#include <osg/Geometry>
#include <osg/MatrixTransform>
#include <osg/ImageStream>
#include <osgDB/FileNameUtils>
#include <osgDB/FileUtils>
#include <osgDB/Options>
#include <osgDB/Registry>
#include <osgDB/Archive>
#include <cstdio>
#include <cstdlib>
#include <cstring>

extern "C"
{
    #define MINIMP4_IMPLEMENTATION
    #include <minimp4.h>
}
#include "pipeline/ExternalTexture2D.h"
#include "readerwriter/Utilities.h"

namespace osgVerse
{
    class MP4VideoDemuxer : public osgVerse::GpuResourceReaderBase::Demuxer
    {
    public:
        struct InputBuffer { uint8_t* buffer; size_t size; };

        MP4VideoDemuxer(const std::string& fileName)
        :   _videoTrack(NULL), _audioTrack(NULL), _currentOffset(0), _currentFrameBytes(0),
            _timestamp(0), _videoNum(0), _audioNum(0), _videoCodec(0), _samplePos(0),
            _width(0), _height(0), _fps(25.0), _headerSent(false)
        {
            _fileBuffer = loadFileData(fileName);
            if (_fileBuffer.empty()) { _demuxer = NULL; return; }
            else _demuxer = new MP4D_demux_t {};
            
            InputBuffer buffer { _fileBuffer.data(), _fileBuffer.size() };
            if (!MP4D_open(_demuxer, MP4VideoDemuxer::readCallback, &buffer, _fileBuffer.size()))
                { OSG_WARN << "[MP4VideoDemuxer] Failed to open " << fileName << std::endl; }
            else
            {
                for (int i = 0; i < _demuxer->track_count; ++i)
                {
                    MP4D_track_t* track = _demuxer->track + i; if (!track) continue;
                    if (track->handler_type == MP4D_HANDLER_TYPE_VIDE)
                        { _videoTrack = track; _videoNum = i; }
                    else if (track->handler_type == MP4D_HANDLER_TYPE_SOUN)
                        { _audioTrack = track; _audioNum = i; }
                }
                if (_videoTrack != NULL) { initVideoTrack(); prepareSpsPps(); }
                if (_audioTrack != NULL) initAudioTrack();
            }
        }

        static int readCallback(int64_t offset, void* buffer, size_t size, void* token)
        {
            InputBuffer* buf = (InputBuffer*)token;
            size_t to_copy = MINIMP4_MIN(size, (buf->size - offset - size));
            memcpy(buffer, buf->buffer + offset, to_copy);
            return to_copy != size;
        }

        virtual osgVerse::VideoCodecType getVideoCodec()
        {
            switch (_videoCodec)
            {
            case MP4_OBJECT_TYPE_AVC: return osgVerse::CODEC_H264;
            case MP4_OBJECT_TYPE_HEVC: return osgVerse::CODEC_HEVC;
            default: return osgVerse::CODEC_INVALID;
            }
        }

        virtual int getWidth() const { return _width; }
        virtual int getHeight() const { return _height; }
        virtual double getFrameRate() const { return _fps; }

        virtual bool demux(unsigned char** dataData, int* dataBytes, long long* pts)
        {
            if (_videoTrack != NULL && _samplePos < _videoTrack->sample_count)
            {
                if (_currentFrameBytes == 0)
                {
                    unsigned int frameBytes = 0, ts = 0, duration = 0;
                    MP4D_file_offset_t ofs = MP4D_frame_offset(
                        _demuxer, _videoNum, _samplePos, &frameBytes, &ts, &duration);
                    _currentOffset = ofs; _currentFrameBytes = frameBytes;
                    _timestamp = ts; _samplePos++;
                }
                
                unsigned char* buf = _fileBuffer.data() + _currentOffset;
                if (_currentFrameBytes > 0)
                {
                    uint32_t size = ((uint32_t)buf[0] << 24) | ((uint32_t)buf[1] << 16)
                                    | ((uint32_t)buf[2] << 8) | buf[3]; size += 4;
                    _current.resize(size); memcpy(_current.data(), buf, size);

                    unsigned char* bufOut = _current.data();
                    bufOut[0] = 0; bufOut[1] = 0; bufOut[2] = 0; bufOut[3] = 1;
                    _currentOffset += size;
                    if (_currentFrameBytes < size) _currentFrameBytes = 0;
                    else _currentFrameBytes -= size;

                    // Emit the avcC SPS/PPS in-band before the first slice so that hardware
                    // decoders (VAAPI needs them, NVDEC accepts them as well) can configure
                    // the decoder; MP4 samples themselves don't carry these parameter sets
                    if (!_headerSent && !_spsPps.empty())
                    {
                        _current.insert(_current.begin(), _spsPps.begin(), _spsPps.end());
                        _headerSent = true;
                    }
                    *dataData = _current.data(); *dataBytes = (int)_current.size();
                }
                if (pts) *pts = _timestamp; return true;
            }
            return false;
        }

    protected:
        virtual ~MP4VideoDemuxer()
        {
            if (_demuxer != NULL)
            { MP4D_close(_demuxer); delete _demuxer; }
        }

        void initVideoTrack()
        {
            _videoCodec = _videoTrack->object_type_indication;
            _width = _videoTrack->SampleDescription.video.width;
            _height = _videoTrack->SampleDescription.video.height;
        }

        void initAudioTrack()
        {
            // TODO
        }

        void prepareSpsPps()
        {
            // SPS/PPS helpers of minimp4 only support AVC; HEVC needs a different path
            if (_videoCodec != MP4_OBJECT_TYPE_AVC) return;
            for (int i = 0; ; ++i)
            {
                int bytes = 0;
                const void* sps = MP4D_read_sps(_demuxer, _videoNum, i, &bytes);
                if (sps == NULL || bytes <= 0) break;
                appendNal((const unsigned char*)sps, bytes);
            }
            for (int i = 0; ; ++i)
            {
                int bytes = 0;
                const void* pps = MP4D_read_pps(_demuxer, _videoNum, i, &bytes);
                if (pps == NULL || bytes <= 0) break;
                appendNal((const unsigned char*)pps, bytes);
            }
            //OSG_INFO << "[MP4VideoDemuxer] Inject " << _spsPps.size()
            //         << " bytes of SPS/PPS before the first video frame" << std::endl;
        }

        void appendNal(const unsigned char* data, int size)
        {
            static const unsigned char startCode[4] = { 0, 0, 0, 1 };
            _spsPps.insert(_spsPps.end(), startCode, startCode + 4);
            _spsPps.insert(_spsPps.end(), data, data + size);
        }

        std::vector<unsigned char> _fileBuffer, _current, _spsPps;
        MP4D_demux_t* _demuxer;
        MP4D_track_t* _videoTrack;
        MP4D_track_t* _audioTrack;
        uint64_t _currentOffset, _currentFrameBytes, _timestamp;
        unsigned int _videoNum, _audioNum;
        unsigned int _videoCodec;
        unsigned int _samplePos;
        int _width, _height;
        double _fps;
        bool _headerSent;
    };

    class MP4ResourceMuxer : public GpuResourceWriterBase::Muxer
    {
    public:
        MP4ResourceMuxer(const std::string& fileName, VideoCodecType codec = CODEC_H264,
                         int width = 0, int height = 0, double fps = 30.0)
        :   _file(NULL), _mux(NULL), _codec(codec), _width(width), _height(height), _fps(fps),
            _lastPts(0), _started(false)
        {
            _file = fopen(fileName.c_str(), "wb");
            if (_file) _mux = MP4E_open(0, 0, _file, MP4ResourceMuxer::writeCallback);
            if (!_mux)
            {
                OSG_WARN << "[MP4ResourceMuxer] Failed to open output file: " << fileName << std::endl;
                if (_file) { fclose(_file); _file = NULL; }
            }
        }

        virtual ~MP4ResourceMuxer() { close(); }

        bool isValid() const { return _mux != NULL; }
        virtual VideoCodecType getVideoCodec() { return _codec; }
        virtual int getWidth() { return _width; }
        virtual int getHeight() { return _height; }
        virtual double getFrameRate() const { return _fps; }

        virtual void setVideoInfo(VideoCodecType codec, int width, int height)
        { _codec = codec; _width = width; _height = height; }

        virtual bool mux(const unsigned char* data, size_t bytes, long long dts, long long pts, bool keyFrame)
        {
            if (!_mux || !data || bytes == 0) return false;
            if (!_started)
            {
                if (_width <= 0 || _height <= 0)
                {
                    OSG_WARN << "[MP4ResourceMuxer] Invalid frame size for MP4 output" << std::endl;
                    return false;
                }
                memset(&_h26xWriter, 0, sizeof(_h26xWriter));
                int err = mp4_h26x_write_init(&_h26xWriter, _mux, _width, _height,
                                              _codec == CODEC_HEVC ? 1 : 0);
                if (err != MP4E_STATUS_OK)
                {
                    OSG_WARN << "[MP4ResourceMuxer] Failed to initialize MP4 track: " << err << std::endl;
                    return false;
                }
                _started = true;
            }
            // Use actual capture interval when timestamps are available so that variable-rate
            // captures (e.g. 60Hz display with a 30fps encoder setting) still play at real speed
            unsigned duration = (unsigned)(90000.0 / (_fps > 0.0 ? _fps : 30.0) + 0.5);
            if (_lastPts > 0 && pts > _lastPts)
            {
                unsigned delta = (unsigned)((pts - _lastPts) * 90);
                if (delta > 0) duration = delta;
            }
            _lastPts = pts;
            int err = mp4_h26x_write_nal(&_h26xWriter, data, (int)bytes, duration);
            if (err != MP4E_STATUS_OK)
            {
                OSG_WARN << "[MP4ResourceMuxer] Failed to write video packet (" << bytes
                         << " bytes): " << err << std::endl;
                return false;
            }
            return true;
        }

        virtual void close()
        {
            if (_started) { mp4_h26x_write_close(&_h26xWriter); _started = false; }
            if (_mux) { MP4E_close(_mux); _mux = NULL; }
            if (_file) { fclose(_file); _file = NULL; }
        }

    protected:
        static int writeCallback(int64_t offset, const void* buffer, size_t size, void* token)
        {
            FILE* f = (FILE*)token; if (!f) return -1;
#if defined(_MSC_VER)
            if (_fseeki64(f, offset, SEEK_SET) != 0) return -1;
#else
            if (fseeko(f, (off_t)offset, SEEK_SET) != 0) return -1;
#endif
            return fwrite(buffer, 1, size, f) == size ? 0 : -1;
        }

        FILE* _file;
        MP4E_mux_t* _mux;
        mp4_h26x_writer_t _h26xWriter;
        VideoCodecType _codec;
        int _width, _height;
        double _fps;
        long long _lastPts;
        bool _started;
    };
}

class ReaderWriterVideo : public osgDB::ReaderWriter
{
public:
    ReaderWriterVideo()
    {
        supportsExtension("verse_video", "Pseudo file extension, used to select the plugin.");
        supportsExtension("mp4", "MPEG-4");
        supportsExtension("m4v", "MPEG-4");
    }

    virtual ~ReaderWriterVideo()
    {
    }

    virtual const char* className() const
    { return "[osgVerse] Common video format demuxer plugin"; }

    virtual ReadResult readObject(const std::string& file, const osgDB::Options* options = NULL) const
    {
        std::string ext = osgDB::getLowerCaseFileExtension(file);
        if (!acceptsExtension(ext)) return ReadResult::FILE_NOT_HANDLED;
        if (ext == "video" || ext == "verse_video")
            return readObject(osgDB::getNameLessExtension(file), options);

        // Pseudo file "muxer.mp4.verse_video" creates an MP4 muxer for GPU video writers.
        // Options: Output (file path), Codec (H264/H265), Width/Height (optional), FrameRate (optional)
        if (ext == "mp4" && osgDB::getSimpleFileName(file) == "muxer.mp4")
        {
            std::string output = options ? options->getPluginStringData("Output") : "";
            if (output.empty()) output = "record.mp4";
            std::string codecName = options ? options->getPluginStringData("Codec") : "";
            osgVerse::VideoCodecType codec = (codecName == "H265" || codecName == "HEVC" ||
                codecName == "h265" || codecName == "hevc") ? osgVerse::CODEC_HEVC : osgVerse::CODEC_H264;
            int width = 0, height = 0; double fps = 30.0;
            if (options)
            {
                std::string w = options->getPluginStringData("Width");
                std::string h = options->getPluginStringData("Height");
                std::string f = options->getPluginStringData("FrameRate");
                if (!w.empty()) width = atoi(w.c_str());
                if (!h.empty()) height = atoi(h.c_str());
                if (!f.empty()) fps = atof(f.c_str());
            }
            osg::ref_ptr<osgVerse::MP4ResourceMuxer> muxer =
                new osgVerse::MP4ResourceMuxer(output, codec, width, height, fps);
            if (!muxer->isValid()) return ReadResult::ERROR_IN_READING_FILE;
            osgVerse::GpuResourceDemuxerMuxerContainer* container =
                new osgVerse::GpuResourceDemuxerMuxerContainer;
            container->setMuxer(muxer.get()); return container;
        }

        osg::ref_ptr<osgVerse::MP4VideoDemuxer> demuxer = new osgVerse::MP4VideoDemuxer(file);
        if (demuxer->getWidth() > 0 && demuxer->getHeight() > 0)
        {
            osgVerse::GpuResourceDemuxerMuxerContainer* container =
                new osgVerse::GpuResourceDemuxerMuxerContainer;
            container->setDemuxer(demuxer.get()); return container;
        }
        return ReadResult::ERROR_IN_READING_FILE;
    }
};

// Now register with Registry to instantiate the above reader/writer.
REGISTER_OSGPLUGIN(verse_video, ReaderWriterVideo)
