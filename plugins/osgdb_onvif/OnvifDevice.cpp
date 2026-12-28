#include "OnvifDevice.h"
#include "OnvifVideoDemuxer.h"

#include <osg/GL>
#include <osg/Notify>
#include <osgDB/Registry>
#include <osgDB/ReaderWriter>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <sstream>

#ifdef VERSE_ONVIF_FFMPEG
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/avutil.h>
#include <libavutil/error.h>
#include <libswscale/swscale.h>
}
#endif

namespace
{
    void setError(std::string* error, const std::string& message)
    { if (error) *error = message; }

    std::string trimCopy(const std::string& text)
    {
        size_t begin = 0, end = text.size();
        while (begin < end && std::isspace((unsigned char)text[begin])) ++begin;
        while (end > begin && std::isspace((unsigned char)text[end - 1])) --end;
        return text.substr(begin, end - begin);
    }

    std::string lowerCopy(std::string text)
    {
        for (size_t i = 0; i < text.size(); ++i)
            text[i] = (char)std::tolower((unsigned char)text[i]);
        return text;
    }

    float parseFloatOption(const osgDB::Options* opts, const char* key, bool& hasValue)
    {
        std::string value = opts ? trimCopy(opts->getPluginStringData(key)) : std::string();
        hasValue = !value.empty();
        if (!hasValue) return 0.0f;
        char* end = NULL;
        float result = (float)std::strtod(value.c_str(), &end);
        return (end && end != value.c_str()) ? result : 0.0f;
    }

    int parseIntOption(const osgDB::Options* opts, const char* key, bool& hasValue)
    {
        std::string value = opts ? trimCopy(opts->getPluginStringData(key)) : std::string();
        hasValue = !value.empty();
        if (!hasValue) return 0;
        return std::atoi(value.c_str());
    }

    double parseDoubleOption(const osgDB::Options* opts, const char* key, bool& hasValue)
    {
        std::string value = opts ? trimCopy(opts->getPluginStringData(key)) : std::string();
        hasValue = !value.empty();
        if (!hasValue) return 0.0;
        char* end = NULL;
        double result = std::strtod(value.c_str(), &end);
        return (end && end != value.c_str()) ? result : 0.0;
    }

    bool parseFlagOption(const osgDB::Options* opts, const char* key, bool defaultValue)
    {
        std::string value = opts ? lowerCopy(trimCopy(opts->getPluginStringData(key))) : std::string();
        if (value.empty()) return defaultValue;
        if (value == "true" || value == "1" || value == "yes" || value == "on") return true;
        if (value == "false" || value == "0" || value == "no" || value == "off") return false;
        return defaultValue;
    }

    float clampFloat(float value, float low, float high)
    { return value < low ? low : (value > high ? high : value); }

    void mergeImagingSettings(osgVerse::OnvifImagingSettings& dst,
                              const osgVerse::OnvifImagingSettings& src)
    {
        if (src.hasBacklightCompensation)
        { dst.hasBacklightCompensation = true; dst.backlightMode = src.backlightMode; }
        if (src.hasBacklightLevel)
        { dst.hasBacklightLevel = true; dst.backlightLevel = src.backlightLevel; }
        if (src.hasBrightness)
        { dst.hasBrightness = true; dst.brightness = src.brightness; }
        if (src.hasColorSaturation)
        { dst.hasColorSaturation = true; dst.colorSaturation = src.colorSaturation; }
        if (src.hasContrast)
        { dst.hasContrast = true; dst.contrast = src.contrast; }
        if (src.hasExposure)
        {
            dst.hasExposure = true;
            if (!src.exposureMode.empty()) dst.exposureMode = src.exposureMode;
        }
        if (src.hasExposurePriority)
        { dst.hasExposurePriority = true; dst.exposurePriority = src.exposurePriority; }
        if (src.hasMinExposureTime)
        { dst.hasMinExposureTime = true; dst.minExposureTime = src.minExposureTime; }
        if (src.hasMaxExposureTime)
        { dst.hasMaxExposureTime = true; dst.maxExposureTime = src.maxExposureTime; }
        if (src.hasMinGain) { dst.hasMinGain = true; dst.minGain = src.minGain; }
        if (src.hasMaxGain) { dst.hasMaxGain = true; dst.maxGain = src.maxGain; }
        if (src.hasMinIris) { dst.hasMinIris = true; dst.minIris = src.minIris; }
        if (src.hasMaxIris) { dst.hasMaxIris = true; dst.maxIris = src.maxIris; }
        if (src.hasExposureTime) { dst.hasExposureTime = true; dst.exposureTime = src.exposureTime; }
        if (src.hasGain) { dst.hasGain = true; dst.gain = src.gain; }
        if (src.hasIris) { dst.hasIris = true; dst.iris = src.iris; }
        if (src.hasFocus)
        {
            dst.hasFocus = true;
            if (!src.autoFocusMode.empty()) dst.autoFocusMode = src.autoFocusMode;
        }
        if (src.hasDefaultSpeed) { dst.hasDefaultSpeed = true; dst.defaultSpeed = src.defaultSpeed; }
        if (src.hasNearLimit) { dst.hasNearLimit = true; dst.nearLimit = src.nearLimit; }
        if (src.hasFarLimit) { dst.hasFarLimit = true; dst.farLimit = src.farLimit; }
        if (src.hasIrCutFilter)
        { dst.hasIrCutFilter = true; dst.irCutFilter = src.irCutFilter; }
        if (src.hasSharpness) { dst.hasSharpness = true; dst.sharpness = src.sharpness; }
        if (src.hasWideDynamicRange)
        {
            dst.hasWideDynamicRange = true;
            if (!src.wideDynamicMode.empty()) dst.wideDynamicMode = src.wideDynamicMode;
        }
        if (src.hasWideDynamicLevel)
        { dst.hasWideDynamicLevel = true; dst.wideDynamicLevel = src.wideDynamicLevel; }
        if (src.hasWhiteBalance)
        {
            dst.hasWhiteBalance = true;
            if (!src.whiteBalanceMode.empty()) dst.whiteBalanceMode = src.whiteBalanceMode;
        }
        if (src.hasCrGain) { dst.hasCrGain = true; dst.crGain = src.crGain; }
        if (src.hasCbGain) { dst.hasCbGain = true; dst.cbGain = src.cbGain; }
        if (src.hasImageStabilization)
        { dst.hasImageStabilization = true; dst.imageStabilizationMode = src.imageStabilizationMode; }
    }

