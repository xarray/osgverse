#ifndef OSGVERSE_PLUGIN_ONVIF_CLIENT_H
#define OSGVERSE_PLUGIN_ONVIF_CLIENT_H

#include <map>
#include <mutex>
#include <string>
#include <vector>

namespace osgVerse
{
    struct OnvifDeviceInfo
    {
        std::string manufacturer, model, firmwareVersion, serialNumber, hardwareId;
    };

    struct OnvifProfileInfo
    {
        std::string token, name;
        std::string videoSourceToken, videoSourceConfigToken;
        std::string encoderToken, encoding;
        int width, height;
        double frameRate, bitrate, quality;
        std::string ptzConfigToken, ptzNodeToken;
        bool hasEncoder, hasPtz;

        OnvifProfileInfo()
        :   width(0), height(0), frameRate(0.0), bitrate(0.0), quality(0.0),
            hasEncoder(false), hasPtz(false) {}
    };

    struct OnvifVideoEncoderConfig
    {
        std::string token, name, encoding, sessionTimeout;
        std::string h264Profile;
        int width, height, encodingInterval, govLength;
        double frameRate, bitrate, quality;
        bool hasRateControl, hasH264, hasMulticast;
        std::string multicastType, multicastIPv4, multicastIPv6;
        int multicastPort, multicastTTL;
        bool multicastAutoStart;

        OnvifVideoEncoderConfig()
        :   width(0), height(0), encodingInterval(1), govLength(0),
            frameRate(0.0), bitrate(0.0), quality(0.0),
            hasRateControl(false), hasH264(false), hasMulticast(false),
            multicastPort(0), multicastTTL(0), multicastAutoStart(false) {}
    };

    struct OnvifFloatRange
    {
        float minValue, maxValue;
        bool valid;
        OnvifFloatRange() : minValue(0.0f), maxValue(0.0f), valid(false) {}
    };

    struct OnvifIntRange
    {
        int minValue, maxValue;
        bool valid;
        OnvifIntRange() : minValue(0), maxValue(0), valid(false) {}
    };

    struct OnvifImagingOptions
    {
        OnvifFloatRange brightness, contrast, colorSaturation, sharpness;
        OnvifFloatRange exposureTime, gain, iris;
        OnvifFloatRange focusDefaultSpeed, focusNearLimit, focusFarLimit;
        OnvifFloatRange backlightLevel, wideDynamicLevel;
        OnvifIntRange qualityRange;
        std::vector<std::string> backlightModes, exposureModes, focusModes;
        std::vector<std::string> whiteBalanceModes, irCutFilterModes, wideDynamicModes;
    };

    struct OnvifImagingSettings
    {
        bool hasBacklightCompensation; std::string backlightMode; bool hasBacklightLevel; float backlightLevel;
        bool hasBrightness; float brightness;
        bool hasColorSaturation; float colorSaturation;
        bool hasContrast; float contrast;
        bool hasExposure; std::string exposureMode; bool hasExposurePriority; std::string exposurePriority;
        bool hasMinExposureTime; float minExposureTime;
        bool hasMaxExposureTime; float maxExposureTime;
        bool hasMinGain; float minGain;
        bool hasMaxGain; float maxGain;
        bool hasMinIris; float minIris;
        bool hasMaxIris; float maxIris;
        bool hasExposureTime; float exposureTime;
        bool hasGain; float gain;
        bool hasIris; float iris;
        bool hasFocus; std::string autoFocusMode;
        bool hasDefaultSpeed; float defaultSpeed;
        bool hasNearLimit; float nearLimit;
        bool hasFarLimit; float farLimit;
        bool hasIrCutFilter; std::string irCutFilter;
        bool hasSharpness; float sharpness;
        bool hasWideDynamicRange; std::string wideDynamicMode;
        bool hasWideDynamicLevel; float wideDynamicLevel;
        bool hasWhiteBalance; std::string whiteBalanceMode;
        bool hasCrGain; float crGain;
        bool hasCbGain; float cbGain;
        bool hasImageStabilization; std::string imageStabilizationMode;

