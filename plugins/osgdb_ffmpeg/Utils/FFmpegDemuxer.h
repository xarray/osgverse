/*
Original written by NVIDIA
Modified by Wang Rui
 */
#pragma once

extern "C" {
    #include <libavformat/avformat.h>
    #include <libavformat/avio.h>
    #include <libavcodec/avcodec.h>

/* Explicitly include bsf.h when building against FFmpeg 4.3 (libavcodec 58.45.100) or later for backward compatibility */
    #if LIBAVCODEC_VERSION_INT >= 3824484
    #   include <libavcodec/bsf.h>
    #endif
}
#include "3rdparty/nanoid/nanoid.h"
#include "readerwriter/Utilities.h"
#include <iostream>

//---------------------------------------------------------------------------
//! \file FFmpegDemuxer.h 
//! \brief Provides functionality for stream demuxing
//!
//! This header file is used by Decode/Transcode apps to demux input video clips before decoding frames from it. 
//---------------------------------------------------------------------------

/**
* @brief libavformat wrapper class. Retrieves the elementary encoded stream from the container format.
*/
class FFmpegDemuxer
{
private:
    std::string mediaSourceName;
    AVFormatContext* fmtc = NULL;

    AVIOContext* avioc = NULL;
    AVPacket* pkt = NULL;  /*!< compressed data from demuxers to decoders */
    AVPacket* pktFiltered = NULL;
    AVBSFContext* bsfc = NULL;
    AVCodecContext* audioCodec = NULL;
    AVFrame* audioFrame = NULL;
    SwrContext* audioConvert = NULL;
    uint8_t* pDataWithHeader = NULL;