    std::string percentEncode(const std::string& text)
    {
        static const char* hex = "0123456789ABCDEF";
        std::string out;
        for (size_t i = 0; i < text.size(); ++i)
        {
            unsigned char c = (unsigned char)text[i];
            if (std::isalnum(c) || c == '-' || c == '.' || c == '_' || c == '~') out += (char)c;
            else
            {
                out += '%'; out += hex[c >> 4]; out += hex[c & 0x0F];
            }
        }
        return out;
    }
}

namespace osgVerse
{
    class OnvifRtspDecoder
    {
    public:
        OnvifRtspDecoder();
        ~OnvifRtspDecoder();

        bool open(const std::string& url, const std::string& transport, int timeoutSeconds,
                  std::string* error);
        bool isOpen() const;
        osg::ref_ptr<osg::Image> readFrame(std::string* error);
        void requestStop();
        void close();

    protected:
#ifdef VERSE_ONVIF_FFMPEG
        static int interruptCallback(void* opaque);
        bool convertFrame(std::string* error);

        AVFormatContext* _format;
        AVCodecContext* _codec;
        AVPacket* _packet;
        AVFrame* _frame;
        SwsContext* _sws;
        int _videoStream, _width, _height;
#endif
        osg::ref_ptr<osg::Image> _image;
        std::atomic<bool> _stop;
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
    }

    OnvifRtspDecoder::OnvifRtspDecoder()
    :   _format(NULL), _codec(NULL), _packet(NULL), _frame(NULL), _sws(NULL),
        _videoStream(-1), _width(0), _height(0), _stop(false)
    {
        static std::once_flag initFlag;
        std::call_once(initFlag, []() { avformat_network_init(); });
    }

    OnvifRtspDecoder::~OnvifRtspDecoder()
    { close(); }

    int OnvifRtspDecoder::interruptCallback(void* opaque)
    {
        OnvifRtspDecoder* self = static_cast<OnvifRtspDecoder*>(opaque);
        return (self && self->_stop.load()) ? 1 : 0;
    }

    bool OnvifRtspDecoder::open(const std::string& url, const std::string& transport,
                                int timeoutSeconds, std::string* error)
    {
        close();
        _stop = false;
        if (url.empty()) { setError(error, "Empty RTSP stream URL"); return false; }

        AVFormatContext* format = avformat_alloc_context();
        if (!format) { setError(error, "Failed to allocate FFmpeg format context"); return false; }
        format->interrupt_callback.callback = &OnvifRtspDecoder::interruptCallback;
        format->interrupt_callback.opaque = this;

        AVDictionary* dict = NULL;
        std::string transportName = transport.empty() ? "tcp" : transport;
        av_dict_set(&dict, "rtsp_transport", transportName.c_str(), 0);
        std::string timeoutUs = std::to_string(std::max(1, timeoutSeconds) * 1000000LL);
        av_dict_set(&dict, "timeout", timeoutUs.c_str(), 0);
        av_dict_set(&dict, "stimeout", timeoutUs.c_str(), 0);
        av_dict_set(&dict, "analyzeduration", "2000000", 0);
        av_dict_set(&dict, "probesize", "1000000", 0);
        av_dict_set(&dict, "max_delay", "500000", 0);

        int ret = avformat_open_input(&format, url.c_str(), NULL, &dict);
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

        const AVCodec* decoder = NULL;
        int streamIndex = av_find_best_stream(format, AVMEDIA_TYPE_VIDEO, -1, -1, &decoder, 0);
        if (streamIndex < 0 || !decoder)
        {
            setError(error, "No decodable video stream found: " + ffErrorText(streamIndex));
            avformat_close_input(&format); return false;
        }

        AVStream* stream = format->streams[streamIndex];
        AVCodecContext* codec = avcodec_alloc_context3(decoder);
        if (!codec)
        {
            setError(error, "Failed to allocate FFmpeg codec context");
            avformat_close_input(&format); return false;
        }
        ret = avcodec_parameters_to_context(codec, stream->codecpar);
        if (ret < 0)
        {
            setError(error, "Failed to copy codec parameters: " + ffErrorText(ret));
            avcodec_free_context(&codec); avformat_close_input(&format); return false;
        }
        codec->thread_count = 0;
        ret = avcodec_open2(codec, decoder, NULL);
        if (ret < 0)
        {
            setError(error, "Failed to open video decoder: " + ffErrorText(ret));
            avcodec_free_context(&codec); avformat_close_input(&format); return false;
        }

        _format = format; _codec = codec; _videoStream = streamIndex;
        _width = codec->width; _height = codec->height;
        _packet = av_packet_alloc();
        _frame = av_frame_alloc();
        if (!_packet || !_frame)
        {
            setError(error, "Failed to allocate FFmpeg packet/frame");
            close(); return false;
        }
        return true;
    }

    void OnvifRtspDecoder::close()
    {
        if (_sws) { sws_freeContext(_sws); _sws = NULL; }
        if (_frame) { av_frame_free(&_frame); _frame = NULL; }
        if (_packet) { av_packet_free(&_packet); _packet = NULL; }
        if (_codec) { avcodec_free_context(&_codec); _codec = NULL; }
        if (_format) { avformat_close_input(&_format); _format = NULL; }
        _image = NULL; _videoStream = -1; _width = 0; _height = 0;
    }

    void OnvifRtspDecoder::requestStop()
    { _stop = true; }

