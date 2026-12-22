// Leica Cyclone gridded point cloud exchange (.ptx) reader.
// Ported from PclIO (MIT) src/PclIO/Formats/Ptx/PtxDocument.cs.
// Supports multiple scans per file and 3/4/6/7-column point records; empty
// (0,0,0) grid cells and non-finite coordinates are skipped.

#include "PclRead.h"
#include "PclSupport.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <limits>
#include <sstream>
#include <string>
#include <vector>

namespace pclio
{
namespace
{
struct PtxHeader
{
    int columns, rows;
    Vec3 scannerPosition, scannerXAxis, scannerYAxis, scannerZAxis;
    Transform transform;
    std::string header[10];
    int columnsPerPoint;
    bool hasColors, hasIntensities;
    uint64_t pointDataOffset;
    PtxHeader() : columns(0), rows(0), columnsPerPoint(7), hasColors(false),
                  hasIntensities(false), pointDataOffset(0) {}
};

std::string ptxCorrupt(const std::string& message)
{
    return "Malformed point cloud file: " + message;
}

bool parsePtxVector(const std::string& line, Vec3& value)
{
    std::vector<std::string> tokens = splitWhitespace(line);
    if (tokens.size() != 3) return false;
    double x = 0.0, y = 0.0, z = 0.0;
    if (!parseDouble(tokens[0], x) || !parseDouble(tokens[1], y) || !parseDouble(tokens[2], z))
        return false;
    value = Vec3(x, y, z);
    return true;
}

bool parsePtxMatrixRow(const std::string& line, double out[4])
{
    std::vector<std::string> tokens = splitWhitespace(line);
    if (tokens.size() != 4) return false;
    for (int i = 0; i < 4; ++i)
        if (!parseDouble(tokens[(size_t)i], out[i])) return false;
    return true;
}

bool parsePtxHeader(const std::string header[10], PtxHeader& result)
{
    long long columns = 0, rows = 0;
    if (!parseInteger(trim(header[0]), columns) || !parseInteger(trim(header[1]), rows))
        throw PclError(ptxCorrupt("PTX grid dimensions must be integers."));
    if (columns < 0 || rows < 0)
        throw PclError(ptxCorrupt("PTX grid dimensions cannot be negative."));
    result.columns = (int)columns; result.rows = (int)rows;
    if (!parsePtxVector(header[2], result.scannerPosition))
        throw PclError(ptxCorrupt("Invalid scanner position in PTX header."));
    if (!parsePtxVector(header[3], result.scannerXAxis) ||
        !parsePtxVector(header[4], result.scannerYAxis) ||
        !parsePtxVector(header[5], result.scannerZAxis))
        throw PclError(ptxCorrupt("Invalid scanner axes in PTX header."));

    double r[4][4];
    for (int i = 0; i < 4; ++i)
        if (!parsePtxMatrixRow(header[6 + i], r[i]))
            throw PclError(ptxCorrupt("Invalid matrix row in PTX header."));
    result.transform = Transform();
    result.transform.hasMatrix = true;
    double m[16] = {
        r[0][0], r[1][0], r[2][0], r[3][0],
        r[0][1], r[1][1], r[2][1], r[3][1],
        r[0][2], r[1][2], r[2][2], r[3][2],
        r[0][3], r[1][3], r[2][3], r[3][3]
    };
    for (int i = 0; i < 16; ++i) result.transform.matrix[i] = m[i];
    result.transform.translation = Vec3(r[3][0], r[3][1], r[3][2]);
    if (result.transform.isIdentity()) result.transform.hasMatrix = false;
    return true;
}

void determinePtxLayout(const std::string& line, int columns, PtxHeader& header)
{
    std::vector<std::string> tokens = splitWhitespace(line);
    if ((int)tokens.size() != columns)
        throw PclError(ptxCorrupt("PTX point line column count changed."));
    for (int i = 0; i < 3; ++i)
    {
        double value = 0.0;
        if (!parseDouble(tokens[(size_t)i], value))
            throw PclError(ptxCorrupt("Invalid coordinate values on PTX point line."));
    }
    header.hasColors = false; header.hasIntensities = false;
    if (columns == 4)
    {
        double value = 0.0;
        if (!parseDouble(tokens[3], value))
            throw PclError(ptxCorrupt("Invalid intensity value on PTX point line."));
        header.hasIntensities = true;
    }
    else if (columns == 6)
    {
        for (int i = 3; i < 6; ++i)
        {
            double value = 0.0;
            if (!parseDouble(tokens[(size_t)i], value))
                throw PclError(ptxCorrupt("Invalid color values on PTX point line."));
        }
        header.hasColors = true;
    }
    else if (columns == 7)
    {
        double intensity = 0.0;
        if (!parseDouble(tokens[3], intensity))
            throw PclError(ptxCorrupt("Invalid intensity value on PTX point line."));
        for (int i = 4; i < 7; ++i)
        {
            double value = 0.0;
            if (!parseDouble(tokens[(size_t)i], value))
                throw PclError(ptxCorrupt("Invalid color values on PTX point line."));
        }
        header.hasIntensities = true;
        header.hasColors = true;
    }
}

bool ptxNextNonEmptyLine(std::istream& in, std::string& line)
{
    while (readAsciiLine(in, line, 1u << 20))
    {
        if (!trim(line).empty()) return true;
    }
    return false;
}

class PtxScan : public Scan
{
public:
    PtxScan(const std::string& path, const std::string& baseName, int index,
            const PtxHeader& header, size_t scanCount)
        : _path(path), _header(header)
    {
        this->id = std::to_string(index);
        this->name = (scanCount == 1) ? baseName : (baseName + "_" + std::to_string(index));
        long long grid = (long long)header.columns * (long long)header.rows;
        this->pointCount = grid;
        this->hasColors = header.hasColors;
        this->hasIntensities = header.hasIntensities;
        this->transform = header.transform;
        this->properties["Columns"] = std::to_string(header.columns);
        this->properties["Rows"] = std::to_string(header.rows);
        this->properties["GridSize"] = std::to_string(grid);
        this->properties["ColumnsPerPoint"] = std::to_string(header.columnsPerPoint);
        std::ostringstream pos;
        pos << header.scannerPosition.x << ", " << header.scannerPosition.y << ", "
            << header.scannerPosition.z;
        this->properties["ScannerPosition"] = pos.str();
    }

