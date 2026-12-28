#include "OnvifVideoDemuxer.h"

#include <osg/Notify>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstring>
#include <mutex>
#include <thread>

#ifdef VERSE_ONVIF_FFMPEG
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/avutil.h>
#include <libavutil/error.h>
#if LIBAVCODEC_VERSION_INT >= AV_VERSION_INT(58, 45, 100)
#   include <libavcodec/bsf.h>
#endif
}
#endif

namespace
{
    void setError(std::string* error, const std::string& message)
    { if (error) *error = message; }

    std::string lowerText(std::string text)
    {
        for (size_t i = 0; i < text.size(); ++i)
            text[i] = (char)std::tolower((unsigned char)text[i]);
        return text;
    }

    bool hasAnnexBStartCode(const unsigned char* data, int size)
    {
        if (!data || size < 4) return false;
        for (int i = 0; i + 3 < size; ++i)
        {
            if (data[i] == 0 && data[i + 1] == 0 &&
                (data[i + 2] == 1 || (data[i + 2] == 0 && i + 3 < size && data[i + 3] == 1)))
                return true;
        }
        return false;
    }
}

namespace osgVerse
{
    struct OnvifVideoDemuxer::Impl
    {
#ifdef VERSE_ONVIF_FFMPEG
        AVFormatContext* format = NULL;
        AVPacket* packet = NULL;
        AVPacket* filtered = NULL;
        AVBSFContext* bsf = NULL;
        int videoStream = -1;
        double timeBase = 0.0;
        std::vector<unsigned char> extradata;
        bool extradataAnnexB = false;
#else
        int dummy = 0;
#endif
        bool reconnectPending = false;
        std::chrono::steady_clock::time_point lastReconnect;
        Impl() {}
    };

#ifdef VERSE_ONVIF_FFMPEG
    namespace
    {
        std::string ffErrorText(int code)
        {
            char buffer[AV_ERROR_MAX_STRING_SIZE] = {0};
            av_strerror(code, buffer, sizeof(buffer));
            return buffer;
        }

        VideoCodecType mapCodec(AVCodecID codec)
        {
            switch (codec)
            {
            case AV_CODEC_ID_MPEG1VIDEO: return CODEC_MPEG1;
            case AV_CODEC_ID_MPEG2VIDEO: return CODEC_MPEG2;
            case AV_CODEC_ID_MPEG4:      return CODEC_MPEG4;
            case AV_CODEC_ID_WMV3:
            case AV_CODEC_ID_VC1:        return CODEC_VC1;
            case AV_CODEC_ID_H264:       return CODEC_H264;
            case AV_CODEC_ID_HEVC:       return CODEC_HEVC;
            case AV_CODEC_ID_MJPEG:      return CODEC_JPEG;
            case AV_CODEC_ID_VP8:        return CODEC_VP8;
            case AV_CODEC_ID_VP9:        return CODEC_VP9;
            case AV_CODEC_ID_AV1:        return CODEC_AV1;
            default:                     return CODEC_INVALID;
            }
        }

        int interruptCallback(void* opaque)
        {
            std::atomic<bool>* stop = static_cast<std::atomic<bool>*>(opaque);
            return (stop && stop->load()) ? 1 : 0;
        }
    }

    OnvifVideoDemuxer::OnvifVideoDemuxer()
    :   _impl(new Impl), _rtspTransport("tcp"), _timeoutSeconds(10),
        _videoCodec(CODEC_INVALID), _width(0), _height(0), _frameRate(0.0),
        _stop(false), _liveSource(false)
    {
        static std::once_flag initFlag;
        std::call_once(initFlag, []() { avformat_network_init(); });
    }

    OnvifVideoDemuxer::~OnvifVideoDemuxer()
    {
        requestStop();
        closeInternal();
    }

    void OnvifVideoDemuxer::requestStop()
    { _stop.store(true); }