    bool OnvifRtspDecoder::isOpen() const
    { return _format != NULL && _codec != NULL; }

    bool OnvifRtspDecoder::convertFrame(std::string* error)
    {
        if (!_frame || _frame->width <= 0 || _frame->height <= 0)
        { setError(error, "Decoded frame has invalid size"); return false; }

        int width = _frame->width, height = _frame->height;
        if (!_image || _image->s() != width || _image->t() != height)
        {
            _image = new osg::Image;
            _image->allocateImage(width, height, 1, GL_RGB, GL_UNSIGNED_BYTE);
            _image->setInternalTextureFormat(GL_RGB8);
            _image->setName("OnvifRTSP");
        }
        _sws = sws_getCachedContext(_sws, width, height, (AVPixelFormat)_frame->format,
                                    width, height, AV_PIX_FMT_RGB24, SWS_BILINEAR,
                                    NULL, NULL, NULL);
        if (!_sws)
        { setError(error, "Failed to create FFmpeg scaler context"); return false; }

        unsigned char* dstData[4] = { _image->data(), NULL, NULL, NULL };
        int dstLinesize[4] = { width * 3, 0, 0, 0 };
        sws_scale(_sws, _frame->data, _frame->linesize, 0, height, dstData, dstLinesize);
        _image->dirty();
        _width = width; _height = height;
        return true;
    }

    osg::ref_ptr<osg::Image> OnvifRtspDecoder::readFrame(std::string* error)
    {
        if (!_format || !_codec) return NULL;
        while (!_stop.load())
        {
            int ret = av_read_frame(_format, _packet);
            if (ret < 0)
            {
                if (!_stop.load()) setError(error, "Stream read failed: " + ffErrorText(ret));
                return NULL;
            }
            if (_packet->stream_index != _videoStream)
            {
                av_packet_unref(_packet); continue;
            }
            ret = avcodec_send_packet(_codec, _packet);
            av_packet_unref(_packet);
            if (ret < 0 && ret != AVERROR(EAGAIN))
            {
                if (error) *error = "Video decode error: " + ffErrorText(ret);
                continue;
            }
            while (!_stop.load())
            {
                int receive = avcodec_receive_frame(_codec, _frame);
                if (receive == AVERROR(EAGAIN) || receive == AVERROR_EOF) break;
                if (receive < 0)
                {
                    if (error) *error = "Video receive error: " + ffErrorText(receive);
                    return NULL;
                }
                if (convertFrame(error)) return _image;
            }
        }
        return NULL;
    }
#else
    OnvifRtspDecoder::OnvifRtspDecoder() : _stop(false) {}
    OnvifRtspDecoder::~OnvifRtspDecoder() {}
    bool OnvifRtspDecoder::open(const std::string&, const std::string&, int, std::string* error)
    { setError(error, "RTSP decoding unavailable (built without FFmpeg)"); return false; }
    void OnvifRtspDecoder::close() {}
    void OnvifRtspDecoder::requestStop() { _stop = true; }
    bool OnvifRtspDecoder::isOpen() const { return false; }
    osg::ref_ptr<osg::Image> OnvifRtspDecoder::readFrame(std::string*) { return NULL; }
#endif

    // =====================================================================
    // OnvifDevice
    // =====================================================================
    OnvifDevice::OnvifDevice()
    :   _stopThread(false), _snapshotInterval(1.0f), _timeoutSeconds(10),
        _frameIndex(0), _activeRtsp(false)
    {
        _streamMode = "Auto";
        _rtspTransport = "tcp";
    }

    OnvifDevice::~OnvifDevice()
    {
        disconnect();
    }

    const OnvifDeviceInfo& OnvifDevice::_emptyDeviceInfo()
    {
        static const OnvifDeviceInfo info;
        return info;
    }

    const std::vector<OnvifProfileInfo>& OnvifDevice::getProfiles() const
    {
        static const std::vector<OnvifProfileInfo> empty;
        return _client ? _client->getProfiles() : empty;
    }