    int64_t userTimeScale;
    uint64_t nChannelLayout = 0;
    double frameRate = 0.0, timeBase = 0.0, audioTimeBase = 0.0;
    int iVideoStream = -1, iAudioStream = -1;
    int nWidth, nHeight, nBitDepth, nBPP, nChromaHeight;
    int nSampleRate, nChannels, nAudioBitDepth, nAudioFrameSize, nAudioOutChannels = 2;
    unsigned int frameCount = 0;
    AVPixelFormat eChromaFormat;
    AVSampleFormat eSampleFormat;
    AVCodecID eVideoCodec, eAudioCodec;
    bool bMp4H264, bMp4HEVC, bMp4MPEG4, bHasAudio;

public:
    class DataProvider
    {
    public:
        virtual ~DataProvider() {}
        virtual int GetData(uint8_t *pBuf, int nBuf) = 0;
    };

private:
    /**
    *   @brief  Private constructor to initialize libavformat resources.
    *   @param  fmtc - Pointer to AVFormatContext allocated inside avformat_open_input()
    */
    FFmpegDemuxer(const std::string& name, AVFormatContext *fmtc, int64_t timeScale = 1000 /*Hz*/)
        : fmtc(fmtc), bHasAudio(false)
    {
        if (!fmtc) { std::cerr << "No AVFormatContext provided."; return; }
        mediaSourceName = name.empty() ? nanoid::generate(8) : name;

        // Allocate the AVPackets and initialize to default values
        pkt = av_packet_alloc();
        pktFiltered = av_packet_alloc();
        if (!pkt || !pktFiltered) { std::cerr << "AVPacket allocation failed"; return; }
        //LOG(INFO) << "Media format: " << fmtc->iformat->long_name << " (" << fmtc->iformat->name << ")";

        avformat_find_stream_info(fmtc, NULL);
        iVideoStream = av_find_best_stream(fmtc, AVMEDIA_TYPE_VIDEO, -1, -1, NULL, 0);
        if (iVideoStream < 0)
        {
            std::cerr << "FFmpeg error: " << __FILE__ << " " << __LINE__ << " " << "Could not find stream in input file";
            av_packet_free(&pkt); av_packet_free(&pktFiltered); return;
        }

        //fmtc->streams[iVideoStream]->need_parsing = AVSTREAM_PARSE_NONE;
        eVideoCodec = fmtc->streams[iVideoStream]->codecpar->codec_id;
        nWidth = fmtc->streams[iVideoStream]->codecpar->width;
        nHeight = fmtc->streams[iVideoStream]->codecpar->height;
        eChromaFormat = (AVPixelFormat)fmtc->streams[iVideoStream]->codecpar->format;

        AVRational rTimeBase = fmtc->streams[iVideoStream]->time_base;
        AVRational rFrameRate = fmtc->streams[iVideoStream]->avg_frame_rate;
        frameRate = av_q2d(rFrameRate); timeBase = av_q2d(rTimeBase); userTimeScale = timeScale;
        
        // Set bit depth, chroma height, bits per pixel based on eChromaFormat of input
        switch (eChromaFormat)
        {
        case AV_PIX_FMT_YUV420P10LE:
        case AV_PIX_FMT_GRAY10LE:   // monochrome is treated as 420 with chroma filled with 0x0
            nChromaHeight = (nHeight + 1) >> 1;
            nBitDepth = 10; nBPP = 2; break;
        case AV_PIX_FMT_YUV420P12LE:
            nChromaHeight = (nHeight + 1) >> 1;
            nBitDepth = 12; nBPP = 2; break;
        case AV_PIX_FMT_YUV444P10LE:
            nChromaHeight = nHeight << 1;
            nBitDepth = 10; nBPP = 2; break;
        case AV_PIX_FMT_YUV444P12LE:
            nChromaHeight = nHeight << 1;
            nBitDepth = 12; nBPP = 2; break;
        case AV_PIX_FMT_YUV444P:
            nChromaHeight = nHeight << 1;
            nBitDepth = 8; nBPP = 1; break;
        case AV_PIX_FMT_YUV420P:
        case AV_PIX_FMT_YUVJ420P:
        case AV_PIX_FMT_YUVJ422P:   // jpeg decoder output is subsampled to NV12 for 422/444 so treat it as 420
        case AV_PIX_FMT_YUVJ444P:   // jpeg decoder output is subsampled to NV12 for 422/444 so treat it as 420
        case AV_PIX_FMT_GRAY8:      // monochrome is treated as 420 with chroma filled with 0x0
            nChromaHeight = (nHeight + 1) >> 1;
            nBitDepth = 8; nBPP = 1; break;
        default:
            std::cerr << "ChromaFormat not recognized. Assuming 420";
            eChromaFormat = AV_PIX_FMT_YUV420P;
            nChromaHeight = (nHeight + 1) >> 1;
            nBitDepth = 8; nBPP = 1; break;
        }

        bMp4H264 = eVideoCodec == AV_CODEC_ID_H264 && (
                !strcmp(fmtc->iformat->long_name, "QuickTime / MOV") 
                || !strcmp(fmtc->iformat->long_name, "FLV (Flash Video)") 
                || !strcmp(fmtc->iformat->long_name, "Matroska / WebM"));
        bMp4HEVC = eVideoCodec == AV_CODEC_ID_HEVC && (
                !strcmp(fmtc->iformat->long_name, "QuickTime / MOV")
                || !strcmp(fmtc->iformat->long_name, "FLV (Flash Video)")
                || !strcmp(fmtc->iformat->long_name, "Matroska / WebM"));
        bMp4MPEG4 = eVideoCodec == AV_CODEC_ID_MPEG4 && (
                !strcmp(fmtc->iformat->long_name, "QuickTime / MOV")
                || !strcmp(fmtc->iformat->long_name, "FLV (Flash Video)")
                || !strcmp(fmtc->iformat->long_name, "Matroska / WebM"));

        // Initialize bitstream filter and its required resources
        if (bMp4H264)
        {
            const AVBitStreamFilter *bsf = av_bsf_get_by_name("h264_mp4toannexb");
            if (!bsf)
            {
                std::cerr << "FFmpeg error: " << __FILE__ << " " << __LINE__ << " " << "av_bsf_get_by_name() failed";
                av_packet_free(&pkt); av_packet_free(&pktFiltered); return;
            }
            av_bsf_alloc(bsf, &bsfc);
            avcodec_parameters_copy(bsfc->par_in, fmtc->streams[iVideoStream]->codecpar);
            av_bsf_init(bsfc);
        }
        if (bMp4HEVC)
        {
            const AVBitStreamFilter *bsf = av_bsf_get_by_name("hevc_mp4toannexb");
            if (!bsf)
            {
                std::cerr << "FFmpeg error: " << __FILE__ << " " << __LINE__ << " " << "av_bsf_get_by_name() failed";
                av_packet_free(&pkt); av_packet_free(&pktFiltered); return;
            }
            av_bsf_alloc(bsf, &bsfc);
            avcodec_parameters_copy(bsfc->par_in, fmtc->streams[iVideoStream]->codecpar);
            av_bsf_init(bsfc);
        }

        // Initialize audio stream if possible
        iAudioStream = av_find_best_stream(fmtc, AVMEDIA_TYPE_AUDIO, -1, -1, NULL, 0);
        if (iAudioStream >= 0)
        {
            AVCodecParameters* audioCodecPar = fmtc->streams[iAudioStream]->codecpar;
            eAudioCodec = audioCodecPar->codec_id;
            nSampleRate = audioCodecPar->sample_rate;
            nChannels = audioCodecPar->ch_layout.nb_channels;
            nChannelLayout = audioCodecPar->ch_layout.u.mask;
            eSampleFormat = (AVSampleFormat)audioCodecPar->format;

            AVRational rAudioTimeBase = fmtc->streams[iAudioStream]->time_base;
            audioTimeBase = av_q2d(rAudioTimeBase);
            switch (eSampleFormat)
            {
            case AV_SAMPLE_FMT_U8: case AV_SAMPLE_FMT_U8P:
                nAudioBitDepth = 8; break;
            case AV_SAMPLE_FMT_S16: case AV_SAMPLE_FMT_S16P:
                nAudioBitDepth = 16; break;
            case AV_SAMPLE_FMT_S32: case AV_SAMPLE_FMT_S32P:
            case AV_SAMPLE_FMT_FLT: case AV_SAMPLE_FMT_FLTP:
                nAudioBitDepth = 32; break;
            case AV_SAMPLE_FMT_S64: case AV_SAMPLE_FMT_S64P:
            case AV_SAMPLE_FMT_DBL: case AV_SAMPLE_FMT_DBLP:
                nAudioBitDepth = 64; break;
            default:
                nAudioBitDepth = 16; break;  // default assumption
            }

            const AVCodec* codec = avcodec_find_decoder(audioCodecPar->codec_id);
            if (codec)
            {
                audioCodec = avcodec_alloc_context3(codec);
                avcodec_parameters_to_context(audioCodec, audioCodecPar);
                if (avcodec_open2(audioCodec, codec, NULL) == 0)
                {
                    AVChannelLayout in_ch_layout, out_ch_layout;
                    av_channel_layout_default(&in_ch_layout, audioCodec->ch_layout.nb_channels > 1 ? 2 : 1);
                    av_channel_layout_default(&out_ch_layout, 2);  // 2 channels = stereo
                    int ret = swr_alloc_set_opts2(
                        &audioConvert, &out_ch_layout, AV_SAMPLE_FMT_FLT, osgVerse::AudioPlayer::defaultSampleRate(),
                        &in_ch_layout, audioCodec->sample_fmt, audioCodec->sample_rate, 0, NULL);
                    if (ret < 0 || swr_init(audioConvert) < 0)
                    {
                        std::cerr << "FFmpeg error: " << __FILE__ << " " << __LINE__ << " " << "swr_init() failed";
                        swr_free(&audioConvert); audioConvert = NULL;
                    }
                }
            }
            nAudioFrameSize = (nAudioBitDepth / 8) * nChannels;
            bHasAudio = true;
        }
    }