        OnvifImagingSettings()
        :   hasBacklightCompensation(false), hasBacklightLevel(false), backlightLevel(0.0f),
            hasBrightness(false), brightness(0.0f), hasColorSaturation(false), colorSaturation(0.0f),
            hasContrast(false), contrast(0.0f), hasExposure(false), hasExposurePriority(false),
            hasMinExposureTime(false), minExposureTime(0.0f), hasMaxExposureTime(false), maxExposureTime(0.0f),
            hasMinGain(false), minGain(0.0f), hasMaxGain(false), maxGain(0.0f),
            hasMinIris(false), minIris(0.0f), hasMaxIris(false), maxIris(0.0f),
            hasExposureTime(false), exposureTime(0.0f), hasGain(false), gain(0.0f), hasIris(false), iris(0.0f),
            hasFocus(false), hasDefaultSpeed(false), defaultSpeed(0.0f),
            hasNearLimit(false), nearLimit(0.0f), hasFarLimit(false), farLimit(0.0f),
            hasIrCutFilter(false), hasSharpness(false), sharpness(0.0f),
            hasWideDynamicRange(false), hasWideDynamicLevel(false), wideDynamicLevel(0.0f),
            hasWhiteBalance(false), hasCrGain(false), crGain(0.0f), hasCbGain(false), cbGain(0.0f),
            hasImageStabilization(false) {}
    };

    struct OnvifPTZPreset
    {
        std::string token, name;
    };

    struct OnvifPTZPosition
    {
        bool hasPanTilt, hasZoom;
        float pan, tilt, zoom;
        OnvifPTZPosition() : hasPanTilt(false), hasZoom(false), pan(0.0f), tilt(0.0f), zoom(0.0f) {}
    };

    /// Lightweight ONVIF SOAP client (Device / Media / Media2 / Imaging / PTZ).
    /// Uses libhv for HTTP/HTTPS, WS-Security UsernameToken PasswordDigest and
    /// HTTP Digest (MD5 / SHA-1 / SHA-256) or Basic authentication.
    class OnvifClient
    {
    public:
        OnvifClient();
        ~OnvifClient();

        void setDeviceAddress(const std::string& addressOrUrl);
        void setUsername(const std::string& user);
        void setPassword(const std::string& pass);
        void setUseWSSecurity(bool enable);
        void setPreserveAddress(bool enable);
        void setTimeoutSeconds(int seconds);
        void setPreferredProfile(const std::string& tokenOrName);
        void setFixedStreamUri(const std::string& uri);
        void setFixedSnapshotUri(const std::string& uri);

        const std::string& getDeviceAddress() const { return _inputAddress; }
        const std::string& getUsername() const { return _username; }
        const std::string& getPassword() const { return _password; }
        const std::string& getFixedStreamUri() const { return _fixedStreamUri; }
        const std::string& getFixedSnapshotUri() const { return _fixedSnapshotUri; }
        int getTimeoutSeconds() const { return _timeoutSeconds; }
        std::string getDeviceServiceUrl() const { return _deviceUrl; }
        bool isConnected() const { return _connected; }

        bool connect(std::string* error = NULL);
        void disconnect();

        const OnvifDeviceInfo& getDeviceInfo() const { return _deviceInfo; }
        const std::vector<OnvifProfileInfo>& getProfiles() const { return _profiles; }
        const OnvifProfileInfo* getActiveProfile() const;
        const std::string& getActiveProfileToken() const;
        const std::string& getVideoSourceToken() const;
        bool selectProfile(const std::string& tokenOrName, std::string* error = NULL);
        bool refreshProfiles(std::string* error = NULL);
        bool hasService(const std::string& serviceKey) const;

        // Media
        bool getStreamUri(const std::string& profileToken, std::string& uri, std::string* error = NULL);
        bool getSnapshotUri(const std::string& profileToken, std::string& uri, std::string* error = NULL);
        bool getVideoEncoderConfigurations(const std::string& configurationToken,
                                           OnvifVideoEncoderConfig& config, std::string* error = NULL);
        bool setVideoEncoderConfiguration(const OnvifVideoEncoderConfig& config, bool forcePersistence = true,
                                          std::string* error = NULL);
        bool downloadResource(const std::string& url, std::vector<unsigned char>& data,
                              std::string& mimeType, std::string* error = NULL);

        // Imaging
        bool getImagingSettings(const std::string& videoSourceToken, OnvifImagingSettings& settings,
                                std::string* error = NULL);
        bool setImagingSettings(const std::string& videoSourceToken, const OnvifImagingSettings& settings,
                                bool forcePersistence = true, std::string* error = NULL);
        bool getImagingOptions(const std::string& videoSourceToken, OnvifImagingOptions& options,
                               std::string* error = NULL);
        bool moveFocus(const std::string& videoSourceToken, float speed, std::string* error = NULL);
        bool stopFocus(const std::string& videoSourceToken, std::string* error = NULL);