    void setScanName(const std::string& value) { this->name = value; }

    virtual void readPoints(std::vector<Point>& result, const ReadOptions& options) const
    {
        long long gridSize = (long long)_header.columns * (long long)_header.rows;
        if (gridSize <= 0 || options.maxPoints == 0) return;
        long long limit = options.maxPoints < 0 ? std::numeric_limits<long long>::max() : options.maxPoints;
        int step = std::max(1, (int)options.subsampleStep);

        std::ifstream in(_path.c_str(), std::ios::in | std::ios::binary);
        if (!in) throw PclError("Cannot open point cloud file: " + _path);
        in.seekg((std::streamoff)_header.pointDataOffset, std::ios::beg);
        if (!in) throw PclError("Point cloud file is truncated; expected PTX points.");

        long long yielded = 0, pointIndex = 0;
        std::string line;
        while (pointIndex < gridSize)
        {
            if (!ptxNextNonEmptyLine(in, line))
                throw PclError("Point cloud file is truncated; expected PTX points.");
            ++pointIndex;
            if ((pointIndex - 1) % step != 0) continue;

            std::vector<std::string> tokens = splitWhitespace(line);
            if ((int)tokens.size() != _header.columnsPerPoint)
                throw PclError(ptxCorrupt("PTX point line column count does not match the scan layout."));
            double x = 0.0, y = 0.0, z = 0.0;
            if (!parseDouble(tokens[0], x) || !parseDouble(tokens[1], y) ||
                !parseDouble(tokens[2], z))
                throw PclError(ptxCorrupt("Invalid coordinate values on PTX point line."));
            if (x == 0.0 && y == 0.0 && z == 0.0) continue;
            if (!finite(x) || !finite(y) || !finite(z)) continue;

            Point point;
            point.position = Vec3(x, y, z);
            if (_header.hasIntensities)
            {
                double value = 0.0;
                if (!parseDouble(tokens[3], value))
                    throw PclError(ptxCorrupt("Invalid intensity value on PTX point line."));
                point.hasIntensity = true;
                point.intensity = (float)value;
            }
            if (_header.hasColors)
            {
                int offset = (_header.columnsPerPoint == 7) ? 4 : 3;
                double r = 0.0, g = 0.0, b = 0.0;
                if (!parseDouble(tokens[(size_t)offset], r) ||
                    !parseDouble(tokens[(size_t)offset + 1], g) ||
                    !parseDouble(tokens[(size_t)offset + 2], b))
                    throw PclError(ptxCorrupt("Invalid color values on PTX point line."));
                point.hasColor = true;
                point.color = Color(clampByte(r), clampByte(g), clampByte(b));
            }
            if (options.applyTransform && !_header.transform.isIdentity())
                point.position = _header.transform.apply(point.position);
            point.index = (uint64_t)yielded;
            result.push_back(point);
            ++yielded;
            if (yielded >= limit) break;
        }
    }

private:
    std::string _path;
    PtxHeader _header;
};
}

Document openPtx(const std::string& path, const ReadOptions& options)
{
    (void)options;
    if (!fileExists(path)) throw PclError("PTX file not found: " + path);
    uint64_t fileSize = fileLength(path);
    std::ifstream in(path.c_str(), std::ios::in | std::ios::binary);
    if (!in) throw PclError("Cannot open point cloud file: " + path);

    std::string baseName = stemName(path);
    Document document;
    document.kind = FileKind::Ptx;
    document.filePath = path;
    document.fileSize = fileSize;
    document.metadata["Format"] = "Leica Cyclone PTX";

    int scanIndex = 0;
    std::string line;
    while (true)
    {
        if (!ptxNextNonEmptyLine(in, line)) break;
        PtxHeader header;
        header.header[0] = line;
        for (int i = 1; i < 10; ++i)
        {
            if (!ptxNextNonEmptyLine(in, header.header[i]))
                throw PclError("Point cloud file is truncated; expected PTX scan header.");
        }
        parsePtxHeader(header.header, header);
        long long totalGrid = (long long)header.columns * (long long)header.rows;
        if ((uint64_t)totalGrid > fileSize / 5)
            throw PclError(ptxCorrupt("Declared PTX grid count exceeds the physical capacity of the file."));

        header.columnsPerPoint = 7;
        bool complete = true;
        if (totalGrid > 0)
        {
            std::streamoff dataStart = in.tellg();
            header.pointDataOffset = dataStart > 0 ? (uint64_t)dataStart : 0;
            std::string firstPoint;
            if (!ptxNextNonEmptyLine(in, firstPoint))
                throw PclError("Point cloud file is truncated; expected PTX points.");
            std::vector<std::string> tokens = splitWhitespace(firstPoint);
            if (tokens.size() != 3 && tokens.size() != 4 && tokens.size() != 6 && tokens.size() != 7)
                throw PclError("Unsupported point cloud feature: PTX column count is not 3, 4, 6 or 7.");
            header.columnsPerPoint = (int)tokens.size();
            determinePtxLayout(firstPoint, header.columnsPerPoint, header);
            // Locate the byte offset just after the header lines and before the first point line.
            long long remaining = totalGrid - 1;
            if (remaining > 0)
            {
                long long skipped = 0;
                while (skipped < remaining)
                {
                    if (!readAsciiLine(in, line, 1u << 20)) { complete = false; break; }
                    if (!trim(line).empty()) ++skipped;
                }
            }
        }
        else
        {
            header.pointDataOffset = (uint64_t)in.tellg();
        }

        std::shared_ptr<PtxScan> scan(new PtxScan(path, baseName, scanIndex, header, 2));
        document.scans.push_back(scan);
        ++scanIndex;
        if (!complete) break;
    }
    if (document.scans.empty()) throw PclError("Point cloud file is truncated; expected PTX header.");
    if (document.scans.size() == 1)
    {
        std::shared_ptr<PtxScan> single = std::static_pointer_cast<PtxScan>(document.scans[0]);
        single->setScanName(baseName);
    }
    document.metadata["Scans"] = std::to_string((long long)document.scans.size());
    document.metadata["TotalPoints"] = std::to_string(document.totalPointCount());
    return document;
}
}