    AVFormatContext* CreateFormatContext(DataProvider *pDataProvider)
    {
        AVFormatContext *ctx = NULL; uint8_t* avioc_buffer = NULL;
        if (!(ctx = avformat_alloc_context())) { std::cerr << "FFmpeg error: " << __FILE__ << " " << __LINE__; return NULL; }

        int avioc_buffer_size = 8 * 1024 * 1024;
        avioc_buffer = (uint8_t *)av_malloc(avioc_buffer_size);
        if (!avioc_buffer) { std::cerr << "FFmpeg error: " << __FILE__ << " " << __LINE__; return NULL; }

        avioc = avio_alloc_context(avioc_buffer, avioc_buffer_size, 0, pDataProvider, &ReadPacket, NULL, NULL);
        if (!avioc) { std::cerr << "FFmpeg error: " << __FILE__ << " " << __LINE__; return NULL; }
        else ctx->pb = avioc;

        avformat_open_input(&ctx, NULL, NULL, NULL);
        return ctx;
    }

    /**
    *   @brief  Allocate and return AVFormatContext*.
    *   @param  szFilePath - Filepath pointing to input stream.
    *   @return Pointer to AVFormatContext
    */
     AVFormatContext *CreateFormatContext(const char *szFilePath)
     {
        avformat_network_init();
        AVFormatContext *ctx = NULL;
        avformat_open_input(&ctx, szFilePath, NULL, NULL);
        return ctx;
    }

public:
    FFmpegDemuxer(const char *szFilePath, int64_t timescale = 1000 /*Hz*/)
        : FFmpegDemuxer(szFilePath, CreateFormatContext(szFilePath), timescale) {}
    FFmpegDemuxer(DataProvider *pDataProvider)
        : FFmpegDemuxer("", CreateFormatContext(pDataProvider)) { avioc = fmtc->pb; }

