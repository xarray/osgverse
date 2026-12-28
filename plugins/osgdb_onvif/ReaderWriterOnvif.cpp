#include <osgDB/FileNameUtils>
#include <osgDB/FileUtils>
#include <osgDB/Registry>

#include <algorithm>
#include <cctype>

#include "OnvifDevice.h"

namespace
{
    std::string lowerTrimmed(const std::string& value)
    {
        size_t begin = 0, end = value.size();
        while (begin < end && std::isspace((unsigned char)value[begin])) ++begin;
        while (end > begin && std::isspace((unsigned char)value[end - 1])) --end;
        std::string result = value.substr(begin, end - begin);
        for (size_t i = 0; i < result.size(); ++i)
            result[i] = (char)std::tolower((unsigned char)result[i]);
        return result;
    }
}

/// Pseudo-loader for ONVIF IP cameras:
///   osgDB::readObjectFile("192.168.1.13.device_onvif",
///                         new osgDB::Options("Username=admin Password=admin"))
/// The filename stem is used as the device address when Address is not specified.
/// With "Output=Demuxer" the same file name returns a GpuResourceDemuxerMuxerContainer
/// with compressed H264/H265 packets for codec_nv/codec_va/codec_mt, e.g.:
///   video_example --file 192.168.1.13.device_onvif -O "Output=Demuxer Username=admin Password=xxx"
class ReaderWriterOnvif : public osgDB::ReaderWriter
{
public:
    ReaderWriterOnvif()
    {
        supportsExtension("device_onvif", "osgVerse ONVIF vision device pseudo-loader");
        supportsOption("Address", "ONVIF device host, host:port or full device_service URL (overrides filename stem)");
        supportsOption("Url", "Alias of Address");
        supportsOption("DeviceServiceUrl", "Alias of Address");
        supportsOption("Host", "Alias of Address");
        supportsOption("Port", "Port appended to Address when Address has no port");
        supportsOption("Username", "ONVIF user name");
        supportsOption("Password", "ONVIF password");
        supportsOption("Profile", "Media profile token, name or numeric index (default = first profile)");
        supportsOption("StreamMode", "Streaming mode: Auto / RTSP / Snapshot (default = Auto)");
        supportsOption("RtspTransport", "RTSP transport: tcp / udp (default = tcp)");
        supportsOption("Timeout", "HTTP/RTSP timeout in seconds (default = 10)");
        supportsOption("SnapshotInterval", "Seconds between snapshot polls in Snapshot mode (default = 1.0)");
        supportsOption("PreserveAddress", "Rewrite discovered service/stream hosts to Address host (default = false)");
        supportsOption("UseWSSecurity", "Add WS-Security UsernameToken digest header (default = true)");
        supportsOption("StreamUri", "Fixed RTSP/HTTP stream URL, skip Media.GetStreamUri");
        supportsOption("SnapshotUri", "Fixed JPEG snapshot URL, skip Media.GetSnapshotUri");
        supportsOption("Output", "Output type: Device (default = VisionInputDevice) or "
                       "Demuxer (compressed H264/H265 stream container for codec_nv/codec_va/codec_mt)");

        supportsOption("EncoderWidth", "Runtime: set video encoder width after connecting");
        supportsOption("EncoderHeight", "Runtime: set video encoder height after connecting");
        supportsOption("EncoderFrameRate", "Runtime: set video encoder frame rate limit");
        supportsOption("EncoderBitrate", "Runtime: set video encoder bitrate limit in kbps");
        supportsOption("Brightness", "Runtime: set imaging brightness");
        supportsOption("Contrast", "Runtime: set imaging contrast");
        supportsOption("ColorSaturation", "Runtime: set imaging color saturation (alias: Saturation)");
        supportsOption("Saturation", "Alias of ColorSaturation");
        supportsOption("Sharpness", "Runtime: set imaging sharpness");
        supportsOption("ExposureMode", "Runtime: set exposure mode (AUTO / MANUAL)");
        supportsOption("ExposureTime", "Runtime: set exposure time (microseconds)");
        supportsOption("Gain", "Runtime: set sensor gain (dB)");
        supportsOption("WhiteBalanceMode", "Runtime: set white balance mode (AUTO / MANUAL)");
        supportsOption("BacklightMode", "Runtime: set backlight compensation mode (ON / OFF)");
        supportsOption("BacklightLevel", "Runtime: set backlight compensation level");
        supportsOption("WideDynamicRangeMode", "Runtime: set wide dynamic range mode (ON / OFF)");
        supportsOption("WideDynamicLevel", "Runtime: set wide dynamic range level");
        supportsOption("IrCutFilter", "Runtime: set IR cut filter mode (ON / OFF / AUTO)");
        supportsOption("AutoFocusMode", "Runtime: set auto focus mode (AUTO / MANUAL)");
    }

    virtual const char* className() const
    { return "[osgVerse] ONVIF IP camera vision device reader"; }

    virtual ReadResult readObject(const std::string& file, const osgDB::Options* options) const
    {
        std::string extension = osgDB::getLowerCaseFileExtension(file);
        if (!acceptsExtension(extension)) return ReadResult::FILE_NOT_HANDLED;

        std::string stem = osgDB::getStrippedName(file);
        if (stem == "device_onvif" || stem == "onvif" || stem == file) stem.clear();

        std::string outputType = options ? lowerTrimmed(options->getPluginStringData("Output")) : "";
        bool demuxerOutput = (outputType == "demuxer" || outputType == "stream" || outputType == "encoded");

        osg::ref_ptr<osgVerse::OnvifDevice> device = new osgVerse::OnvifDevice;
        if (!stem.empty()) device->setAddressHint(stem);
        if (!device->connect(options)) return ReadResult::ERROR_IN_READING_FILE;
        if (demuxerOutput)
        {
            std::string error;
            osg::ref_ptr<osgVerse::GpuResourceDemuxerMuxerContainer> container =
                device->createVideoDemuxerContainer(&error);
            device->disconnect();
            if (!container.valid())
            {
                OSG_WARN << "[ReaderWriterOnvif] Failed to create compressed demuxer: "
                         << error << std::endl;
                return ReadResult::ERROR_IN_READING_FILE;
            }
            return container.release();
        }
        if (!device->configure(options)) return ReadResult::ERROR_IN_READING_FILE;
        return device.release();
    }
};

REGISTER_OSGPLUGIN(device_onvif, ReaderWriterOnvif)