    void OnvifVideoDemuxer::closeInternal()
    {
        if (!_impl) return;
#ifdef VERSE_ONVIF_FFMPEG
        if (_impl->bsf) { av_bsf_free(&_impl->bsf); _impl->bsf = NULL; }
        if (_impl->filtered) { av_packet_free(&_impl->filtered); _impl->filtered = NULL; }
        if (_impl->packet) { av_packet_free(&_impl->packet); _impl->packet = NULL; }
        if (_impl->format) { avformat_close_input(&_impl->format); _impl->format = NULL; }
        _impl->videoStream = -1;
        _impl->timeBase = 0.0;
        _impl->extradata.clear();
        _impl->extradataAnnexB = false;
#endif
        _impl->reconnectPending = false;
    }

    void OnvifVideoDemuxer::close()
    {
        closeInternal();
        _packetBuffer.clear();
    }

    bool OnvifVideoDemuxer::isOpen() const
    {
#ifdef VERSE_ONVIF_FFMPEG
        return _impl && _impl->format && _impl->packet && _impl->videoStream >= 0;
#else
        return false;
#endif
    }

    bool OnvifVideoDemuxer::openInternal(std::string* error)
    {
#ifdef VERSE_ONVIF_FFMPEG
        closeInternal();
        if (_streamUrl.empty()) { setError(error, "Empty stream URL"); return false; }

        AVFormatContext* format = avformat_alloc_context();
        if (!format) { setError(error, "Failed to allocate FFmpeg format context"); return false; }
        format->interrupt_callback.callback = &interruptCallback;
        format->interrupt_callback.opaque = &_stop;

        AVDictionary* dict = NULL;
        std::string transport = _rtspTransport.empty() ? "tcp" : _rtspTransport;
        av_dict_set(&dict, "rtsp_transport", transport.c_str(), 0);
        std::string timeoutUs = std::to_string(std::max(1, _timeoutSeconds) * 1000000LL);
        av_dict_set(&dict, "timeout", timeoutUs.c_str(), 0);
        av_dict_set(&dict, "stimeout", timeoutUs.c_str(), 0);
        av_dict_set(&dict, "analyzeduration", "2000000", 0);
        av_dict_set(&dict, "probesize", "1000000", 0);

        int ret = avformat_open_input(&format, _streamUrl.c_str(), NULL, &dict);
        av_dict_free(&dict);
        if (ret < 0)
        {
            setError(error, "Failed to open stream: " + ffErrorText(ret));
            if (format) avformat_free_context(format);
            return false;
        }

        ret = avformat_find_stream_info(format, NULL);
        if (ret < 0)
        {
            setError(error, "Failed to read stream info: " + ffErrorText(ret));
            avformat_close_input(&format); return false;
        }

        int streamIndex = av_find_best_stream(format, AVMEDIA_TYPE_VIDEO, -1, -1, NULL, 0);
        if (streamIndex < 0)
        {
            setError(error, "No video stream found: " + ffErrorText(streamIndex));
            avformat_close_input(&format); return false;
        }

        AVStream* stream = format->streams[streamIndex];
        AVCodecParameters* params = stream->codecpar;
        _videoCodec = mapCodec(params->codec_id);
        _width = params->width; _height = params->height;
        AVRational fps = stream->avg_frame_rate;
        if (fps.num <= 0 || fps.den <= 0) fps = stream->r_frame_rate;
        _frameRate = (fps.num > 0 && fps.den > 0) ? av_q2d(fps) : 0.0;
        _impl->videoStream = streamIndex;
        _impl->timeBase = av_q2d(stream->time_base);

        _impl->packet = av_packet_alloc();
        if (!_impl->packet)
        {
            setError(error, "Failed to allocate FFmpeg packet");
            avformat_close_input(&format); return false;
        }

        // MP4 / FLV / Matroska store length-prefixed NAL units; convert to Annex-B for
        // hardware decoders. RTSP and MPEG-TS already carry Annex-B packets.
        std::string formatName = format->iformat && format->iformat->long_name
                               ? std::string(format->iformat->long_name) : std::string();
        bool needBsf = (params->codec_id == AV_CODEC_ID_H264 || params->codec_id == AV_CODEC_ID_HEVC) &&
                       (formatName == "QuickTime / MOV" || formatName == "FLV (Flash Video)" ||
                        formatName == "Matroska / WebM");
        if (needBsf)
        {
            const char* bsfName = (params->codec_id == AV_CODEC_ID_H264) ? "h264_mp4toannexb"
                                                                          : "hevc_mp4toannexb";
            const AVBitStreamFilter* filter = av_bsf_get_by_name(bsfName);
            if (!filter || av_bsf_alloc(filter, &_impl->bsf) < 0 ||
                avcodec_parameters_copy(_impl->bsf->par_in, params) < 0 ||
                av_bsf_init(_impl->bsf) < 0)
            {
                setError(error, std::string("Failed to initialize bitstream filter ") + bsfName);
                avformat_close_input(&format); return false;
            }
            _impl->filtered = av_packet_alloc();
            if (!_impl->filtered)
            {
                setError(error, "Failed to allocate filtered packet");
                avformat_close_input(&format); return false;
            }
        }
        else if ((params->codec_id == AV_CODEC_ID_H264 || params->codec_id == AV_CODEC_ID_HEVC) &&
                 params->extradata && params->extradata_size > 0)
        {
            const unsigned char* data = params->extradata;
            int size = params->extradata_size;
            // Annex-B parameter sets (e.g. from RTSP SDP) are re-inserted before keyframes;
            // AVCC extradata starts with version byte 0x01 and is not copied here.
            if (hasAnnexBStartCode(data, size))
            {
                _impl->extradata.assign(data, data + size);
                _impl->extradataAnnexB = true;
            }
        }

        _impl->format = format;
        _impl->reconnectPending = false;
        return true;
#else
        setError(error, "Video demuxing unavailable (built without FFmpeg)");
        return false;
#endif
    }