    void OnvifDevice::parseOptions(const osgDB::Options* opts, Options& out) const
    {
        if (!opts) return;
        std::string value = trimCopy(opts->getPluginStringData("Address"));
        if (value.empty()) value = trimCopy(opts->getPluginStringData("Url"));
        if (value.empty()) value = trimCopy(opts->getPluginStringData("DeviceServiceUrl"));
        if (value.empty()) value = trimCopy(opts->getPluginStringData("Host"));
        if (!value.empty())
        {
            std::string port = trimCopy(opts->getPluginStringData("Port"));
            if (!port.empty() && value.find("://") == std::string::npos &&
                value.find(':') == std::string::npos)
                value += ":" + port;
            out.address = value;
        }
        out.username = opts->getPluginStringData("Username");
        out.password = opts->getPluginStringData("Password");
        out.profile = trimCopy(opts->getPluginStringData("Profile"));

        value = trimCopy(opts->getPluginStringData("StreamMode"));
        if (!value.empty()) out.streamMode = value;
        value = trimCopy(opts->getPluginStringData("RtspTransport"));
        if (!value.empty()) out.rtspTransport = lowerCopy(value);
        value = trimCopy(opts->getPluginStringData("StreamUri"));
        if (!value.empty()) out.streamUri = value;
        value = trimCopy(opts->getPluginStringData("SnapshotUri"));
        if (!value.empty()) out.snapshotUri = value;

        value = trimCopy(opts->getPluginStringData("Timeout"));
        if (!value.empty()) out.timeout = std::max(1, std::atoi(value.c_str()));
        value = trimCopy(opts->getPluginStringData("SnapshotInterval"));
        if (!value.empty()) out.snapshotInterval = (float)std::atof(value.c_str());
        out.preserveAddress = parseFlagOption(opts, "PreserveAddress", false);
        out.useWSSecurity = parseFlagOption(opts, "UseWSSecurity", true);

        out.hasBrightness = false; out.brightness = parseFloatOption(opts, "Brightness", out.hasBrightness);
        out.hasContrast = false; out.contrast = parseFloatOption(opts, "Contrast", out.hasContrast);
        out.hasColorSaturation = false;
        out.colorSaturation = parseFloatOption(opts, "ColorSaturation", out.hasColorSaturation);
        if (!out.hasColorSaturation)
            out.colorSaturation = parseFloatOption(opts, "Saturation", out.hasColorSaturation);
        out.hasSharpness = false; out.sharpness = parseFloatOption(opts, "Sharpness", out.hasSharpness);

        value = trimCopy(opts->getPluginStringData("ExposureMode"));
        if (!value.empty()) { out.hasExposureMode = true; out.exposureMode = value; }
        out.hasExposureTime = false;
        out.exposureTime = parseFloatOption(opts, "ExposureTime", out.hasExposureTime);
        out.hasGain = false; out.gain = parseFloatOption(opts, "Gain", out.hasGain);
        value = trimCopy(opts->getPluginStringData("WhiteBalanceMode"));
        if (!value.empty()) { out.hasWhiteBalanceMode = true; out.whiteBalanceMode = value; }
        value = trimCopy(opts->getPluginStringData("BacklightMode"));
        if (!value.empty()) { out.hasBacklightMode = true; out.backlightMode = value; }
        out.hasBacklightLevel = false;
        out.backlightLevel = parseFloatOption(opts, "BacklightLevel", out.hasBacklightLevel);
        value = trimCopy(opts->getPluginStringData("WideDynamicRangeMode"));
        if (!value.empty()) { out.hasWideDynamicMode = true; out.wideDynamicMode = value; }
        out.hasWideDynamicLevel = false;
        out.wideDynamicLevel = parseFloatOption(opts, "WideDynamicLevel", out.hasWideDynamicLevel);
        value = trimCopy(opts->getPluginStringData("IrCutFilter"));
        if (!value.empty()) { out.hasIrCutFilter = true; out.irCutFilter = value; }
        value = trimCopy(opts->getPluginStringData("AutoFocusMode"));
        if (!value.empty()) { out.hasAutoFocusMode = true; out.autoFocusMode = value; }

        out.hasEncoderWidth = false;
        out.encoderWidth = parseIntOption(opts, "EncoderWidth", out.hasEncoderWidth);
        out.hasEncoderHeight = false;
        out.encoderHeight = parseIntOption(opts, "EncoderHeight", out.hasEncoderHeight);
        out.hasEncoderFrameRate = false;
        out.encoderFrameRate = parseDoubleOption(opts, "EncoderFrameRate", out.hasEncoderFrameRate);
        out.hasEncoderBitrate = false;
        out.encoderBitrate = parseDoubleOption(opts, "EncoderBitrate", out.hasEncoderBitrate);
    }

    bool OnvifDevice::connect(const osgDB::Options* opts)
    {
        disconnect();
        setState(DeviceState::Disconnected);
        Options options; parseOptions(opts, options);

        std::string address = options.address.empty() ? _addressHint : options.address;
        _username = options.username; _password = options.password;
        _streamMode = options.streamMode.empty() ? "Auto" : options.streamMode;
        _rtspTransport = options.rtspTransport.empty() ? "tcp" : options.rtspTransport;
        _snapshotInterval = clampFloat(options.snapshotInterval, 0.05f, 3600.0f);
        _timeoutSeconds = std::max(1, options.timeout);
        _frameIndex = 0; _activeRtsp = false; _stopThread = false;

        _client.reset(new OnvifClient);
        _client->setDeviceAddress(address);
        _client->setUsername(options.username);
        _client->setPassword(options.password);
        _client->setUseWSSecurity(options.useWSSecurity);
        _client->setPreserveAddress(options.preserveAddress);
        _client->setTimeoutSeconds(_timeoutSeconds);
        _client->setPreferredProfile(options.profile);
        _client->setFixedStreamUri(options.streamUri);
        _client->setFixedSnapshotUri(options.snapshotUri);

        std::string error;
        if (!_client->connect(&error))
        {
            OSG_WARN << "[osgVerse::OnvifDevice] Failed to connect to " << address
                     << ": " << error << std::endl;
            _client.reset(); setState(DeviceState::Error); return false;
        }

        const OnvifDeviceInfo& info = _client->getDeviceInfo();
        _modelName = info.manufacturer;
        if (!info.model.empty())
            _modelName += (_modelName.empty() ? "" : " ") + info.model;
        if (_modelName.empty()) _modelName = "ONVIF Camera";
        _serialNumber = info.serialNumber.empty() ? "N/A" : info.serialNumber;
        _firmwareVersion = info.firmwareVersion.empty() ? "N/A" : info.firmwareVersion;

        resetStats();
        setState(DeviceState::Connected);
        OSG_NOTICE << "[osgVerse::OnvifDevice] Connected: " << _modelName
                   << " (SN=" << _serialNumber << ", FW=" << _firmwareVersion << ")"
                   << ", endpoint=" << _client->getDeviceServiceUrl()
                   << ", profiles=" << _client->getProfiles().size()
                   << ", active=" << _client->getActiveProfileToken() << std::endl;
        return true;
    }

    bool OnvifDevice::disconnect()
    {
        if (isStreaming(StreamType::All)) stopAllStreams();
        else if (_captureThread.joinable() || _rtsp)
        {
            _stopThread = true;
            if (_rtsp) _rtsp->requestStop();
            if (_captureThread.joinable()) _captureThread.join();
            if (_rtsp) { _rtsp->close(); _rtsp.reset(); }
            updateActiveStreams(StreamType::Unknown, StreamType::RGB);
        }
        _client.reset(); _cacheImage = NULL; _snapshotUri.clear();
        setState(DeviceState::Disconnected);
        return true;
    }

