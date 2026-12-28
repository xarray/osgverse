#ifndef OSGVERSE_ROS_BAG_INPUT_H
#define OSGVERSE_ROS_BAG_INPUT_H

#include <osg/Referenced>
#include <osg/ref_ptr>
#include <osgDB/Options>
#include <string>
#include <vector>

namespace osgVerse
{
    struct ROSTopicInfo
    {
        std::string name;                 // topic name, usually beginning with '/'
        std::string type;                 // normalized type, e.g. sensor_msgs/msg/Image
        std::string rawType;              // type as stored in the bag
        std::string serializationFormat;  // "ros1" or "cdr"
        std::string messageDefinition;    // concatenated .msg text (ROS1 only)
        unsigned long long messageCount;
        unsigned long long startTimeNs;
        unsigned long long endTimeNs;

        ROSTopicInfo()
        : messageCount(0), startTimeNs(0), endTimeNs(0) {}
    };

    struct ROSMessageData
    {
        std::string topic;
        std::string type;
        std::string rawType;
        std::string serializationFormat;
        unsigned long long timestampNs;
        unsigned long long index;
        unsigned long long count;
        std::vector<unsigned char> data;

        ROSMessageData()
        : timestampNs(0), index(0), count(0) {}
    };

    /** Common interface for ROS1 rosbag (v2.0) and ROS2 sqlite3 (.db3) inputs. */
    class ROSBagInput : public osg::Referenced
    {
    public:
        virtual const char* formatName() const = 0;
        virtual bool isOpen() const = 0;
        virtual void close() = 0;

        /** Return all topics and their summary information. */
        virtual bool getTopics(std::vector<ROSTopicInfo>& topics) const = 0;

        /** Read one message by chronological index within the given topic. */
        virtual bool readMessage(const std::string& topic, unsigned long long index,
                                 ROSMessageData& message) const = 0;

    protected:
        virtual ~ROSBagInput() {}
    };

    /** Detect format by magic bytes (falling back to the file extension) and open it. */
    osg::ref_ptr<ROSBagInput> createROSInput(const std::string& fileName,
                                             const osgDB::Options* options);
}

#endif