    ~FFmpegDemuxer()
    {
        if (!fmtc) return;
        if (pkt) av_packet_free(&pkt);
        if (pktFiltered) av_packet_free(&pktFiltered);
        if (bsfc) av_bsf_free(&bsfc);
        if (audioConvert) swr_free(&audioConvert);
        if (audioCodec) avcodec_free_context(&audioCodec);
        if (audioFrame) av_frame_free(&audioFrame);

        avformat_close_input(&fmtc);
        if (avioc) { av_freep(&avioc->buffer); av_freep(&avioc); }
        if (pDataWithHeader) av_free(pDataWithHeader);
    }

    const std::string& GetMediaName() { return mediaSourceName; }
    bool HasAudio() { return bHasAudio; }

    AVCodecID GetVideoCodec() { return eVideoCodec; }
    AVPixelFormat GetChromaFormat() { return eChromaFormat; }
    int GetWidth() { return nWidth; }
    int GetHeight() { return nHeight; }
    int GetBitDepth() { return nBitDepth; }
    int GetFrameSize() { return nWidth * (nHeight + nChromaHeight) * nBPP; }
    double GetFPS() { return frameRate; }

    AVCodecID GetAudioCodec() { return eAudioCodec; }
    AVSampleFormat GetSampleFormat() { return eSampleFormat; }
    int GetSampleRate() { return nSampleRate; }
    int GetChannels() { return nChannels; }
    uint64_t GetChannelLayout() { return nChannelLayout; }
    int GetAudioBitDepth() { return nAudioBitDepth; }
    int GetAudioFrameSize() { return nAudioFrameSize; }

    int GetAudioFrame(std::vector<float>& interleaved_buffer, int& samples)
    {
        if (!audioCodec || !audioConvert || !audioFrame) return 0;
        if (avcodec_receive_frame(audioCodec, audioFrame) == 0)
        {
            // The resampler always outputs interleaved stereo (see out_ch_layout below), which
            // may differ from the source channel count (e.g. a mono AAC track): size and report
            // the buffer with the output channel count, not audioCodec's input one.
            samples = swr_get_out_samples(audioConvert, audioFrame->nb_samples);
            if (samples <= 0) return 0;
            interleaved_buffer.resize((size_t)samples * nAudioOutChannels);

            uint8_t* out_data[1] = { (uint8_t*)interleaved_buffer.data() };
            int converted = swr_convert(audioConvert, out_data, samples,
                                        (const uint8_t**)audioFrame->data, audioFrame->nb_samples);
            if (converted <= 0) return 0;
            samples = converted;
            interleaved_buffer.resize((size_t)samples * nAudioOutChannels);
            return nAudioOutChannels;
        }
        return 0;
    }