    bool OnvifDevice::configure(const osgDB::Options* opts)
    {
        Options options; parseOptions(opts, options);
        bool hasImaging = options.hasBrightness || options.hasContrast || options.hasColorSaturation ||
                          options.hasSharpness || options.hasExposureMode || options.hasExposureTime ||
                          options.hasGain || options.hasWhiteBalanceMode || options.hasBacklightMode ||
                          options.hasBacklightLevel || options.hasWideDynamicMode ||
                          options.hasWideDynamicLevel || options.hasIrCutFilter || options.hasAutoFocusMode;
        bool hasEncoder = options.hasEncoderWidth || options.hasEncoderHeight ||
                          options.hasEncoderFrameRate || options.hasEncoderBitrate;
        if (!hasImaging && !hasEncoder)
        {   // Connection/stream options are applied during connect()
            return true;
        }
        if (!_client || !_client->isConnected())
        {
            OSG_WARN << "[osgVerse::OnvifDevice] configure() called before connecting" << std::endl;
            return false;
        }
        return applyRuntimeOptions(options, NULL);
    }

    bool OnvifDevice::applyRuntimeOptions(const Options& options, std::string* error)
    {
        std::string ignoredError;
        bool hasImaging = options.hasBrightness || options.hasContrast || options.hasColorSaturation ||
                          options.hasSharpness || options.hasExposureMode || options.hasExposureTime ||
                          options.hasGain || options.hasWhiteBalanceMode || options.hasBacklightMode ||
                          options.hasBacklightLevel || options.hasWideDynamicMode ||
                          options.hasWideDynamicLevel || options.hasIrCutFilter || options.hasAutoFocusMode;
        if (hasImaging)
        {
            std::string videoSource = _client->getVideoSourceToken();
            if (videoSource.empty())
            {
                setError(error, "No video source token; imaging configuration unavailable");
                OSG_WARN << "[osgVerse::OnvifDevice] " << (error ? *error : "") << std::endl;
                return false;
            }
            OnvifImagingSettings patch;
            if (options.hasBrightness) { patch.hasBrightness = true; patch.brightness = options.brightness; }
            if (options.hasContrast) { patch.hasContrast = true; patch.contrast = options.contrast; }
            if (options.hasColorSaturation)
            { patch.hasColorSaturation = true; patch.colorSaturation = options.colorSaturation; }
            if (options.hasSharpness) { patch.hasSharpness = true; patch.sharpness = options.sharpness; }
            if (options.hasExposureMode || options.hasExposureTime || options.hasGain)
            {
                patch.hasExposure = true;
                if (options.hasExposureMode) patch.exposureMode = options.exposureMode;
                if (options.hasExposureTime) { patch.hasExposureTime = true; patch.exposureTime = options.exposureTime; }
                if (options.hasGain) { patch.hasGain = true; patch.gain = options.gain; }
            }
            if (options.hasWhiteBalanceMode)
            { patch.hasWhiteBalance = true; patch.whiteBalanceMode = options.whiteBalanceMode; }
            if (options.hasBacklightMode || options.hasBacklightLevel)
            {
                patch.hasBacklightCompensation = options.hasBacklightMode;
                patch.backlightMode = options.backlightMode;
                patch.hasBacklightLevel = options.hasBacklightLevel;
                patch.backlightLevel = options.backlightLevel;
            }
            if (options.hasWideDynamicMode || options.hasWideDynamicLevel)
            {
                patch.hasWideDynamicRange = options.hasWideDynamicMode;
                patch.wideDynamicMode = options.wideDynamicMode;
                patch.hasWideDynamicLevel = options.hasWideDynamicLevel;
                patch.wideDynamicLevel = options.wideDynamicLevel;
            }
            if (options.hasIrCutFilter)
            { patch.hasIrCutFilter = true; patch.irCutFilter = options.irCutFilter; }
            if (options.hasAutoFocusMode)
            { patch.hasFocus = true; patch.autoFocusMode = options.autoFocusMode; }

            OnvifImagingSettings merged = patch;
            OnvifImagingSettings current;
            if (_client->getImagingSettings(videoSource, current, NULL))
            {
                merged = current; mergeImagingSettings(merged, patch);
            }
            std::string imagingError;
            if (!_client->setImagingSettings(videoSource, merged, true, &imagingError))
            {
                OSG_WARN << "[osgVerse::OnvifDevice] SetImagingSettings failed: "
                         << imagingError << std::endl;
                setError(error, imagingError); return false;
            }
            OSG_INFO << "[osgVerse::OnvifDevice] Applied imaging settings" << std::endl;
        }

        if (options.hasEncoderWidth || options.hasEncoderHeight ||
            options.hasEncoderFrameRate || options.hasEncoderBitrate)
        {
            OnvifVideoEncoderConfig cfg;
            std::string encError;
            if (!_client->getVideoEncoderConfigurations("", cfg, &encError))
            {
                OSG_WARN << "[osgVerse::OnvifDevice] GetVideoEncoderConfiguration failed: "
                         << encError << std::endl;
                setError(error, encError); return false;
            }
            if (options.hasEncoderWidth && options.encoderWidth > 0) cfg.width = options.encoderWidth;
            if (options.hasEncoderHeight && options.encoderHeight > 0) cfg.height = options.encoderHeight;
            if (options.hasEncoderFrameRate && options.encoderFrameRate > 0.0)
            { cfg.frameRate = options.encoderFrameRate; cfg.hasRateControl = true; }
            if (options.hasEncoderBitrate && options.encoderBitrate > 0.0)
            { cfg.bitrate = options.encoderBitrate; cfg.hasRateControl = true; }
            if (!_client->setVideoEncoderConfiguration(cfg, true, &encError))
            {
                OSG_WARN << "[osgVerse::OnvifDevice] SetVideoEncoderConfiguration failed: "
                         << encError << std::endl;
                setError(error, encError); return false;
            }
            OSG_INFO << "[osgVerse::OnvifDevice] Applied video encoder settings" << std::endl;
        }
        return true;
    }

    bool OnvifDevice::getCalibration(Calibration& out) const
    {
        out = Calibration(); return false;
    }

    bool OnvifDevice::supports(StreamType type) const
    { return type == StreamType::RGB; }

