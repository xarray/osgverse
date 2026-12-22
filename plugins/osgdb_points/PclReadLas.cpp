#include "PclRead.h"

#include <osgDB/ConvertUTF>

#include <fstream>

#include "3rdparty/laszip/laszip_api.h"

namespace pclio
{
namespace
{
std::string coordinateSystemFromEvlr(const std::string& path, laszip_header* header)
{
    if (!header || header->number_of_extended_variable_length_records == 0) return std::string();
    if (header->start_of_first_extended_variable_length_record == 0) return std::string();
    std::ifstream in(path.c_str(), std::ios::in | std::ios::binary);
    if (!in) return std::string();
    uint64_t position = header->start_of_first_extended_variable_length_record;
    for (unsigned int i = 0; i < header->number_of_extended_variable_length_records; ++i)
    {
        in.clear();
        in.seekg((std::streamoff)position, std::ios::beg);
        unsigned char head[60];
        if (!in.read((char*)head, 60)) break;
        std::string userId = asciiZ((const char*)head, 16);
        unsigned short recordId = readU16(head + 16);
        uint64_t length = readU64(head + 20);
        position += 60;
        if (length > (64ull << 20)) break;
        if (userId == "LASF_Projection" && recordId == 2112 && length > 0)
        {
            std::vector<unsigned char> data((size_t)length);
            in.read((char*)&data[0], (std::streamsize)length);
            if ((size_t)in.gcount() == (size_t)length)
                return asciiZ((const char*)&data[0], data.size());
        }
        position += length;
    }
    return std::string();
}

std::string coordinateSystemFromHeader(laszip_header* header, const std::string& path)
{
    if (!header) return std::string();
    std::string wkt, epsg;
    for (unsigned int i = 0; header->vlrs && i < header->number_of_variable_length_records; ++i)
    {
        laszip_vlr_struct& vlr = header->vlrs[i];
        if (asciiZ(vlr.user_id, 16) != "LASF_Projection") continue;
        if (vlr.record_id == 2112 && vlr.data && vlr.record_length_after_header > 0)
            wkt = asciiZ((const char*)vlr.data, vlr.record_length_after_header);
        else if (vlr.record_id == 34735 && vlr.data && vlr.record_length_after_header >= 14 && epsg.empty())
        {
            unsigned char* data = vlr.data;
            unsigned short keyCount = readU16(data + 6);
            if (keyCount == 0 || keyCount > 1024 || 8u + keyCount * 8u > vlr.record_length_after_header)
                continue;
            for (int pass = 0; pass < 2 && epsg.empty(); ++pass)
            {
                unsigned short wanted = (pass == 0) ? 3072u : 2048u;
                for (unsigned short k = 0; k < keyCount; ++k)
                {
                    const unsigned char* entry = data + 8u + k * 8u;
                    if (readU16(entry) != wanted) continue;
                    unsigned short code = readU16(entry + 6);
                    if (code == 0 || code == 32767 || code > 65535) continue;
                    epsg = "EPSG:" + std::to_string((int)code);
                    break;
                }
            }
        }
    }
    if (wkt.empty()) wkt = coordinateSystemFromEvlr(path, header);
    return epsg.empty() ? wkt : epsg;
}
}

Document readLaszipFile(const std::string& path, FileKind kind, const ReadOptions& options)
{
    std::string utf8Path = osgDB::convertStringFromCurrentCodePageToUTF8(path);
    laszip_POINTER reader = NULL;
    if (laszip_create(&reader) || !reader) throw PclError("Cannot create LASzip reader for " + path);

    laszip_BOOL compressed = 0;
    if (laszip_open_reader(reader, utf8Path.c_str(), &compressed))
    {
        char* message = NULL;
        laszip_get_error(reader, &message);
        std::string error = message ? message : "unknown LASzip error";
        laszip_destroy(reader);
        throw PclError("Cannot open " + path + ": " + error);
    }

    laszip_header* header = NULL;
    if (laszip_get_header_pointer(reader, &header) || !header)
    {
        laszip_close_reader(reader);
        laszip_destroy(reader);
        throw PclError("Cannot read LAS header of " + path);
    }

    Document document;
    document.filePath = path;
    document.fileSize = fileLength(path);
    document.kind = (kind == FileKind::Las && compressed) ? FileKind::Laz : kind;

    std::shared_ptr<CachedScan> scan(new CachedScan);
    scan->id = "0";
    scan->name = stemName(path);
    scan->pointCount = (long long)(header->number_of_point_records ?
        header->number_of_point_records : header->extended_number_of_point_records);
    scan->hasColors = (header->point_data_format == 2 || header->point_data_format == 3 ||
                       header->point_data_format == 5 || header->point_data_format == 7 ||
                       header->point_data_format == 8 || header->point_data_format == 10);
    scan->hasIntensities = true;
    scan->properties["Format"] = "ASPRS LAS/LAZ";
    scan->properties["PointDataFormat"] = std::to_string((int)header->point_data_format);
    document.scans.push_back(scan);
    document.coordinateSystem = coordinateSystemFromHeader(header, path);
    document.metadata["SystemIdentifier"] = asciiZ(header->system_identifier, 32);
    document.metadata["GeneratingSoftware"] = asciiZ(header->generating_software, 32);
    document.metadata["Version"] = std::to_string((int)header->version_major) + "." +
                                   std::to_string((int)header->version_minor);

    Vec3 scale(header->x_scale_factor, header->y_scale_factor, header->z_scale_factor);
    Vec3 offset(header->x_offset, header->y_offset, header->z_offset);
    scan->properties["Scale"] = std::to_string(scale.x) + " " + std::to_string(scale.y) + " " +
                                std::to_string(scale.z);
    scan->properties["Offset"] = std::to_string(offset.x) + " " + std::to_string(offset.y) + " " +
                                 std::to_string(offset.z);
    laszip_point* point = NULL;

    for (long long i = 0; i < scan->pointCount; ++i)
    {
        if (options.maxPoints >= 0 && (long long)scan->points.size() >= options.maxPoints) break;
        if (laszip_read_point(reader) != 0) break;
        if (laszip_get_point_pointer(reader, &point) != 0 || !point) break;

        Point result;
        result.position = Vec3((double)point->X * scale.x + offset.x,
                               (double)point->Y * scale.y + offset.y,
                               (double)point->Z * scale.z + offset.z);
        if (!finite(result.position)) continue;
        result.hasIntensity = true;
        result.intensity = (float)point->intensity / 65535.0f;
        result.hasClassification = true;
        result.hasClassificationFlags = true;
        if (header->point_data_format >= 6)
        {
            result.classification = point->extended_classification;
            result.classificationFlags = (uint8_t)(point->extended_classification_flags & 0x0F);
        }
        else
        {
            result.classification = (uint8_t)(point->classification & 0x1F);
            result.classificationFlags = (uint8_t)((point->synthetic_flag ? 1 : 0) |
                (point->keypoint_flag ? 2 : 0) | (point->withheld_flag ? 4 : 0));
        }
        if (scan->hasColors)
        {
            result.hasColor = true;
            result.color = Color(clampByte((double)point->rgb[0] / 257.0),
                                 clampByte((double)point->rgb[1] / 257.0),
                                 clampByte((double)point->rgb[2] / 257.0));
        }
        result.index = (uint64_t)scan->points.size();
        scan->bounds.expand(result.position);
        scan->points.push_back(result);
    }

    laszip_close_reader(reader);
    laszip_destroy(reader);
    return document;
}

Document openLas(const std::string& path, const ReadOptions& options)
{
    return readLaszipFile(path, FileKind::Las, options);
}

Document openLaz(const std::string& path, const ReadOptions& options)
{
    return readLaszipFile(path, FileKind::Laz, options);
}
}