    bool OnvifVideoDemuxer::open(const std::string& streamUrl, const std::string& rtspTransport,
                                 int timeoutSeconds, std::string* error)
    {
        close();
        _streamUrl = streamUrl;
        _rtspTransport = rtspTransport.empty() ? "tcp" : lowerText(rtspTransport);
        _timeoutSeconds = std::max(1, timeoutSeconds);
        std::string scheme;
        size_t pos = streamUrl.find("://");
        if (pos != std::string::npos) scheme = lowerText(streamUrl.substr(0, pos));
        _liveSource = (scheme == "rtsp" || scheme == "rtsps" || scheme == "rtp");
        _stop.store(false);
        _videoCodec = CODEC_INVALID; _width = 0; _height = 0; _frameRate = 0.0;
        if (!openInternal(error)) return false;
        if (_videoCodec == CODEC_INVALID)
            OSG_WARN << "[OnvifVideoDemuxer] Unsupported video codec in stream" << std::endl;
        return true;
    }

    VideoCodecType OnvifVideoDemuxer::getVideoCodec()
    { return isOpen() ? _videoCodec : CODEC_INVALID; }

    int OnvifVideoDemuxer::getWidth() const
    { return _width; }

    int OnvifVideoDemuxer::getHeight() const
    { return _height; }

    double OnvifVideoDemuxer::getFrameRate() const
    { return _frameRate; }