    bool OnvifDevice::startStream(StreamType mask)
    {
        if ((static_cast<unsigned int>(mask) & static_cast<unsigned int>(StreamType::RGB)) == 0)
            return false;
        if (isStreaming(StreamType::RGB)) return true;
        if (!_client || !_client->isConnected())
        {
            OSG_WARN << "[osgVerse::OnvifDevice] Device not connected" << std::endl;
            return false;
        }

        std::string mode = lowerCopy(_streamMode);
        if (mode != "snapshot")
        {
            std::string streamUri, error;
            if (_client->getStreamUri("", streamUri, &error) && !streamUri.empty())
            {
                std::string urlWithCredentials = injectUrlCredentials(streamUri, _client->getUsername(),
                                                                     _client->getPassword());
                _rtsp.reset(new OnvifRtspDecoder);
                if (_rtsp->open(urlWithCredentials, _rtspTransport, _timeoutSeconds, &error))
                {
                    _stopThread = false; _activeRtsp = true;
                    _captureThread = std::thread(&OnvifDevice::rtspCaptureLoop, this);
                    updateActiveStreams(StreamType::RGB, StreamType::Unknown);
                    setState(DeviceState::Streaming);
                    OSG_NOTICE << "[osgVerse::OnvifDevice] Streaming via " << streamUri << std::endl;
                    return true;
                }
                _rtsp.reset();
                OSG_WARN << "[osgVerse::OnvifDevice] RTSP stream failed: " << error << std::endl;
            }
            else
            {
                OSG_WARN << "[osgVerse::OnvifDevice] GetStreamUri failed: " << error << std::endl;
            }
            if (mode == "rtsp") return false;
        }

        // Snapshot polling mode (explicit or Auto fallback)
        std::string snapshotUri, error;
        if (!_client->getSnapshotUri("", snapshotUri, &error) || snapshotUri.empty())
        {
            OSG_WARN << "[osgVerse::OnvifDevice] GetSnapshotUri failed: " << error << std::endl;
            return false;
        }
        _snapshotUri = snapshotUri;
        _stopThread = false; _activeRtsp = false;
        _captureThread = std::thread(&OnvifDevice::snapshotCaptureLoop, this);
        updateActiveStreams(StreamType::RGB, StreamType::Unknown);
        setState(DeviceState::Streaming);
        OSG_NOTICE << "[osgVerse::OnvifDevice] Streaming via snapshot polling ("
                   << _snapshotInterval << "s): " << snapshotUri << std::endl;
        return true;
    }

    bool OnvifDevice::stopStream(StreamType mask)
    {
        if ((static_cast<unsigned int>(mask) & static_cast<unsigned int>(StreamType::RGB)) == 0)
            return true;
        _stopThread = true;
        if (_rtsp) _rtsp->requestStop();
        if (_captureThread.joinable()) _captureThread.join();
        if (_rtsp) { _rtsp->close(); _rtsp.reset(); }
        _activeRtsp = false;
        updateActiveStreams(StreamType::Unknown, StreamType::RGB);
        if (getState() == DeviceState::Streaming) setState(DeviceState::Connected);
        return true;
    }

    void OnvifDevice::rtspCaptureLoop()
    {
        while (!_stopThread.load())
        {
            if (!_rtsp) break;
            std::string error;
            osg::ref_ptr<osg::Image> image = _rtsp->readFrame(&error);
            if (!image.valid())
            {
                if (!_stopThread.load())
                {
                    reportError(StreamType::RGB);
                    OSG_WARN << "[osgVerse::OnvifDevice] RTSP stream ended: " << error << std::endl;
                    updateActiveStreams(StreamType::Unknown, StreamType::RGB);
                    if (getState() == DeviceState::Streaming) setState(DeviceState::Connected);
                }
                break;
            }
            osg::ref_ptr<ImageFrame> frame = new ImageFrame;
            frame->timestamp = (unsigned long long)std::chrono::duration_cast<std::chrono::nanoseconds>(
                std::chrono::steady_clock::now().time_since_epoch()).count();
            frame->frameIndex = (unsigned int)_frameIndex++;
            frame->image = image;
            notifyImage(StreamType::RGB, frame.get());
        }
    }

    void OnvifDevice::snapshotCaptureLoop()
    {
        int failures = 0;
        while (!_stopThread.load())
        {
            std::string error;
            osg::ref_ptr<osg::Image> image = fetchSnapshot(_snapshotUri, &error);
            if (!image.valid())
            {
                if (!_stopThread.load())
                {
                    reportError(StreamType::RGB);
                    if (failures == 0)
                        OSG_WARN << "[osgVerse::OnvifDevice] Snapshot fetch failed: " << error << std::endl;
                    ++failures;
                }
            }
            else
            {
                failures = 0;
                osg::ref_ptr<ImageFrame> frame = new ImageFrame;
                frame->timestamp = (unsigned long long)std::chrono::duration_cast<std::chrono::nanoseconds>(
                    std::chrono::steady_clock::now().time_since_epoch()).count();
                frame->frameIndex = (unsigned int)_frameIndex++;
                frame->image = image;
                notifyImage(StreamType::RGB, frame.get());
            }

            int totalMs = (int)(clampFloat(_snapshotInterval, 0.05f, 3600.0f) * 1000.0f);
            for (int elapsed = 0; elapsed < totalMs && !_stopThread.load();)
            {
                int step = std::min(50, totalMs - elapsed);
                std::this_thread::sleep_for(std::chrono::milliseconds(step));
                elapsed += step;
            }
        }
        if (!_stopThread.load())
        {
            updateActiveStreams(StreamType::Unknown, StreamType::RGB);
            if (getState() == DeviceState::Streaming) setState(DeviceState::Connected);
        }
    }

    osg::ref_ptr<osg::Image> OnvifDevice::fetchSnapshot(const std::string& uri, std::string* error)
    {
        if (!_client) { setError(error, "Device not connected"); return NULL; }
        std::vector<unsigned char> data; std::string mimeType, httpError;
        if (!_client->downloadResource(uri, data, mimeType, &httpError))
        { setError(error, httpError); return NULL; }
        return decodeImageData(data, mimeType, error);
    }