        // PTZ
        bool ptzContinuousMove(const std::string& profileToken, float pan, float tilt, float zoom,
                               float timeoutSeconds, std::string* error = NULL);
        bool ptzStop(const std::string& profileToken, bool panTilt, bool zoom, std::string* error = NULL);
        bool ptzAbsoluteMove(const std::string& profileToken, float pan, float tilt, float zoom,
                             float speedPanTilt, float speedZoom, std::string* error = NULL);
        bool ptzRelativeMove(const std::string& profileToken, float pan, float tilt, float zoom,
                             float speedPanTilt, float speedZoom, std::string* error = NULL);
        bool ptzGetPresets(const std::string& profileToken, std::vector<OnvifPTZPreset>& presets,
                           std::string* error = NULL);
        bool ptzGotoPreset(const std::string& profileToken, const std::string& presetToken,
                           std::string* error = NULL);
        bool ptzSetPreset(const std::string& profileToken, const std::string& name,
                          std::string& presetToken, std::string* error = NULL);
        bool ptzRemovePreset(const std::string& profileToken, const std::string& presetToken,
                             std::string* error = NULL);
        bool ptzGotoHomePosition(const std::string& profileToken, std::string* error = NULL);
        bool ptzSetHomePosition(const std::string& profileToken, std::string* error = NULL);
        bool ptzGetStatus(const std::string& profileToken, OnvifPTZPosition& position, std::string* error = NULL);

    protected:
        struct HttpResponseData
        {
            int statusCode;
            std::string body, contentType, wwwAuthenticate;
            HttpResponseData() : statusCode(0) {}
        };
        enum HttpMethod { HttpGet, HttpPost };
        struct DigestChallenge
        {
            bool valid;
            std::string scheme, realm, nonce, qop, opaque, algorithm;
            unsigned int nc;
            DigestChallenge() : valid(false), nc(0) {}
        };

        bool httpRequest(HttpMethod method, const std::string& url,
                         const std::map<std::string, std::string>& headers,
                         const std::string& body, HttpResponseData& response, std::string* error);
        bool sendHttpOnce(HttpMethod method, const std::string& url,
                          const std::map<std::string, std::string>& headers,
                          const std::string& body, HttpResponseData& response, std::string* error);
        bool postSoap(const std::string& serviceKey, const std::string& namespaceUri,
                      const std::string& prefix, const std::string& operation,
                      const std::string& innerXml, std::string& responseXml,
                      std::string* error, bool includeSecurity = true);
        std::string buildSoapEnvelope(const std::string& namespaceUri, const std::string& prefix,
                                      const std::string& operation, const std::string& innerXml,
                                      bool includeSecurity) const;
        std::string makeSecurityHeader() const;
        std::string buildAuthorization(const std::string& method, const std::string& path);
        std::string getServiceUrl(const std::string& serviceKey) const;
        std::string guessServiceUrl(const std::string& serviceName) const;
        void normalizeEndpoint(std::string& url) const;
        void applyPreserveAddress(std::string& url) const;
        std::string rewriteHost(const std::string& url, const std::string& host, int port,
                                bool useDeviceScheme) const;

        bool loadProfiles(std::string* error);
        bool loadProfilesMedia1(std::string* error);
        bool loadProfilesMedia2(std::string* error);
        bool tryDiscoverServices(const std::string& deviceServiceUrl, std::string* error);
        bool parseServicesResponse(const std::string& xml, bool& foundAny, std::string* error);
        bool parseCapabilitiesResponse(const std::string& xml, bool& foundAny, std::string* error);
        bool getDeviceInformation(std::string* error);

        std::string _inputAddress, _deviceUrl, _deviceScheme, _deviceHost, _username, _password;
        std::string _preferredProfile, _fixedStreamUri, _fixedSnapshotUri;
        int _devicePort, _timeoutSeconds;
        bool _useWSSecurity, _preserveAddress, _connected, _useMedia2;
        long long _timeShiftSeconds;
        mutable std::mutex _requestMutex;
        mutable std::mutex _stateMutex;
        DigestChallenge _digest;
        std::map<std::string, std::string> _services;
        OnvifDeviceInfo _deviceInfo;
        std::vector<OnvifProfileInfo> _profiles;
        int _activeProfile;
    };
}

#endif