    bool OnvifVideoDemuxer::demux(unsigned char** videoData, int* videoBytes, long long* pts)
    {
        if (videoData) *videoData = NULL;
        if (videoBytes) *videoBytes = 0;
        if (pts) *pts = 0;
        if (_stop.load()) return false;

#ifdef VERSE_ONVIF_FFMPEG
        if (!_impl) return false;
        if (_impl->reconnectPending)
        {
            auto now = std::chrono::steady_clock::now();
            double elapsed = std::chrono::duration<double>(now - _impl->lastReconnect).count();
            if (elapsed < 1.0) return false;
            _impl->lastReconnect = now;
            std::string reconnectError;
            if (!openInternal(&reconnectError)) return false;
        }
        if (!_impl->format || !_impl->packet || _impl->videoStream < 0) return false;

        while (!_stop.load())
        {
            av_packet_unref(_impl->packet);
            int ret = av_read_frame(_impl->format, _impl->packet);
            if (ret < 0)
            {
                if (!_stop.load() && _liveSource)
                {
                    // Keep the demuxer alive for live cameras; hardware readers call demux()
                    // again on subsequent frames and will trigger a reconnect after backoff.
                    _impl->reconnectPending = true;
                    _impl->lastReconnect = std::chrono::steady_clock::now();
                }
                return false;
            }
            if (_impl->packet->stream_index != _impl->videoStream) continue;

            AVPacket* outputPacket = _impl->packet;
            if (_impl->bsf)
            {
                av_packet_unref(_impl->filtered);
                int sendRet = av_bsf_send_packet(_impl->bsf, _impl->packet);
                if (sendRet < 0) continue;
                int receiveRet = av_bsf_receive_packet(_impl->bsf, _impl->filtered);
                if (receiveRet < 0) continue;
                outputPacket = _impl->filtered;
            }

            if (!outputPacket->data || outputPacket->size <= 0)
            {
                if (outputPacket == _impl->filtered) av_packet_unref(_impl->filtered);
                continue;
            }

            bool keyFrame = (outputPacket->flags & AV_PKT_FLAG_KEY) != 0;
            _packetBuffer.clear();
            if (!_impl->bsf && _impl->extradataAnnexB && keyFrame && !_impl->extradata.empty())
                _packetBuffer.insert(_packetBuffer.end(), _impl->extradata.begin(), _impl->extradata.end());
            _packetBuffer.insert(_packetBuffer.end(), outputPacket->data,
                                 outputPacket->data + outputPacket->size);

            if (pts)
            {
                int64_t p = (outputPacket->pts != AV_NOPTS_VALUE) ? outputPacket->pts : outputPacket->dts;
                *pts = (p != AV_NOPTS_VALUE) ? (long long)(p * 1000.0 * _impl->timeBase) : 0ll;
            }
            if (videoData) *videoData = _packetBuffer.data();
            if (videoBytes) *videoBytes = (int)_packetBuffer.size();

            if (outputPacket == _impl->filtered) av_packet_unref(_impl->filtered);
            av_packet_unref(_impl->packet);
            return true;
        }
        return false;
#else
        return false;
#endif
    }
#else
    OnvifVideoDemuxer::OnvifVideoDemuxer()
    :   _impl(new Impl), _rtspTransport("tcp"), _timeoutSeconds(10),
        _videoCodec(CODEC_INVALID), _width(0), _height(0), _frameRate(0.0),
        _stop(false), _liveSource(false)
    {}

    OnvifVideoDemuxer::~OnvifVideoDemuxer() { requestStop(); closeInternal(); }
    void OnvifVideoDemuxer::requestStop() { _stop.store(true); }
    void OnvifVideoDemuxer::closeInternal() { if (_impl) _impl->reconnectPending = false; }
    void OnvifVideoDemuxer::close() { closeInternal(); _packetBuffer.clear(); }
    bool OnvifVideoDemuxer::isOpen() const { return false; }
    bool OnvifVideoDemuxer::openInternal(std::string* error)
    { setError(error, "Video demuxing unavailable (built without FFmpeg)"); return false; }
    bool OnvifVideoDemuxer::open(const std::string&, const std::string&, int, std::string* error)
    { setError(error, "Video demuxing unavailable (built without FFmpeg)"); return false; }
    VideoCodecType OnvifVideoDemuxer::getVideoCodec() { return CODEC_INVALID; }
    int OnvifVideoDemuxer::getWidth() const { return 0; }
    int OnvifVideoDemuxer::getHeight() const { return 0; }
    double OnvifVideoDemuxer::getFrameRate() const { return 0.0; }
    bool OnvifVideoDemuxer::demux(unsigned char** videoData, int* videoBytes, long long* pts)
    {
        if (videoData) *videoData = NULL;
        if (videoBytes) *videoBytes = 0;
        if (pts) *pts = 0;
        return false;
    }
#endif
}