    osg::ref_ptr<osg::Image> OnvifDevice::decodeImageData(const std::vector<unsigned char>& data,
                                                           const std::string& mimeType,
                                                           std::string* error) const
    {
        std::string extension = "jpg";
        if (mimeType.find("png") != std::string::npos) extension = "png";
        else if (mimeType.find("jpeg") == std::string::npos && mimeType.find("jpg") == std::string::npos)
        {
            if (data.size() > 3 && data[0] == 0x89 && data[1] == 0x50 && data[2] == 0x4E && data[3] == 0x47)
                extension = "png";
        }
        osgDB::ReaderWriter* reader = osgDB::Registry::instance()->getReaderWriterForExtension(extension);
        if (!reader && extension == "jpg")
            reader = osgDB::Registry::instance()->getReaderWriterForExtension("jpeg");
        if (!reader) reader = osgDB::Registry::instance()->getReaderWriterForExtension("png");
        if (!reader)
        {
            setError(error, "No osgDB image reader available for snapshot (" + extension + ")");
            return NULL;
        }
        std::stringstream stream(std::ios::in | std::ios::out | std::ios::binary);
        stream.write((const char*)data.data(), (std::streamsize)data.size());
        stream.seekg(0);
        osgDB::ReaderWriter::ReadResult result = reader->readImage(stream, NULL);
        if (!result.validImage())
        {
            setError(error, "Failed to decode snapshot image: " + result.statusMessage());
            return NULL;
        }
        return result.takeImage();
    }

    osg::ref_ptr<osg::Image> OnvifDevice::grabSnapshot(std::string* error)
    {
        if (!_client || !_client->isConnected())
        { setError(error, "Device not connected"); return NULL; }
        std::string uri;
        if (!_client->getSnapshotUri("", uri, error)) return NULL;
        return fetchSnapshot(uri, error);
    }

    std::string OnvifDevice::injectUrlCredentials(const std::string& url,
                                                  const std::string& username,
                                                  const std::string& password)
    {
        if (username.empty() && password.empty()) return url;
        size_t schemePos = url.find("://");
        if (schemePos == std::string::npos) return url;
        std::string scheme = lowerCopy(url.substr(0, schemePos));
        if (scheme != "rtsp" && scheme != "rtsps") return url;

        std::string rest = url.substr(schemePos + 3);
        size_t slash = rest.find('/');
        std::string authority = (slash == std::string::npos) ? rest : rest.substr(0, slash);
        std::string path = (slash == std::string::npos) ? std::string() : rest.substr(slash);
        size_t at = authority.rfind('@');
        if (at != std::string::npos) authority = authority.substr(at + 1);
        return url.substr(0, schemePos + 3) + percentEncode(username) + ":" +
               percentEncode(password) + "@" + authority + path;
    }

    bool OnvifDevice::selectProfile(const std::string& tokenOrName, std::string* error)
    {
        if (!_client || !_client->isConnected())
        { setError(error, "Device not connected"); return false; }
        return _client->selectProfile(tokenOrName, error);
    }

    std::string OnvifDevice::getActiveProfileToken() const
    { return _client ? _client->getActiveProfileToken() : std::string(); }

    std::string OnvifDevice::getVideoSourceToken() const
    { return _client ? _client->getVideoSourceToken() : std::string(); }

    bool OnvifDevice::getStreamUri(std::string& uri, std::string* error)
    {
        if (!_client || !_client->isConnected())
        { setError(error, "Device not connected"); return false; }
        return _client->getStreamUri("", uri, error);
    }

    bool OnvifDevice::getSnapshotUri(std::string& uri, std::string* error)
    {
        if (!_client || !_client->isConnected())
        { setError(error, "Device not connected"); return false; }
        return _client->getSnapshotUri("", uri, error);
    }

    osg::ref_ptr<GpuResourceDemuxerMuxerContainer>
    OnvifDevice::createVideoDemuxerContainer(std::string* error)
    {
        if (!_client || !_client->isConnected())
        { setError(error, "Device not connected"); return NULL; }
        std::string streamUri;
        if (!_client->getStreamUri("", streamUri, error) || streamUri.empty()) return NULL;

        std::string urlWithCredentials = injectUrlCredentials(
            streamUri, _client->getUsername(), _client->getPassword());
        osg::ref_ptr<OnvifVideoDemuxer> demuxer = new OnvifVideoDemuxer;
        if (!demuxer->open(urlWithCredentials, _rtspTransport, _timeoutSeconds, error))
            return NULL;
        if (demuxer->getVideoCodec() == CODEC_INVALID)
        {
            setError(error, "Unsupported video codec in ONVIF stream");
            return NULL;
        }

        osg::ref_ptr<GpuResourceDemuxerMuxerContainer> container =
            new GpuResourceDemuxerMuxerContainer;
        container->setDemuxer(demuxer.get());
        OSG_NOTICE << "[osgVerse::OnvifDevice] Created compressed stream demuxer for "
                   << streamUri << " (" << demuxer->getWidth() << "x" << demuxer->getHeight()
                   << ", codec=" << (int)demuxer->getVideoCodec() << ")" << std::endl;
        return container;
    }

    bool OnvifDevice::getVideoEncoderConfig(OnvifVideoEncoderConfig& config, std::string* error)
    {
        if (!_client || !_client->isConnected())
        { setError(error, "Device not connected"); return false; }
        return _client->getVideoEncoderConfigurations("", config, error);
    }

    bool OnvifDevice::setVideoEncoderConfig(const OnvifVideoEncoderConfig& config,
                                            bool forcePersistence, std::string* error)
    {
        if (!_client || !_client->isConnected())
        { setError(error, "Device not connected"); return false; }
        return _client->setVideoEncoderConfiguration(config, forcePersistence, error);
    }

