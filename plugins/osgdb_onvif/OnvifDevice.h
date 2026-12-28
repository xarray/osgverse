#ifndef OSGVERSE_PLUGIN_ONVIF_DEVICE_H
#define OSGVERSE_PLUGIN_ONVIF_DEVICE_H

#include <osg/Image>
#include <osgDB/Options>
#include <pipeline/ExternalTexture2D.h>
#include <readerwriter/VisionDevice.h>
#include "OnvifClient.h"

#include <atomic>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace osgVerse
{
    class OnvifRtspDecoder;

    /// ONVIF IP camera device with VisionInputDevice interface.
    ///
    /// Pseudo-loader usage:
    ///   osgDB::readObjectFile("192.168.1.13.device_onvif",
    ///                         new osgDB::Options("Username=admin Password=admin"))
    /// or with a filename stem ignored and Address supplied in options.
    ///
    /// Connection / stream options:
    ///   Address         : host, host:port or full device_service URL (overrides filename stem)
    ///   Username        : ONVIF user name
    ///   Password        : ONVIF password
    ///   Profile         : profile token, name or numeric index (default = first)
    ///   StreamMode      : Auto / RTSP / Snapshot (default = Auto; falls back to Snapshot)
    ///   RtspTransport   : tcp / udp (default = tcp)
    ///   Timeout         : HTTP timeout in seconds (default = 10)
    ///   SnapshotInterval: seconds between snapshot polls in Snapshot mode (default = 1.0)
    ///   PreserveAddress : rewrite discovered service/stream hosts to Address host (default = false)
    ///   UseWSSecurity   : add WS-Security UsernameToken digest header (default = true)
    ///   StreamUri       : optional fixed RTSP/HTTP stream URL (skip GetStreamUri)
    ///   SnapshotUri     : optional fixed JPEG snapshot URL (skip GetSnapshotUri)
    ///
    /// Runtime options applied by configure():
    ///   EncoderWidth / EncoderHeight / EncoderFrameRate / EncoderBitrate
    ///   Brightness / Contrast / ColorSaturation / Sharpness
    ///   ExposureMode / ExposureTime / Gain / WhiteBalanceMode / BacklightMode
    ///   WideDynamicRangeMode / IrCutFilter / AutoFocusMode
    class OnvifDevice : public VisionInputDevice
    {
    public:
        OnvifDevice();
        virtual ~OnvifDevice();

        // VisionInputDevice interface
        virtual const char* getDeviceClassName() const { return "ONVIF"; }
        virtual const char* getDeviceModelName() const { return _modelName.c_str(); }
        virtual std::string getSerialNumber() const { return _serialNumber; }
        virtual std::string getFirmwareVersion() const { return _firmwareVersion; }

        virtual bool connect(const osgDB::Options* opts);
        virtual bool disconnect();
        virtual bool configure(const osgDB::Options* opts);
        virtual bool getCalibration(Calibration& out) const;
        virtual bool startStream(StreamType mask);
        virtual bool stopStream(StreamType mask);
        virtual bool supports(StreamType type) const;

        // Address hint from pseudo-file name (e.g. 192.168.1.13.device_onvif)
        void setAddressHint(const std::string& address) { _addressHint = address; }

        // Device information & profiles
        const OnvifDeviceInfo& getDeviceInfo() const { return _client ? _client->getDeviceInfo() : _emptyDeviceInfo(); }
        const std::vector<OnvifProfileInfo>& getProfiles() const;
        bool selectProfile(const std::string& tokenOrName, std::string* error = NULL);
        std::string getActiveProfileToken() const;
        std::string getVideoSourceToken() const;
        std::string getDeviceServiceUrl() const { return _client ? _client->getDeviceServiceUrl() : std::string(); }

        // Playback & snapshots
        bool getStreamUri(std::string& uri, std::string* error = NULL);
        bool getSnapshotUri(std::string& uri, std::string* error = NULL);
        osg::ref_ptr<osg::Image> grabSnapshot(std::string* error = NULL);

        /// Create a compressed-video demuxer container (H.264/H.265 Annex-B packets)
        /// which can be passed directly to hardware codec readers (codec_nv / codec_va /
        /// codec_mt). The default VisionInputDevice RGB stream continues to use the
        /// built-in FFmpeg software decoder.
        osg::ref_ptr<GpuResourceDemuxerMuxerContainer> createVideoDemuxerContainer(std::string* error = NULL);

        // Video encoder control (resolution / frame rate / bitrate)
        bool getVideoEncoderConfig(OnvifVideoEncoderConfig& config, std::string* error = NULL);
        bool setVideoEncoderConfig(const OnvifVideoEncoderConfig& config, bool forcePersistence = true,
                                   std::string* error = NULL);
        bool setVideoEncoder(int width, int height, double frameRate, double bitrateKbps,
                             bool forcePersistence = true, std::string* error = NULL);

        // Imaging control
        bool getImagingSettings(OnvifImagingSettings& settings, std::string* error = NULL);
        bool setImagingSettings(const OnvifImagingSettings& settings, bool mergeWithCurrent = true,
                                bool forcePersistence = true, std::string* error = NULL);
        bool getImagingOptions(OnvifImagingOptions& options, std::string* error = NULL);
        bool moveFocus(float speed, std::string* error = NULL);
        bool stopFocus(std::string* error = NULL);

        // PTZ control
        bool ptzContinuousMove(float pan, float tilt, float zoom, float timeoutSeconds = 1.0f,
                               std::string* error = NULL);
        bool ptzStop(bool panTilt = true, bool zoom = true, std::string* error = NULL);
        bool ptzAbsoluteMove(float pan, float tilt, float zoom, float speedPanTilt = 0.5f,
                             float speedZoom = 0.5f, std::string* error = NULL);
        bool ptzRelativeMove(float pan, float tilt, float zoom, float speedPanTilt = 0.5f,
                             float speedZoom = 0.5f, std::string* error = NULL);
        bool ptzGetPresets(std::vector<OnvifPTZPreset>& presets, std::string* error = NULL);
        bool ptzGotoPreset(const std::string& presetToken, std::string* error = NULL);
        bool ptzSetPreset(const std::string& name, std::string& presetToken, std::string* error = NULL);
        bool ptzRemovePreset(const std::string& presetToken, std::string* error = NULL);
        bool ptzGotoHomePosition(std::string* error = NULL);
        bool ptzSetHomePosition(std::string* error = NULL);
        bool ptzGetStatus(OnvifPTZPosition& position, std::string* error = NULL);

    protected:
        struct Options
        {
            std::string address, username, password, profile;
            std::string streamMode, rtspTransport, streamUri, snapshotUri;
            int timeout;
            float snapshotInterval;
            bool preserveAddress, useWSSecurity;
            bool hasBrightness, hasContrast, hasColorSaturation, hasSharpness;
            float brightness, contrast, colorSaturation, sharpness;
            bool hasExposureMode, hasExposureTime, hasGain, hasWhiteBalanceMode;
            std::string exposureMode, whiteBalanceMode;
            float exposureTime, gain;
            bool hasBacklightMode, hasWideDynamicMode, hasIrCutFilter, hasAutoFocusMode;
            std::string backlightMode, wideDynamicMode, irCutFilter, autoFocusMode;
            bool hasBacklightLevel, hasWideDynamicLevel;
            float backlightLevel, wideDynamicLevel;
            bool hasEncoderWidth, hasEncoderHeight, hasEncoderFrameRate, hasEncoderBitrate;
            int encoderWidth, encoderHeight;
            double encoderFrameRate, encoderBitrate;

            Options()
            :   timeout(10), snapshotInterval(1.0f), preserveAddress(false), useWSSecurity(true),
                hasBrightness(false), hasContrast(false), hasColorSaturation(false), hasSharpness(false),
                brightness(0.0f), contrast(0.0f), colorSaturation(0.0f), sharpness(0.0f),
                hasExposureMode(false), hasExposureTime(false), hasGain(false), hasWhiteBalanceMode(false),
                exposureTime(0.0f), gain(0.0f), hasBacklightMode(false), hasWideDynamicMode(false),
                hasIrCutFilter(false), hasAutoFocusMode(false), hasBacklightLevel(false),
                hasWideDynamicLevel(false), backlightLevel(0.0f), wideDynamicLevel(0.0f),
                hasEncoderWidth(false), hasEncoderHeight(false), hasEncoderFrameRate(false),
                hasEncoderBitrate(false), encoderWidth(0), encoderHeight(0),
                encoderFrameRate(0.0), encoderBitrate(0.0) {}
        };

        static const OnvifDeviceInfo& _emptyDeviceInfo();
        void parseOptions(const osgDB::Options* opts, Options& out) const;
        bool applyRuntimeOptions(const Options& opts, std::string* error);

        void rtspCaptureLoop();
        void snapshotCaptureLoop();
        osg::ref_ptr<osg::Image> decodeImageData(const std::vector<unsigned char>& data,
                                                 const std::string& mimeType, std::string* error) const;
        osg::ref_ptr<osg::Image> fetchSnapshot(const std::string& uri, std::string* error);
        static std::string injectUrlCredentials(const std::string& url,
                                                const std::string& username, const std::string& password);

        std::unique_ptr<OnvifClient> _client;
        std::unique_ptr<OnvifRtspDecoder> _rtsp;
        std::thread _captureThread;
        std::atomic<bool> _stopThread;
        osg::ref_ptr<osg::Image> _cacheImage;
        std::string _snapshotUri;
        std::string _addressHint;
        std::string _username, _password;
        std::string _modelName, _serialNumber, _firmwareVersion;
        std::string _streamMode, _rtspTransport;
        float _snapshotInterval;
        int _timeoutSeconds;
        unsigned long long _frameIndex;
        bool _activeRtsp;
    };
}

#endif
