#ifndef OSGVERSE_PLUGIN_ONVIF_VIDEO_DEMUXER_H
#define OSGVERSE_PLUGIN_ONVIF_VIDEO_DEMUXER_H

#include "pipeline/ExternalTexture2D.h"

#include <atomic>
#include <memory>
#include <string>
#include <vector>

namespace osgVerse
{
    /// Demuxes compressed video packets (H.264 / H.265 Annex-B etc.) from an ONVIF
    /// RTSP/HTTP stream without decoding them. It implements the existing
    /// GpuResourceReaderBase::Demuxer interface so hardware codec plugins
    /// (codec_nv / codec_va / codec_mt) can consume the stream directly, while
    /// VisionInputDevice's FFmpeg software decode path remains available.
    class OnvifVideoDemuxer : public GpuResourceReaderBase::Demuxer
    {
    public:
        OnvifVideoDemuxer();
        virtual ~OnvifVideoDemuxer();

        bool open(const std::string& streamUrl, const std::string& rtspTransport = "tcp",
                  int timeoutSeconds = 10, std::string* error = NULL);
        bool isOpen() const;
        void requestStop();
        void close();

        virtual VideoCodecType getVideoCodec();
        virtual int getWidth() const;
        virtual int getHeight() const;
        virtual double getFrameRate() const;
        virtual bool demux(unsigned char** videoData, int* videoBytes, long long* pts);

    protected:
        struct Impl;
        std::unique_ptr<Impl> _impl;
        std::string _streamUrl, _rtspTransport;
        int _timeoutSeconds;
        VideoCodecType _videoCodec;
        int _width, _height;
        double _frameRate;
        std::atomic<bool> _stop;
        bool _liveSource;
        std::vector<unsigned char> _packetBuffer;

        bool openInternal(std::string* error);
        void closeInternal();
    };
}

#endif