    bool OnvifDevice::setVideoEncoder(int width, int height, double frameRate, double bitrateKbps,
                                      bool forcePersistence, std::string* error)
    {
        OnvifVideoEncoderConfig config;
        if (!getVideoEncoderConfig(config, error)) return false;
        if (width > 0) config.width = width;
        if (height > 0) config.height = height;
        if (frameRate > 0.0) { config.frameRate = frameRate; config.hasRateControl = true; }
        if (bitrateKbps > 0.0) { config.bitrate = bitrateKbps; config.hasRateControl = true; }
        return setVideoEncoderConfig(config, forcePersistence, error);
    }

    bool OnvifDevice::getImagingSettings(OnvifImagingSettings& settings, std::string* error)
    {
        if (!_client || !_client->isConnected())
        { setError(error, "Device not connected"); return false; }
        std::string token = _client->getVideoSourceToken();
        if (token.empty()) { setError(error, "No video source token"); return false; }
        return _client->getImagingSettings(token, settings, error);
    }

    bool OnvifDevice::setImagingSettings(const OnvifImagingSettings& settings, bool mergeWithCurrent,
                                         bool forcePersistence, std::string* error)
    {
        if (!_client || !_client->isConnected())
        { setError(error, "Device not connected"); return false; }
        std::string token = _client->getVideoSourceToken();
        if (token.empty()) { setError(error, "No video source token"); return false; }
        OnvifImagingSettings outgoing = settings;
        if (mergeWithCurrent)
        {
            OnvifImagingSettings current;
            if (_client->getImagingSettings(token, current, NULL))
            {
                mergeImagingSettings(current, settings);
                outgoing = current;
            }
        }
        return _client->setImagingSettings(token, outgoing, forcePersistence, error);
    }

    bool OnvifDevice::getImagingOptions(OnvifImagingOptions& options, std::string* error)
    {
        if (!_client || !_client->isConnected())
        { setError(error, "Device not connected"); return false; }
        std::string token = _client->getVideoSourceToken();
        if (token.empty()) { setError(error, "No video source token"); return false; }
        return _client->getImagingOptions(token, options, error);
    }

    bool OnvifDevice::moveFocus(float speed, std::string* error)
    {
        if (!_client || !_client->isConnected())
        { setError(error, "Device not connected"); return false; }
        std::string token = _client->getVideoSourceToken();
        if (token.empty()) { setError(error, "No video source token"); return false; }
        return _client->moveFocus(token, speed, error);
    }

    bool OnvifDevice::stopFocus(std::string* error)
    {
        if (!_client || !_client->isConnected())
        { setError(error, "Device not connected"); return false; }
        std::string token = _client->getVideoSourceToken();
        if (token.empty()) { setError(error, "No video source token"); return false; }
        return _client->stopFocus(token, error);
    }

    bool OnvifDevice::ptzContinuousMove(float pan, float tilt, float zoom, float timeoutSeconds,
                                        std::string* error)
    {
        if (!_client || !_client->isConnected())
        { setError(error, "Device not connected"); return false; }
        return _client->ptzContinuousMove("", pan, tilt, zoom, timeoutSeconds, error);
    }

    bool OnvifDevice::ptzStop(bool panTilt, bool zoom, std::string* error)
    {
        if (!_client || !_client->isConnected())
        { setError(error, "Device not connected"); return false; }
        return _client->ptzStop("", panTilt, zoom, error);
    }

    bool OnvifDevice::ptzAbsoluteMove(float pan, float tilt, float zoom, float speedPanTilt,
                                      float speedZoom, std::string* error)
    {
        if (!_client || !_client->isConnected())
        { setError(error, "Device not connected"); return false; }
        return _client->ptzAbsoluteMove("", pan, tilt, zoom, speedPanTilt, speedZoom, error);
    }

    bool OnvifDevice::ptzRelativeMove(float pan, float tilt, float zoom, float speedPanTilt,
                                      float speedZoom, std::string* error)
    {
        if (!_client || !_client->isConnected())
        { setError(error, "Device not connected"); return false; }
        return _client->ptzRelativeMove("", pan, tilt, zoom, speedPanTilt, speedZoom, error);
    }

    bool OnvifDevice::ptzGetPresets(std::vector<OnvifPTZPreset>& presets, std::string* error)
    {
        if (!_client || !_client->isConnected())
        { setError(error, "Device not connected"); return false; }
        return _client->ptzGetPresets("", presets, error);
    }

    bool OnvifDevice::ptzGotoPreset(const std::string& presetToken, std::string* error)
    {
        if (!_client || !_client->isConnected())
        { setError(error, "Device not connected"); return false; }
        return _client->ptzGotoPreset("", presetToken, error);
    }

    bool OnvifDevice::ptzSetPreset(const std::string& name, std::string& presetToken, std::string* error)
    {
        if (!_client || !_client->isConnected())
        { setError(error, "Device not connected"); return false; }
        return _client->ptzSetPreset("", name, presetToken, error);
    }

    bool OnvifDevice::ptzRemovePreset(const std::string& presetToken, std::string* error)
    {
        if (!_client || !_client->isConnected())
        { setError(error, "Device not connected"); return false; }
        return _client->ptzRemovePreset("", presetToken, error);
    }

    bool OnvifDevice::ptzGotoHomePosition(std::string* error)
    {
        if (!_client || !_client->isConnected())
        { setError(error, "Device not connected"); return false; }
        return _client->ptzGotoHomePosition("", error);
    }

    bool OnvifDevice::ptzSetHomePosition(std::string* error)
    {
        if (!_client || !_client->isConnected())
        { setError(error, "Device not connected"); return false; }
        return _client->ptzSetHomePosition("", error);
    }

    bool OnvifDevice::ptzGetStatus(OnvifPTZPosition& position, std::string* error)
    {
        if (!_client || !_client->isConnected())
        { setError(error, "Device not connected"); return false; }
        return _client->ptzGetStatus("", position, error);
    }
}
