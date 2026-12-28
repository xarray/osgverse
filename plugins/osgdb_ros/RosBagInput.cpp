#include <osg/Notify>
#include <osgDB/FileNameUtils>
#include "RosBagInput.h"

#include <ktx/basisu/zstd/zstd.h>
#include <sqlite3.h>
#ifdef VERSE_ROS_USE_BZ2
#   include <bzlib.h>
#endif

#include <algorithm>
#include <cstring>
#include <fstream>
#include <map>
#include <mutex>
#include <sstream>
#include <stdint.h>

namespace osgVerse
{
    namespace
    {
        typedef std::map<std::string, std::string> FieldMap;

        uint16_t readU16LE(const unsigned char* p)
        {
            return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
        }

        uint32_t readU32LE(const unsigned char* p)
        {
            return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16)
                | ((uint32_t)p[3] << 24);
        }

        int32_t readI32LE(const unsigned char* p)
        {
            return (int32_t)readU32LE(p);
        }

        uint64_t readU64LE(const unsigned char* p)
        {
            return (uint64_t)readU32LE(p) | ((uint64_t)readU32LE(p + 4) << 32);
        }

        uint32_t readU32BE(const unsigned char* p)
        {
            return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8)
                | (uint32_t)p[3];
        }

        std::string normalizeTypeName(const std::string& raw)
        {
            if (raw.empty()) return "unknown";
            if (raw.find("/msg/") != std::string::npos) return raw;
            size_t slash = raw.find('/');
            if (slash != std::string::npos && raw.find('/', slash + 1) == std::string::npos)
                return raw.substr(0, slash + 1) + "msg/" + raw.substr(slash + 1);
            return raw;
        }

        std::string topicKey(const std::string& name)
        {
            std::string key = name;
            if (key.empty() || key[0] != '/') key.insert(key.begin(), '/');
            return key;
        }

        bool extractFields(const unsigned char* data, size_t size, FieldMap& fields)
        {
            fields.clear();
            size_t off = 0;
            while (off < size)
            {
                if (size - off < 4) return false;
                uint32_t fieldLen = readU32LE(data + off);
                if (fieldLen == 0 || (size_t)fieldLen > size - off - 4) return false;
                const unsigned char* field = data + off + 4;
                size_t eq = 0;
                while (eq < fieldLen && field[eq] != '=') ++eq;
                if (eq == fieldLen) return false;
                fields[std::string((const char*)field, eq)] =
                    std::string((const char*)field + eq + 1, (size_t)fieldLen - eq - 1);
                off += 4 + (size_t)fieldLen;
            }
            return off == size;
        }

        bool fieldOp(const FieldMap& fields, uint32_t& opcode)
        {
            FieldMap::const_iterator itr = fields.find("op");
            if (itr == fields.end() || itr->second.empty()) return false;
            opcode = (unsigned char)itr->second[0];
            return true;
        }

        bool fieldU32(const FieldMap& fields, const std::string& name, uint32_t& value)
        {
            FieldMap::const_iterator itr = fields.find(name);
            if (itr == fields.end() || itr->second.size() < 4) return false;
            value = readU32LE((const unsigned char*)itr->second.data());
            return true;
        }

        bool fieldU64(const FieldMap& fields, const std::string& name, uint64_t& value)
        {
            FieldMap::const_iterator itr = fields.find(name);
            if (itr == fields.end() || itr->second.size() < 8) return false;
            value = readU64LE((const unsigned char*)itr->second.data());
            return true;
        }

        std::string fieldString(const FieldMap& fields, const std::string& name)
        {
            FieldMap::const_iterator itr = fields.find(name);
            if (itr == fields.end()) return std::string();
            return itr->second;
        }

        uint64_t fieldTime(const FieldMap& fields, const std::string& name)
        {
            FieldMap::const_iterator itr = fields.find(name);
            if (itr == fields.end() || itr->second.size() < 8) return 0;
            const unsigned char* p = (const unsigned char*)itr->second.data();
            return (uint64_t)readU32LE(p) * 1000000000ULL + readU32LE(p + 4);
        }

        struct ParsedRecord
        {
            uint32_t opcode;
            FieldMap fields;
            const unsigned char* data;
            size_t dataLen;
            size_t offset;
            size_t dataOffset;
            size_t nextOffset;

            ParsedRecord()
            : opcode(0), data(NULL), dataLen(0), offset(0), dataOffset(0), nextOffset(0) {}
        };

        bool parseRecord(const std::vector<unsigned char>& buffer, size_t pos,
                         ParsedRecord& record)
        {
            record.opcode = 0; record.data = NULL; record.dataLen = 0;
            record.offset = pos; record.dataOffset = 0; record.nextOffset = pos;
            if (pos > buffer.size() || buffer.size() - pos < 8) return false;
            int32_t headerLen = readI32LE(&buffer[pos]);
            if (headerLen < 0 || (size_t)headerLen > buffer.size() - pos - 8) return false;
            if (!extractFields(&buffer[pos + 4], (size_t)headerLen, record.fields)) return false;
            if (!fieldOp(record.fields, record.opcode)) return false;
            size_t dataLenPos = pos + 4 + (size_t)headerLen;
            uint32_t dataLen = readU32LE(&buffer[dataLenPos]);
            size_t dataOffset = dataLenPos + 4;
            if ((size_t)dataLen > buffer.size() - dataOffset) return false;
            record.data = dataOffset < buffer.size() ? (&buffer[0] + dataOffset) : NULL;
            record.dataLen = dataLen; record.dataOffset = dataOffset;
            record.nextOffset = dataOffset + dataLen;
            return true;
        }

        bool decompressLZ4Block(const unsigned char* src, size_t srcSize,
                                std::vector<unsigned char>& dst, size_t maxOutput)
        {
            size_t ip = 0;
            while (ip < srcSize)
            {
                unsigned char token = src[ip++];
                size_t literalLen = (size_t)(token >> 4);
                if (literalLen == 15)
                {
                    unsigned char b = 0;
                    do
                    {
                        if (ip >= srcSize) return false;
                        b = src[ip++];
                        literalLen += b;
                    } while (b == 255);
                }
                if (literalLen > srcSize - ip) return false;
                if (literalLen > 0)
                {
                    if (literalLen > maxOutput - dst.size()) return false;
                    dst.insert(dst.end(), src + ip, src + ip + literalLen);
                    ip += literalLen;
                }
                if (ip >= srcSize) break;
                if (srcSize - ip < 2) return false;
                size_t offset = (size_t)src[ip] | ((size_t)src[ip + 1] << 8);
                ip += 2;
                if (offset == 0 || offset > dst.size()) return false;
                size_t matchLen = (size_t)(token & 0x0F);
                if (matchLen == 15)
                {
                    unsigned char b = 0;
                    do
                    {
                        if (ip >= srcSize) return false;
                        b = src[ip++];
                        matchLen += b;
                    } while (b == 255);
                }
                matchLen += 4;
                if (matchLen > maxOutput - dst.size()) return false;
                size_t pos = dst.size() - offset;
                for (size_t i = 0; i < matchLen; ++i)
                {
                    unsigned char v = dst[pos + i];
                    dst.push_back(v);
                }
            }
            return true;
        }

        bool decompressLZ4Frame(const std::vector<unsigned char>& in, uint32_t expectedSize,
                                std::vector<unsigned char>& out)
        {
            out.clear();
            if (in.size() < 4) return false;
            size_t maxOutput = expectedSize ? (size_t)expectedSize : ((size_t)1 << 34);
            if (!(in[0] == 0x04 && in[1] == 0x22 && in[2] == 0x4D && in[3] == 0x18))
            {
                // Some producers emit raw LZ4 blocks; use the declared size as a hint
                return decompressLZ4Block(&in[0], in.size(), out, maxOutput);
            }

            size_t pos = 4;
            if (in.size() - pos < 2) return false;
            unsigned char flg = in[pos++], bd = in[pos++];
            if (((flg >> 6) & 0x03) != 1) return false;  // unsupported frame version
            bool blockChecksum = (flg & 0x10) != 0;
            bool contentSize = (flg & 0x08) != 0;
            bool contentChecksum = (flg & 0x04) != 0;
            bool dictId = (flg & 0x01) != 0;
            if (contentSize) pos += 8;
            if (dictId) pos += 4;
            pos += 1;  // header checksum
            if (pos > in.size()) return false;
            unsigned char blockId = (unsigned char)((bd >> 4) & 0x07);
            if (blockId < 4 || blockId > 7) return false;

            while (true)
            {
                if (in.size() - pos < 4) return false;
                uint32_t blockField = readU32LE(&in[pos]); pos += 4;
                if (blockField == 0) break;
                bool uncompressed = (blockField & 0x80000000u) != 0;
                size_t blockSize = (size_t)(blockField & 0x7FFFFFFFu);
                if (blockSize > in.size() - pos || (!uncompressed && blockSize == 0))
                    return false;
                if (uncompressed)
                {
                    if (blockSize > maxOutput - out.size()) return false;
                    out.insert(out.end(), in.begin() + pos, in.begin() + pos + blockSize);
                }
                else if (!decompressLZ4Block(&in[pos], blockSize, out, maxOutput))
                    return false;
                pos += blockSize;
                if (blockChecksum)
                {
                    if (in.size() - pos < 4) return false;
                    pos += 4;
                }
            }
            if (contentChecksum)
            {
                if (in.size() - pos < 4) return false;
                pos += 4;
            }
            return true;
        }

        bool decompressZstd(const unsigned char* src, size_t srcSize,
                            std::vector<unsigned char>& out)
        {
            out.clear();
            if (!src || srcSize < 4) return false;
            unsigned long long frameSize = ZSTD_getFrameContentSize(src, srcSize);
            if (frameSize == ZSTD_CONTENTSIZE_ERROR) return false;
            if (frameSize != ZSTD_CONTENTSIZE_UNKNOWN)
            {
                if (frameSize > ((unsigned long long)1 << 34)) return false;
                out.resize((size_t)frameSize);
                size_t result = ZSTD_decompress(out.empty() ? NULL : &out[0], out.size(),
                                                src, srcSize);
                if (ZSTD_isError(result)) { out.clear(); return false; }
                out.resize(result);
                return true;
            }

            ZSTD_DStream* stream = ZSTD_createDStream();
            if (!stream) return false;
            if (ZSTD_isError(ZSTD_initDStream(stream)))
            {
                ZSTD_freeDStream(stream); return false;
            }
            ZSTD_inBuffer input; input.src = src; input.size = srcSize; input.pos = 0;
            std::vector<unsigned char> chunk(65536);
            size_t lastRet = 1;
            while (input.pos < input.size)
            {
                ZSTD_outBuffer output; output.dst = &chunk[0]; output.size = chunk.size();
                output.pos = 0;
                lastRet = ZSTD_decompressStream(stream, &output, &input);
                if (ZSTD_isError(lastRet))
                {
                    ZSTD_freeDStream(stream); out.clear(); return false;
                }
                out.insert(out.end(), chunk.begin(), chunk.begin() + output.pos);
                if (out.size() > ((size_t)1 << 34))
                {
                    ZSTD_freeDStream(stream); out.clear(); return false;
                }
            }
            ZSTD_freeDStream(stream);
            return lastRet == 0 || lastRet == 1;
        }

        bool decompressBz2(const std::vector<unsigned char>& in, uint32_t expectedSize,
                           std::vector<unsigned char>& out)
        {
            out.clear();
#ifdef VERSE_ROS_USE_BZ2
            if (in.empty()) return false;
            if (expectedSize == 0) return false;
            out.resize(expectedSize);
            unsigned int destLen = expectedSize;
            int result = BZ2_bzBuffToBuffDecompress(
                (char*)&out[0], &destLen, (char*)&in[0], (unsigned int)in.size(), 0, 0);
            if (result != BZ_OK) { out.clear(); return false; }
            out.resize(destLen);
            return true;
#else
            osg::notify(osg::WARN)
                << "[osgdb_verse_ros] bz2 bag chunks are not supported in this build" << std::endl;
            (void)in; (void)expectedSize;
            return false;
#endif
        }

        bool decompressChunk(const std::string& compression,
                             const std::vector<unsigned char>& input,
                             uint32_t declaredSize, std::vector<unsigned char>& output)
        {
            std::string comp = osgDB::convertToLowerCase(compression);
            if (comp.empty() || comp == "none")
            {
                output = input; return true;
            }
            if (comp == "lz4") return decompressLZ4Frame(input, declaredSize, output);
            if (comp == "bz2" || comp == "bzip2")
                return decompressBz2(input, declaredSize, output);
            if (comp == "zstd")
                return decompressZstd(input.empty() ? NULL : &input[0], input.size(), output);
            osg::notify(osg::WARN) << "[osgdb_verse_ros] Unsupported ROS1 chunk compression: "
                                   << compression << std::endl;
            return false;
        }
    }

    ///////////////////////////////////////////////////////////////////////////
    // ROS1 bag (v2.0) reader
    ///////////////////////////////////////////////////////////////////////////

    class RosbagInput : public ROSBagInput
    {
    public:
        RosbagInput() : _fileSize(0) {}
        virtual ~RosbagInput() { close(); }

        virtual const char* formatName() const { return "bag"; }
        virtual bool isOpen() const { return _stream.is_open(); }

        virtual void close()
        {
            if (_stream.is_open()) _stream.close();
            _fileName.clear(); _fileSize = 0;
            _connections.clear(); _chunkInfos.clear();
            _topicRecords.clear(); _topicLookup.clear(); _connToTopic.clear();
        }

        virtual bool open(const std::string& fileName, const osgDB::Options* options)
        {
            close();
            (void)options;
            _fileName = fileName;
            _stream.open(fileName.c_str(), std::ios::in | std::ios::binary);
            if (!_stream.is_open()) return false;
            _stream.seekg(0, std::ios::end);
            std::streamoff endPos = _stream.tellg();
            if (endPos < 0) { close(); return false; }
            _fileSize = (uint64_t)endPos;

            if (_fileSize < 13) { close(); return false; }
            std::vector<unsigned char> magic;
            if (!readAt(0, 13, magic) || memcmp(&magic[0], "#ROSBAG V2.0\n", 13) != 0)
            {
                osg::notify(osg::WARN) << "[osgdb_verse_ros] Unsupported bag header in \""
                                       << fileName << "\" (ROS1 v2.0 expected)" << std::endl;
                close(); return false;
            }

            FieldMap headerFields; uint32_t dataLen = 0, opcode = 0;
            uint64_t dataOffset = 0, nextOffset = 0;
            if (!readRecordHeader(13, headerFields, dataLen, dataOffset, nextOffset) ||
                !fieldOp(headerFields, opcode) || opcode != 3)
            {
                close(); return false;
            }
            uint64_t indexPos = 0; uint32_t connCount = 0, chunkCount = 0;
            if (!fieldU64(headerFields, "index_pos", indexPos) ||
                !fieldU32(headerFields, "conn_count", connCount) ||
                !fieldU32(headerFields, "chunk_count", chunkCount))
            {
                close(); return false;
            }
            if (indexPos >= _fileSize || _fileSize - indexPos > (uint64_t)512 * 1024 * 1024)
            {
                close(); return false;
            }

            std::vector<unsigned char> indexBuffer;
            if (!readAt(indexPos, (size_t)(_fileSize - indexPos), indexBuffer))
            {
                close(); return false;
            }
            size_t pos = 0;
            for (uint32_t i = 0; i < connCount; ++i)
            {
                ParsedRecord record;
                if (!parseRecord(indexBuffer, pos, record) || record.opcode != 7)
                {
                    close(); return false;
                }
                ROS1Connection conn;
                if (!fieldU32(record.fields, "conn", conn.conn))
                {
                    close(); return false;
                }
                conn.topic = fieldString(record.fields, "topic");
                FieldMap dataFields;
                if (!extractFields(record.data, record.dataLen, dataFields))
                {
                    close(); return false;
                }
                conn.type = fieldString(dataFields, "type");
                conn.md5sum = fieldString(dataFields, "md5sum");
                conn.messageDefinition = fieldString(dataFields, "message_definition");
                _connections.push_back(conn);
                pos = record.nextOffset;
            }
            for (uint32_t i = 0; i < chunkCount; ++i)
            {
                ParsedRecord record;
                if (!parseRecord(indexBuffer, pos, record) || record.opcode != 6)
                {
                    close(); return false;
                }
                ROS1ChunkInfo info;
                if (!fieldU64(record.fields, "chunk_pos", info.pos))
                {
                    close(); return false;
                }
                info.startNs = fieldTime(record.fields, "start_time");
                info.endNs = fieldTime(record.fields, "end_time");
                uint32_t pairCount = (uint32_t)(record.dataLen / 8);
                fieldU32(record.fields, "count", pairCount);
                if (pairCount > record.dataLen / 8) pairCount = (uint32_t)(record.dataLen / 8);
                if (info.pos >= _fileSize) { close(); return false; }
                for (uint32_t j = 0; j < pairCount; ++j)
                {
                    const unsigned char* pair = record.data + (size_t)j * 8;
                    info.connections.push_back(std::make_pair(readU32LE(pair),
                                                             readU32LE(pair + 4)));
                }
                _chunkInfos.push_back(info);
                pos = record.nextOffset;
            }

            // Aggregate connections into topics and sum per-chunk message counts
            for (size_t i = 0; i < _connections.size(); ++i)
            {
                const ROS1Connection& conn = _connections[i];
                std::string key = topicKey(conn.topic);
                std::map<std::string, size_t>::iterator itr = _topicLookup.find(key);
                size_t topicIndex = 0;
                if (itr == _topicLookup.end())
                {
                    TopicRecord topic;
                    topic.info.name = conn.topic;
                    topic.info.rawType = conn.type;
                    topic.info.type = normalizeTypeName(conn.type);
                    topic.info.serializationFormat = "ros1";
                    topic.info.messageDefinition = conn.messageDefinition;
                    topicIndex = _topicRecords.size();
                    _topicRecords.push_back(topic);
                    _topicLookup[key] = topicIndex;
                }
                else
                    topicIndex = itr->second;
                _topicRecords[topicIndex].connectionIds.push_back(conn.conn);
                _connToTopic[conn.conn] = topicIndex;
            }
            for (size_t i = 0; i < _chunkInfos.size(); ++i)
            {
                const ROS1ChunkInfo& chunk = _chunkInfos[i];
                for (size_t j = 0; j < chunk.connections.size(); ++j)
                {
                    uint32_t conn = chunk.connections[j].first;
                    uint32_t count = chunk.connections[j].second;
                    std::map<uint32_t, size_t>::iterator itr = _connToTopic.find(conn);
                    if (itr == _connToTopic.end() || count == 0) continue;
                    ROSTopicInfo& info = _topicRecords[itr->second].info;
                    unsigned long long chunkStart = (unsigned long long)chunk.startNs;
                    unsigned long long chunkEnd = (unsigned long long)chunk.endNs;
                    if (info.messageCount == 0)
                        info.startTimeNs = chunkStart;
                    else
                        info.startTimeNs = std::min(info.startTimeNs, chunkStart);
                    info.endTimeNs = std::max(info.endTimeNs, chunkEnd);
                    info.messageCount += count;
                }
            }

            // Keep archive listing deterministic and rebuild index maps after sorting
            std::sort(_topicRecords.begin(), _topicRecords.end(), topicLess);
            _topicLookup.clear(); _connToTopic.clear();
            for (size_t i = 0; i < _topicRecords.size(); ++i)
            {
                _topicLookup[topicKey(_topicRecords[i].info.name)] = i;
                for (size_t j = 0; j < _topicRecords[i].connectionIds.size(); ++j)
                    _connToTopic[_topicRecords[i].connectionIds[j]] = i;
            }
            return true;
        }

        virtual bool getTopics(std::vector<ROSTopicInfo>& topics) const
        {
            topics.clear();
            for (size_t i = 0; i < _topicRecords.size(); ++i)
                topics.push_back(_topicRecords[i].info);
            return !_topicRecords.empty() || isOpen();
        }

        virtual bool readMessage(const std::string& topic, unsigned long long index,
                                 ROSMessageData& message) const
        {
            std::lock_guard<std::mutex> lock(_mutex);
            std::map<std::string, size_t>::const_iterator itr = _topicLookup.find(topicKey(topic));
            if (itr == _topicLookup.end()) return false;
            size_t topicIndex = itr->second;
            const TopicRecord& topicRecord = _topicRecords[topicIndex];
            if (index >= topicRecord.info.messageCount) return false;

            unsigned long long remaining = index;
            for (size_t ci = 0; ci < _chunkInfos.size(); ++ci)
            {
                const ROS1ChunkInfo& chunkInfo = _chunkInfos[ci];
                unsigned long long chunkCount = 0;
                for (size_t j = 0; j < chunkInfo.connections.size(); ++j)
                {
                    std::map<uint32_t, size_t>::const_iterator connItr =
                        _connToTopic.find(chunkInfo.connections[j].first);
                    if (connItr != _connToTopic.end() && connItr->second == topicIndex)
                        chunkCount += chunkInfo.connections[j].second;
                }
                if (remaining >= chunkCount) { remaining -= chunkCount; continue; }

                std::vector<unsigned char> chunkData;
                if (!readChunk(chunkInfo, chunkData)) return false;
                size_t pos = 0;
                while (pos < chunkData.size())
                {
                    ParsedRecord record;
                    if (!parseRecord(chunkData, pos, record)) return false;
                    if (record.opcode == 2)
                    {
                        uint32_t conn = 0;
                        if (fieldU32(record.fields, "conn", conn))
                        {
                            std::map<uint32_t, size_t>::const_iterator connItr =
                                _connToTopic.find(conn);
                            if (connItr != _connToTopic.end() && connItr->second == topicIndex)
                            {
                                if (remaining == 0)
                                {
                                    message.topic = topicRecord.info.name;
                                    message.type = topicRecord.info.type;
                                    message.rawType = topicRecord.info.rawType;
                                    message.serializationFormat = "ros1";
                                    message.timestampNs = fieldTime(record.fields, "time");
                                    message.index = index;
                                    message.count = topicRecord.info.messageCount;
                                    message.data.assign(record.data,
                                                        record.data + record.dataLen);
                                    return true;
                                }
                                --remaining;
                            }
                        }
                    }
                    pos = record.nextOffset;
                }
                return false;  // chunk index and actual contents disagree
            }
            return false;
        }

    private:
        struct ROS1Connection
        {
            uint32_t conn; std::string topic, type, md5sum, messageDefinition;
            ROS1Connection() : conn(0) {}
        };

        struct ROS1ChunkInfo
        {
            uint64_t pos, startNs, endNs;
            std::vector<std::pair<uint32_t, uint32_t> > connections;
            ROS1ChunkInfo() : pos(0), startNs(0), endNs(0) {}
        };

        struct TopicRecord
        {
            ROSTopicInfo info;
            std::vector<uint32_t> connectionIds;
        };

        static bool topicLess(const TopicRecord& a, const TopicRecord& b)
        {
            return a.info.name < b.info.name;
        }

        bool readAt(uint64_t offset, size_t size, std::vector<unsigned char>& out) const
        {
            out.clear();
            if (offset > _fileSize || (uint64_t)size > _fileSize - offset) return false;
            if (size == 0) return true;
            _stream.clear();
            _stream.seekg((std::streamoff)offset, std::ios::beg);
            if (!_stream) return false;
            out.resize(size);
            _stream.read((char*)&out[0], (std::streamsize)size);
            if ((size_t)_stream.gcount() != size) { out.clear(); return false; }
            return true;
        }

        bool readRecordHeader(uint64_t offset, FieldMap& fields, uint32_t& dataLen,
                              uint64_t& dataOffset, uint64_t& nextOffset) const
        {
            if (offset > _fileSize || _fileSize - offset < 8) return false;
            std::vector<unsigned char> head;
            if (!readAt(offset, 4, head)) return false;
            int32_t headerLen = readI32LE(&head[0]);
            if (headerLen < 0 || (uint64_t)headerLen > _fileSize - offset - 8) return false;
            std::vector<unsigned char> header;
            if (headerLen > 0 && !readAt(offset + 4, (size_t)headerLen, header)) return false;
            if (!extractFields(header.empty() ? NULL : &header[0], header.size(), fields))
                return false;
            if (!readAt(offset + 4 + (uint64_t)headerLen, 4, head)) return false;
            dataLen = readU32LE(&head[0]);
            dataOffset = offset + 4 + (uint64_t)headerLen + 4;
            if ((uint64_t)dataLen > _fileSize - dataOffset) return false;
            nextOffset = dataOffset + dataLen;
            return true;
        }

        bool readChunk(const ROS1ChunkInfo& info, std::vector<unsigned char>& out) const
        {
            FieldMap fields; uint32_t dataLen = 0, opcode = 0;
            uint64_t dataOffset = 0, nextOffset = 0;
            if (!readRecordHeader(info.pos, fields, dataLen, dataOffset, nextOffset) ||
                !fieldOp(fields, opcode) || opcode != 5)
                return false;
            std::string compression = fieldString(fields, "compression");
            uint32_t declaredSize = 0;
            fieldU32(fields, "size", declaredSize);
            std::vector<unsigned char> raw;
            if (!readAt(dataOffset, dataLen, raw)) return false;
            return decompressChunk(compression, raw, declaredSize, out);
        }

        std::string _fileName;
        mutable std::ifstream _stream;
        mutable std::mutex _mutex;
        uint64_t _fileSize;
        std::vector<ROS1Connection> _connections;
        std::vector<ROS1ChunkInfo> _chunkInfos;
        std::vector<TopicRecord> _topicRecords;
        std::map<std::string, size_t> _topicLookup;
        std::map<uint32_t, size_t> _connToTopic;
    };

    ///////////////////////////////////////////////////////////////////////////
    // ROS2 sqlite3 (.db3) reader
    ///////////////////////////////////////////////////////////////////////////

    class Db3Input : public ROSBagInput
    {
    public:
        Db3Input() : _db(NULL) {}
        virtual ~Db3Input() { close(); }

        virtual const char* formatName() const { return "db3"; }
        virtual bool isOpen() const { return _db != NULL; }

        virtual void close()
        {
            if (_db) { sqlite3_close(_db); _db = NULL; }
            _fileName.clear(); _topics.clear(); _topicLookup.clear();
        }

        virtual bool open(const std::string& fileName, const osgDB::Options* options)
        {
            close();
            (void)options;
            _fileName = fileName;
            if (sqlite3_open_v2(fileName.c_str(), &_db, SQLITE_OPEN_READONLY, NULL) != SQLITE_OK)
            {
                close(); return false;
            }

            sqlite3_stmt* stmt = NULL;
            bool hasFormat = true;
            const char* sql =
                "SELECT id, name, type, serialization_format FROM topics ORDER BY id";
            if (sqlite3_prepare_v2(_db, sql, -1, &stmt, NULL) != SQLITE_OK)
            {
                hasFormat = false;
                sql = "SELECT id, name, type FROM topics ORDER BY id";
                if (sqlite3_prepare_v2(_db, sql, -1, &stmt, NULL) != SQLITE_OK)
                {
                    close(); return false;
                }
            }
            while (sqlite3_step(stmt) == SQLITE_ROW)
            {
                ROSTopicInfo info;
                const unsigned char* name = sqlite3_column_text(stmt, 1);
                const unsigned char* type = sqlite3_column_text(stmt, 2);
                info.name = name ? (const char*)name : "";
                info.rawType = type ? (const char*)type : "";
                info.type = normalizeTypeName(info.rawType);
                info.serializationFormat = "cdr";
                if (hasFormat)
                {
                    const unsigned char* fmt = sqlite3_column_text(stmt, 3);
                    if (fmt && fmt[0]) info.serializationFormat = (const char*)fmt;
                }
                _topics.push_back(info);
            }
            sqlite3_finalize(stmt);

            // Fill per-topic message counts and time ranges
            std::map<std::string, size_t> byName;
            for (size_t i = 0; i < _topics.size(); ++i) byName[_topics[i].name] = i;
            sql = "SELECT t.name, COUNT(m.id), MIN(m.timestamp), MAX(m.timestamp) "
                  "FROM topics t LEFT JOIN messages m ON m.topic_id = t.id GROUP BY t.name";
            if (sqlite3_prepare_v2(_db, sql, -1, &stmt, NULL) != SQLITE_OK)
            {
                close(); return false;
            }
            while (sqlite3_step(stmt) == SQLITE_ROW)
            {
                const unsigned char* name = sqlite3_column_text(stmt, 0);
                if (!name) continue;
                std::map<std::string, size_t>::iterator itr =
                    byName.find((const char*)name);
                if (itr == byName.end()) continue;
                ROSTopicInfo& info = _topics[itr->second];
                info.messageCount = (unsigned long long)sqlite3_column_int64(stmt, 1);
                if (sqlite3_column_type(stmt, 2) != SQLITE_NULL)
                    info.startTimeNs = (unsigned long long)sqlite3_column_int64(stmt, 2);
                if (sqlite3_column_type(stmt, 3) != SQLITE_NULL)
                    info.endTimeNs = (unsigned long long)sqlite3_column_int64(stmt, 3);
            }
            sqlite3_finalize(stmt);

            std::sort(_topics.begin(), _topics.end(), topicLess);
            for (size_t i = 0; i < _topics.size(); ++i)
                _topicLookup[topicKey(_topics[i].name)] = i;
            return true;
        }

        virtual bool getTopics(std::vector<ROSTopicInfo>& topics) const
        {
            topics = _topics; return isOpen();
        }

        virtual bool readMessage(const std::string& topic, unsigned long long index,
                                 ROSMessageData& message) const
        {
            std::lock_guard<std::mutex> lock(_mutex);
            if (!_db) return false;
            std::map<std::string, size_t>::const_iterator itr = _topicLookup.find(topicKey(topic));
            if (itr == _topicLookup.end()) return false;
            const ROSTopicInfo& info = _topics[itr->second];
            if (index >= info.messageCount) return false;

            const char* sql = "SELECT m.timestamp, m.data FROM messages m "
                              "JOIN topics t ON m.topic_id = t.id "
                              "WHERE t.name = ? ORDER BY m.timestamp ASC LIMIT 1 OFFSET ?";
            sqlite3_stmt* stmt = NULL;
            if (sqlite3_prepare_v2(_db, sql, -1, &stmt, NULL) != SQLITE_OK) return false;
            sqlite3_bind_text(stmt, 1, info.name.c_str(), -1, SQLITE_TRANSIENT);
            sqlite3_bind_int64(stmt, 2, (sqlite3_int64)index);
            bool ok = false;
            if (sqlite3_step(stmt) == SQLITE_ROW)
            {
                message.topic = info.name;
                message.type = info.type;
                message.rawType = info.rawType;
                message.serializationFormat = info.serializationFormat;
                message.timestampNs =
                    (unsigned long long)sqlite3_column_int64(stmt, 0);
                message.index = index;
                message.count = info.messageCount;

                const unsigned char* blob =
                    (const unsigned char*)sqlite3_column_blob(stmt, 1);
                int blobSize = sqlite3_column_bytes(stmt, 1);
                if (blob && blobSize > 0)
                {
                    if (blobSize >= 4 && blob[0] == 0x28 && blob[1] == 0xB5 &&
                        blob[2] == 0x2F && blob[3] == 0xFD)
                    {
                        std::vector<unsigned char> decoded;
                        if (decompressZstd(blob, (size_t)blobSize, decoded))
                            message.data.swap(decoded);
                        else
                            message.data.assign(blob, blob + blobSize);
                    }
                    else
                        message.data.assign(blob, blob + blobSize);
                }
                ok = true;
            }
            sqlite3_finalize(stmt);
            return ok;
        }

    private:
        static bool topicLess(const ROSTopicInfo& a, const ROSTopicInfo& b)
        {
            return a.name < b.name;
        }

        sqlite3* _db;
        std::string _fileName;
        mutable std::mutex _mutex;
        std::vector<ROSTopicInfo> _topics;
        std::map<std::string, size_t> _topicLookup;
    };

    ///////////////////////////////////////////////////////////////////////////
    // MCAP (.mcap) reader
    ///////////////////////////////////////////////////////////////////////////

    class McapInput : public ROSBagInput
    {
    public:
        McapInput() : _fileSize(0), _hasStats(false), _statsStart(0), _statsEnd(0) {}
        virtual ~McapInput() { close(); }

        virtual const char* formatName() const { return "mcap"; }
        virtual bool isOpen() const { return _stream.is_open(); }

        virtual void close()
        {
            if (_stream.is_open()) _stream.close();
            _fileName.clear(); _fileSize = 0;
            _sources.clear(); _schemas.clear(); _channels.clear();
            _channelCounts.clear(); _hasStats = false; _statsStart = _statsEnd = 0;
            _topicRecords.clear(); _topicLookup.clear(); _channelTopic.clear();
        }

        virtual bool open(const std::string& fileName, const osgDB::Options* options)
        {
            close();
            (void)options;
            _fileName = fileName;
            _stream.open(fileName.c_str(), std::ios::in | std::ios::binary);
            if (!_stream.is_open()) return false;
            _stream.seekg(0, std::ios::end);
            std::streamoff endPos = _stream.tellg();
            if (endPos < 0) { close(); return false; }
            _fileSize = (uint64_t)endPos;
            const unsigned char magic[8] = {0x89, 'M', 'C', 'A', 'P', '0', 0x0D, 0x0A};
            if (_fileSize < 16) { close(); return false; }
            std::vector<unsigned char> head;
            if (!readAt(0, 8, head) || memcmp(&head[0], magic, 8) != 0) { close(); return false; }
            std::vector<unsigned char> tail;
            if (!readAt(_fileSize - 8, 8, tail) || memcmp(&tail[0], magic, 8) != 0)
            { close(); return false; }

            uint64_t pos = 8, end = _fileSize - 8;
            while (pos + 9 <= end)
            {
                std::vector<unsigned char> header;
                if (!readAt(pos, 9, header)) break;
                uint32_t opcode = header[0];
                uint64_t bodyLen = readU64LE(&header[1]);
                uint64_t bodyOffset = pos + 9;
                if (bodyLen > end - bodyOffset) { close(); return false; }
                if (opcode == 3 || opcode == 4 || opcode == 11)
                {
                    if (bodyLen > (uint64_t)64 * 1024 * 1024) { close(); return false; }
                    std::vector<unsigned char> body;
                    if (!readAt(bodyOffset, (size_t)bodyLen, body)) { close(); return false; }
                    if (opcode == 3 && !parseSchema(body)) { close(); return false; }
                    else if (opcode == 4 && !parseChannel(body)) { close(); return false; }
                    else if (opcode == 11) parseStatistics(body);
                }
                else if (opcode == 5)
                {
                    if (!parseMessageSource(bodyOffset, bodyLen)) { close(); return false; }
                }
                else if (opcode == 6)
                {
                    if (!parseChunkSource(bodyOffset, bodyLen)) { close(); return false; }
                }
                pos = bodyOffset + bodyLen;
            }
            return buildTopics();
        }

        virtual bool getTopics(std::vector<ROSTopicInfo>& topics) const
        {
            topics.clear();
            for (size_t i = 0; i < _topicRecords.size(); ++i)
                topics.push_back(_topicRecords[i].info);
            return isOpen();
        }

        virtual bool readMessage(const std::string& topic, unsigned long long index,
                                 ROSMessageData& message) const
        {
            std::lock_guard<std::mutex> lock(_mutex);
            std::map<std::string, size_t>::const_iterator itr = _topicLookup.find(topicKey(topic));
            if (itr == _topicLookup.end()) return false;
            size_t topicIndex = itr->second;
            const TopicRecord& topicRecord = _topicRecords[topicIndex];
            if (_hasStats && index >= topicRecord.info.messageCount) return false;

            unsigned long long remaining = index;
            for (size_t si = 0; si < _sources.size(); ++si)
            {
                const Source& source = _sources[si];
                if (source.isChunk)
                {
                    std::vector<unsigned char> data;
                    if (!readChunk(source.chunk, data)) return false;
                    size_t pos = 0;
                    while (pos + 9 <= data.size())
                    {
                        uint32_t opcode = data[pos];
                        uint64_t recordLen = readU64LE(&data[pos + 1]);
                        size_t bodyPos = pos + 9;
                        if (recordLen > data.size() - bodyPos) break;
                        if (opcode == 5 && recordLen >= 22)
                        {
                            uint16_t channelId = readU16LE(&data[bodyPos]);
                            uint64_t logTime = readU64LE(&data[bodyPos + 6]);
                            std::map<uint16_t, size_t>::const_iterator citr =
                                _channelTopic.find(channelId);
                            if (citr != _channelTopic.end() && citr->second == topicIndex)
                            {
                                if (remaining == 0)
                                {
                                    size_t dataSize = (size_t)recordLen - 22;
                                    fillMessage(topicRecord, logTime, index, message,
                                                dataSize ? (data.data() + bodyPos + 22) : NULL,
                                                dataSize);
                                    return true;
                                }
                                --remaining;
                            }
                        }
                        pos = bodyPos + (size_t)recordLen;
                    }
                }
                else
                {
                    const MessageSource& m = source.message;
                    std::map<uint16_t, size_t>::const_iterator citr = _channelTopic.find(m.channelId);
                    if (citr == _channelTopic.end() || citr->second != topicIndex) continue;
                    if (remaining == 0)
                    {
                        std::vector<unsigned char> data;
                        if (!readAt(m.dataOffset, (size_t)m.dataSize, data)) return false;
                        fillMessage(topicRecord, m.logTime, index, message,
                                    data.empty() ? NULL : data.data(), data.size());
                        return true;
                    }
                    --remaining;
                }
            }
            return false;
        }

    private:
        struct Schema { std::string name, encoding, data; Schema() {} };
        struct Channel
        {
            uint16_t id, schemaId; std::string topic, messageEncoding;
            Channel() : id(0), schemaId(0) {}
        };
        struct ChunkSource
        {
            uint64_t dataOffset, dataSize, uncompressedSize, startTime, endTime;
            std::string compression;
            ChunkSource() : dataOffset(0), dataSize(0), uncompressedSize(0),
                            startTime(0), endTime(0) {}
        };
        struct MessageSource
        {
            uint16_t channelId; uint64_t logTime, dataOffset, dataSize;
            MessageSource() : channelId(0), logTime(0), dataOffset(0), dataSize(0) {}
        };
        struct Source
        {
            bool isChunk; ChunkSource chunk; MessageSource message;
            Source() : isChunk(false) {}
        };
        struct TopicRecord
        {
            ROSTopicInfo info;
            std::vector<uint16_t> channelIds;
        };

        static bool topicLess(const TopicRecord& a, const TopicRecord& b)
        {
            return a.info.name < b.info.name;
        }

        static bool readCString(const std::vector<unsigned char>& body, size_t& offset,
                                std::string& value)
        {
            if (offset + 4 > body.size()) return false;
            uint32_t len = readU32LE(&body[offset]); offset += 4;
            if ((size_t)len > body.size() - offset) return false;
            if (len > 0) value.assign((const char*)&body[offset], (size_t)len);
            else value.clear();
            offset += len;
            return true;
        }

        static bool skipMap(const std::vector<unsigned char>& body, size_t& offset)
        {
            if (offset + 4 > body.size()) return false;
            uint32_t len = readU32LE(&body[offset]); offset += 4;
            if ((size_t)len > body.size() - offset) return false;
            offset += len; return true;
        }

        bool parseSchema(const std::vector<unsigned char>& body)
        {
            if (body.size() < 2) return false;
            uint16_t id = readU16LE(&body[0]);
            size_t offset = 2;
            Schema schema;
            if (!readCString(body, offset, schema.name) ||
                !readCString(body, offset, schema.encoding) ||
                !readCString(body, offset, schema.data))
                return false;
            _schemas[id] = schema;
            return true;
        }

        bool parseChannel(const std::vector<unsigned char>& body)
        {
            if (body.size() < 4) return false;
            Channel channel;
            channel.id = readU16LE(&body[0]);
            channel.schemaId = readU16LE(&body[2]);
            size_t offset = 4;
            if (!readCString(body, offset, channel.topic) ||
                !readCString(body, offset, channel.messageEncoding) ||
                !skipMap(body, offset))
                return false;
            _channels[channel.id] = channel;
            return true;
        }

        void parseStatistics(const std::vector<unsigned char>& body)
        {
            if (body.size() < 42) return;
            _hasStats = true;
            _statsStart = readU64LE(&body[26]);
            _statsEnd = readU64LE(&body[34]);
            uint32_t mapLen = readU32LE(&body[42]);
            size_t offset = 46, mapEnd = offset + (size_t)mapLen;
            if (mapEnd > body.size()) { _hasStats = false; return; }
            while (offset + 10 <= mapEnd)
            {
                uint16_t channelId = readU16LE(&body[offset]);
                uint64_t count = readU64LE(&body[offset + 2]);
                _channelCounts[channelId] = count;
                offset += 10;
            }
        }

        bool parseMessageSource(uint64_t bodyOffset, uint64_t bodyLen)
        {
            if (bodyLen < 22) return false;
            std::vector<unsigned char> prefix;
            if (!readAt(bodyOffset, 22, prefix)) return false;
            Source source; source.isChunk = false;
            source.message.channelId = readU16LE(&prefix[0]);
            source.message.logTime = readU64LE(&prefix[6]);
            source.message.dataOffset = bodyOffset + 22;
            source.message.dataSize = bodyLen - 22;
            _sources.push_back(source);
            return true;
        }

        bool parseChunkSource(uint64_t bodyOffset, uint64_t bodyLen)
        {
            if (bodyLen < 28) return false;
            std::vector<unsigned char> prefix;
            if (!readAt(bodyOffset, 28, prefix)) return false;
            ChunkSource chunk;
            chunk.startTime = readU64LE(&prefix[0]);
            chunk.endTime = readU64LE(&prefix[8]);
            chunk.uncompressedSize = readU64LE(&prefix[16]);
            uint64_t offset = bodyOffset + 28;
            if (!readAt(offset, 4, prefix)) return false;
            uint32_t compLen = readU32LE(&prefix[0]); offset += 4;
            if (compLen > 1024) return false;
            std::vector<unsigned char> comp;
            if (!readAt(offset, compLen, comp)) return false;
            chunk.compression.assign(comp.empty() ? "" : (const char*)&comp[0], compLen);
            offset += compLen;
            if (!readAt(offset, 8, prefix)) return false;
            uint64_t recordsLen = readU64LE(&prefix[0]); offset += 8;
            if (recordsLen > bodyOffset + bodyLen - offset) return false;
            chunk.dataOffset = offset; chunk.dataSize = recordsLen;
            Source source; source.isChunk = true; source.chunk = chunk;
            _sources.push_back(source);
            return true;
        }

        bool buildTopics()
        {
            std::map<std::string, size_t> topicIndex;
            std::map<std::string, bool> topicSeen;
            for (std::map<uint16_t, Channel>::const_iterator itr = _channels.begin();
                 itr != _channels.end(); ++itr)
            {
                const Channel& channel = itr->second;
                std::string key = topicKey(channel.topic);
                size_t idx = 0;
                if (!topicSeen[key])
                {
                    TopicRecord record;
                    record.info.name = channel.topic;
                    std::map<uint16_t, Schema>::const_iterator sitr =
                        _schemas.find(channel.schemaId);
                    if (sitr != _schemas.end())
                    {
                        record.info.rawType = sitr->second.name;
                        record.info.type = normalizeTypeName(sitr->second.name);
                        record.info.messageDefinition = sitr->second.data;
                    }
                    else
                    {
                        record.info.rawType = "unknown";
                        record.info.type = "unknown";
                    }
                    std::string enc = channel.messageEncoding;
                    record.info.serializationFormat =
                        (enc == "ros1" || enc == "ros1msg") ? "ros1" :
                        (enc.empty() ? "cdr" : enc);
                    _topicRecords.push_back(record);
                    idx = _topicRecords.size() - 1;
                    topicSeen[key] = true;
                    topicIndex[key] = idx;
                }
                else
                    idx = topicIndex[key];
                _topicRecords[idx].channelIds.push_back(channel.id);
                std::map<uint16_t, uint64_t>::const_iterator citr =
                    _channelCounts.find(channel.id);
                if (citr != _channelCounts.end())
                {
                    _topicRecords[idx].info.messageCount += citr->second;
                    if (_topicRecords[idx].info.messageCount == citr->second)
                        _topicRecords[idx].info.startTimeNs = _statsStart;
                    _topicRecords[idx].info.endTimeNs = _statsEnd;
                }
            }
            std::sort(_topicRecords.begin(), _topicRecords.end(), topicLess);
            _topicLookup.clear(); _channelTopic.clear();
            for (size_t i = 0; i < _topicRecords.size(); ++i)
            {
                _topicLookup[topicKey(_topicRecords[i].info.name)] = i;
                for (size_t j = 0; j < _topicRecords[i].channelIds.size(); ++j)
                    _channelTopic[_topicRecords[i].channelIds[j]] = i;
            }
            return true;
        }

        void fillMessage(const TopicRecord& topicRecord, uint64_t logTime,
                         unsigned long long index, ROSMessageData& message,
                         const unsigned char* data, size_t dataSize) const
        {
            message.topic = topicRecord.info.name;
            message.type = topicRecord.info.type;
            message.rawType = topicRecord.info.rawType;
            message.serializationFormat = topicRecord.info.serializationFormat;
            message.timestampNs = logTime;
            message.index = index;
            message.count = topicRecord.info.messageCount;
            if (data && dataSize > 0) message.data.assign(data, data + dataSize);
        }

        bool readAt(uint64_t offset, size_t size, std::vector<unsigned char>& out) const
        {
            out.clear();
            if (offset > _fileSize || (uint64_t)size > _fileSize - offset) return false;
            if (size == 0) return true;
            _stream.clear();
            _stream.seekg((std::streamoff)offset, std::ios::beg);
            if (!_stream) return false;
            out.resize(size);
            _stream.read((char*)&out[0], (std::streamsize)size);
            if ((size_t)_stream.gcount() != size) { out.clear(); return false; }
            return true;
        }

        bool readChunk(const ChunkSource& chunk, std::vector<unsigned char>& out) const
        {
            std::vector<unsigned char> compressed;
            if (!readAt(chunk.dataOffset, (size_t)chunk.dataSize, compressed)) return false;
            if (chunk.compression.empty() || chunk.compression == "none")
            {
                out = compressed; return true;
            }
            return decompressChunk(chunk.compression, compressed,
                                   (uint32_t)chunk.uncompressedSize, out);
        }

        std::string _fileName;
        mutable std::ifstream _stream;
        mutable std::mutex _mutex;
        uint64_t _fileSize;
        std::vector<Source> _sources;
        std::map<uint16_t, Schema> _schemas;
        std::map<uint16_t, Channel> _channels;
        std::map<uint16_t, uint64_t> _channelCounts;
        bool _hasStats;
        uint64_t _statsStart, _statsEnd;
        std::vector<TopicRecord> _topicRecords;
        std::map<std::string, size_t> _topicLookup;
        std::map<uint16_t, size_t> _channelTopic;
    };

    osg::ref_ptr<ROSBagInput> createROSInput(const std::string& fileName,
                                             const osgDB::Options* options)
    {
        std::ifstream check(fileName.c_str(), std::ios::in | std::ios::binary);
        if (!check.is_open()) return NULL;
        unsigned char head[16]; memset(head, 0, sizeof(head));
        check.read((char*)head, sizeof(head));
        size_t headerBytes = (size_t)check.gcount();
        check.close();

        const unsigned char mcapMagic[8] = {0x89, 'M', 'C', 'A', 'P', '0', 0x0D, 0x0A};
        bool isBagMagic = headerBytes >= 13 && memcmp(head, "#ROSBAG V2.0\n", 13) == 0;
        bool isSqlite = headerBytes >= 16 && memcmp(head, "SQLite format 3\0", 16) == 0;
        bool isMcapMagic = headerBytes >= 8 && memcmp(head, mcapMagic, 8) == 0;
        std::string ext = osgDB::getLowerCaseFileExtension(fileName);
        if (isMcapMagic || ext == "mcap")
        {
            osg::ref_ptr<McapInput> reader = new McapInput;
            if (reader->open(fileName, options)) return reader.get();
            return NULL;
        }
        if (isBagMagic || (!isSqlite && (ext == "bag" || ext == "rosbag")))
        {
            osg::ref_ptr<RosbagInput> reader = new RosbagInput;
            if (reader->open(fileName, options)) return reader.get();
            return NULL;
        }
        if (isSqlite || ext == "db3")
        {
            osg::ref_ptr<Db3Input> reader = new Db3Input;
            if (reader->open(fileName, options)) return reader.get();
            return NULL;
        }
        return NULL;
    }
}
