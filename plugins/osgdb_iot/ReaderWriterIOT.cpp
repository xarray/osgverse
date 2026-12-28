#include <osg/ValueObject>
#include <osgDB/FileNameUtils>
#include <osgDB/FileUtils>
#include <osgDB/Options>
#include <osgDB/ReadFile>
#include <osgDB/Registry>
#include <osgDB/ReaderWriter>

#include "readerwriter/IotPoint.h"
#include "ModbusDataSource.h"

// IoT point source plugin. Loading this plugin registers the Modbus drivers
// ("modbus-tcp" and "modbus-rtu") into osgVerse::IotPointDriverRegistry, and lets
// osgDB read .iot JSON point configurations:
//   {
//     "url": "modbus-tcp://127.0.0.1:502?unit=1",
//     "options": { "timeout": "1000" },
//     "points": [
//       { "id": "temperature", "address": "holding:0", "type": "float",
//         "byteOrder": "ABCD", "access": "readwrite" }
//     ]
//   }
// Usage:
//   osg::ref_ptr<osg::Object> obj = osgDB::readObjectFile("site.iot");
//   osgVerse::IotPointConfigObject* config =
//       dynamic_cast<osgVerse::IotPointConfigObject*>(obj.get());
//   osg::ref_ptr<osgVerse::IotPointDataSource> source =
//       osgVerse::IotPointDriverRegistry::instance()->createDataSource(
//           config->getConfig().url, config->getConfig().options, &error);

namespace
{
    class ReaderWriterIOT : public osgDB::ReaderWriter
    {
    public:
        ReaderWriterIOT()
        {
            supportsExtension("verse_iot", "osgVerse pseudo-loader for IoT point sources");
            supportsExtension("iot", "IoT point source configuration (JSON)");
            ModbusDataSource::registerDrivers();
        }

        virtual const char* className() const
        { return "[osgVerse] IoT point source plugin (Modbus TCP/RTU)"; }

        virtual ReadResult readObject(const std::string& file, const Options* options) const
        {
            std::string ext = osgDB::getLowerCaseFileExtension(file);
            if (!acceptsExtension(ext)) return ReadResult::FILE_NOT_HANDLED;

            std::string fileName = (ext == "verse_iot") ? osgDB::getNameLessExtension(file) : file;
            std::string realFile = osgDB::findDataFile(fileName, options);
            if (realFile.empty()) realFile = fileName;

            osgVerse::IotPointConfig config; std::string error;
            if (!osgVerse::loadIotPointConfig(realFile, config, &error))
            {
                OSG_WARN << "[ReaderWriterIOT] " << error << std::endl;
                return ReadResult::FILE_NOT_FOUND;
            }
            return ReadResult(new osgVerse::IotPointConfigObject(config));
        }
    };
}

REGISTER_OSGPLUGIN(verse_iot, ReaderWriterIOT)