    bool Demux(bool& isVideo, uint8_t** ppData, int* pnDataBytes, int64_t* pts = NULL)
    {
        if (!fmtc) return false;
        if (pkt->data) av_packet_unref(pkt);

        int e = 0; *pnDataBytes = 0;
        while ((e = av_read_frame(fmtc, pkt)) >= 0 &&
               pkt->stream_index != iVideoStream && pkt->stream_index != iAudioStream)
        { av_packet_unref(pkt); }
        if (e < 0) return false;

        isVideo = (pkt->stream_index == iVideoStream);
        if (!isVideo)
        {
            if (!audioFrame) audioFrame = av_frame_alloc();
            avcodec_send_packet(audioCodec, pkt);
            *ppData = pkt->data; *pnDataBytes = pkt->size;
            if (pts) *pts = (int64_t)(pkt->pts * userTimeScale * audioTimeBase);
        }
        else
        {
            if (bMp4H264 || bMp4HEVC)
            {
                if (pktFiltered->data) av_packet_unref(pktFiltered);
                av_bsf_send_packet(bsfc, pkt);
                av_bsf_receive_packet(bsfc, pktFiltered);
                *ppData = pktFiltered->data; *pnDataBytes = pktFiltered->size;
                if (pts) *pts = (int64_t) (pktFiltered->pts * userTimeScale * timeBase);
            }
            else
            {
                if (bMp4MPEG4 && (frameCount == 0))
                {

                    int extraDataSize = fmtc->streams[iVideoStream]->codecpar->extradata_size;
                    if (extraDataSize > 0)
                    {
                        // extradata contains start codes 00 00 01. Subtract its size
                        pDataWithHeader = (uint8_t *)av_malloc(extraDataSize + pkt->size - 3 * sizeof(uint8_t));
                        if (!pDataWithHeader) { std::cerr << "FFmpeg error: " << __FILE__ << " " << __LINE__; return false; }

                        memcpy(pDataWithHeader, fmtc->streams[iVideoStream]->codecpar->extradata, extraDataSize);
                        memcpy(pDataWithHeader + extraDataSize, pkt->data + 3, pkt->size - 3 * sizeof(uint8_t));
                        *ppData = pDataWithHeader; *pnDataBytes = extraDataSize + pkt->size - 3*sizeof(uint8_t);
                    }
                }
                else
                    { *ppData = pkt->data; *pnDataBytes = pkt->size; }
                if (pts)
                    *pts = (int64_t)(pkt->pts * userTimeScale * timeBase);
            }
            frameCount++;
        }
        return true;
    }

    static int ReadPacket(void *opaque, uint8_t *pBuf, int nBuf)
    { return ((DataProvider *)opaque)->GetData(pBuf, nBuf); }
};

/*
inline cudaVideoCodec FFmpeg2NvCodecId(AVCodecID id)
{
    switch (id)
    {
    case AV_CODEC_ID_MPEG1VIDEO : return cudaVideoCodec_MPEG1;
    case AV_CODEC_ID_MPEG2VIDEO : return cudaVideoCodec_MPEG2;
    case AV_CODEC_ID_MPEG4      : return cudaVideoCodec_MPEG4;
    case AV_CODEC_ID_WMV3       :
    case AV_CODEC_ID_VC1        : return cudaVideoCodec_VC1;
    case AV_CODEC_ID_H264       : return cudaVideoCodec_H264;
    case AV_CODEC_ID_HEVC       : return cudaVideoCodec_HEVC;
    case AV_CODEC_ID_VP8        : return cudaVideoCodec_VP8;
    case AV_CODEC_ID_VP9        : return cudaVideoCodec_VP9;
    case AV_CODEC_ID_MJPEG      : return cudaVideoCodec_JPEG;
    case AV_CODEC_ID_AV1        : return cudaVideoCodec_AV1;
    default                     : return cudaVideoCodec_NumCodecs;
    }
}
*/

