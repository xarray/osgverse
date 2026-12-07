#include "PclRead.h"

#include <algorithm>
#include <sstream>

namespace pclio
{
namespace
{
struct TextLayout
{
    int x, y, z, i, r, g, b, a, nx, ny, nz, total;
    TextLayout() : x(-1), y(-1), z(-1), i(-1), r(-1), g(-1), b(-1), a(-1),
                   nx(-1), ny(-1), nz(-1), total(0) {}

    static bool matches(const std::string& value, const char* const* names, size_t count)
    {
        for (size_t k = 0; k < count; ++k) if (value == names[k]) return true;
        return false;
    }

    bool fromTokens(const std::vector<std::string>& tokens)
    {
        static const char* XNames[] = { "x", "coord_x", "coordx", "pos_x", "posx", "easting", "x_coord" };
        static const char* YNames[] = { "y", "coord_y", "coordy", "pos_y", "posy", "northing", "y_coord" };
        static const char* ZNames[] = { "z", "coord_z", "coordz", "pos_z", "posz", "elevation", "height",
                                       "altitude", "depth", "z_coord" };
        static const char* INames[] = { "i", "intensity", "scalar_intensity", "reflectance", "scalar",
                                       "intensities" };
        static const char* RNames[] = { "r", "red", "diffuse_r", "color_r" };
        static const char* GNames[] = { "g", "green", "diffuse_g", "color_g" };
        static const char* BNames[] = { "b", "blue", "diffuse_b", "color_b" };
        static const char* ANames[] = { "a", "alpha", "diffuse_a", "color_a" };
        static const char* NXNames[] = { "nx", "norm_x", "normx", "normal_x", "normalx" };
        static const char* NYNames[] = { "ny", "norm_y", "normy", "normal_y", "normaly" };
        static const char* NZNames[] = { "nz", "norm_z", "normz", "normal_z", "normalz" };
        total = (int)tokens.size();
        for (size_t k = 0; k < tokens.size(); ++k)
        {
            std::string name = lowerCase(tokens[k]);
            name.erase(std::remove(name.begin(), name.end(), ' '), name.end());
            name.erase(std::remove(name.begin(), name.end(), '\t'), name.end());
            name.erase(std::remove(name.begin(), name.end(), '"'), name.end());
            name.erase(std::remove(name.begin(), name.end(), '\''), name.end());
            if (matches(name, XNames, sizeof(XNames) / sizeof(XNames[0]))) x = (int)k;
            if (matches(name, YNames, sizeof(YNames) / sizeof(YNames[0]))) y = (int)k;
            if (matches(name, ZNames, sizeof(ZNames) / sizeof(ZNames[0]))) z = (int)k;
            if (matches(name, INames, sizeof(INames) / sizeof(INames[0]))) i = (int)k;
            if (matches(name, RNames, sizeof(RNames) / sizeof(RNames[0]))) r = (int)k;
            if (matches(name, GNames, sizeof(GNames) / sizeof(GNames[0]))) g = (int)k;
            if (matches(name, BNames, sizeof(BNames) / sizeof(BNames[0]))) b = (int)k;
            if (matches(name, ANames, sizeof(ANames) / sizeof(ANames[0]))) a = (int)k;
            if (matches(name, NXNames, sizeof(NXNames) / sizeof(NXNames[0]))) nx = (int)k;
            if (matches(name, NYNames, sizeof(NYNames) / sizeof(NYNames[0]))) ny = (int)k;
            if (matches(name, NZNames, sizeof(NZNames) / sizeof(NZNames[0]))) nz = (int)k;
        }
        return x >= 0 && y >= 0 && z >= 0;
    }

    bool looksLikeNormal(const std::vector<std::string>& tokens, int offset) const
    {
        if (offset + 2 >= (int)tokens.size()) return false;
        double c[3];
        for (int k = 0; k < 3; ++k) if (!parseDouble(tokens[offset + k], c[k])) return false;
        if (c[0] < 0.0 || c[1] < 0.0 || c[2] < 0.0) return true;
        double lengthSq = c[0] * c[0] + c[1] * c[1] + c[2] * c[2];
        return lengthSq > 0.5 && lengthSq < 1.5 && (c[0] < 1.0 || c[1] < 1.0 || c[2] < 1.0);
    }

    bool fromColumnCount(const std::vector<std::string>& tokens)
    {
        total = (int)tokens.size();
        x = 0; y = 1; z = 2;
        switch (total)
        {
        case 3: break;
        case 4: i = 3; break;
        case 6:
            if (looksLikeNormal(tokens, 3)) { nx = 3; ny = 4; nz = 5; }
            else { r = 3; g = 4; b = 5; }
            break;
        case 7:
            i = 3;
            if (looksLikeNormal(tokens, 4)) { nx = 4; ny = 5; nz = 6; }
            else { r = 4; g = 5; b = 6; }
            break;
        case 8: i = 3; r = 4; g = 5; b = 6; a = 7; break;
        case 9: r = 3; g = 4; b = 5; nx = 6; ny = 7; nz = 8; break;
        case 10: i = 3; r = 4; g = 5; b = 6; nx = 7; ny = 8; nz = 9; break;
        default: return false;
        }
        return true;
    }

    bool fromColumnCountPts(const std::vector<std::string>& tokens)
    {
        total = (int)tokens.size();
        x = 0; y = 1; z = 2;
        switch (total)
        {
        case 3: break;
        case 4: i = 3; break;
        case 6:
        case 7:
        {
            int offset = 3;
            if (total == 7) { i = 3; offset = 4; }
            double c0 = 0.0, c1 = 0.0, c2 = 0.0;
            for (int k = 0; k < 3; ++k) parseDouble(tokens[offset + k], (k == 0 ? c0 : (k == 1 ? c1 : c2)));
            if (c0 < 0.0 || c1 < 0.0 || c2 < 0.0) { nx = offset; ny = offset + 1; nz = offset + 2; }
            else { r = offset; g = offset + 1; b = offset + 2; }
            break;
        }
        case 8: i = 3; r = 4; g = 5; b = 6; a = 7; break;
        case 9: r = 3; g = 4; b = 5; nx = 6; ny = 7; nz = 8; break;
        case 10: i = 3; r = 4; g = 5; b = 6; nx = 7; ny = 8; nz = 9; break;
        default: return false;
        }
        return true;
    }

    Point parse(const std::vector<std::string>& tokens, double scale) const
    {
        Point result;
        result.hasColor = r >= 0 && g >= 0 && b >= 0;
        result.hasIntensity = i >= 0;
        result.hasNormal = nx >= 0 && ny >= 0 && nz >= 0;
        for (int axis = 0; axis < 3; ++axis)
        {
            int index = (axis == 0) ? x : ((axis == 1) ? y : z);
            if (index < 0 || index >= (int)tokens.size()) throw PclError("missing coordinate column");
            double value = 0.0;
            if (!parseDouble(tokens[index], value)) throw PclError("invalid coordinate value");
            if (axis == 0) result.position.x = value * scale;
            else if (axis == 1) result.position.y = value * scale;
            else result.position.z = value * scale;
        }
        if (!finite(result.position)) result.hasColor = result.hasNormal = false;
        if (result.hasIntensity)
        {
            float value = 0.0f;
            if (i >= (int)tokens.size() || !parseFloat(tokens[i], value)) throw PclError("invalid intensity value");
            result.intensity = value;
        }
        if (result.hasColor)
        {
            if (r >= (int)tokens.size() || g >= (int)tokens.size() || b >= (int)tokens.size())
                throw PclError("invalid colour columns");
            double rv = 0.0, gv = 0.0, bv = 0.0;
            if (!parseDouble(tokens[r], rv) || !parseDouble(tokens[g], gv) || !parseDouble(tokens[b], bv))
                throw PclError("invalid colour value");
            double av = 255.0;
            if (a >= 0 && a < (int)tokens.size()) parseDouble(tokens[a], av);
            result.color = Color(clampByte(rv), clampByte(gv), clampByte(bv), clampByte(av));
        }
        if (result.hasNormal)
        {
            if (nx >= (int)tokens.size() || ny >= (int)tokens.size() || nz >= (int)tokens.size())
                throw PclError("invalid normal columns");
            double values[3];
            for (int k = 0; k < 3; ++k)
                if (!parseDouble(tokens[(k == 0) ? nx : ((k == 1) ? ny : nz)], values[k]))
                    throw PclError("invalid normal value");
            if (finite(values[0]) && finite(values[1]) && finite(values[2]))
                result.normal = Vec3(values[0], values[1], values[2]);
            else result.hasNormal = false;
        }
        return result;
    }
};

bool isComment(const std::string& line, const ReadOptions& options)
{
    std::string value = trim(line);
    if (startsWith(value, "//")) return true;
    std::string prefix = options.textCommentPrefix.empty() ? "#" : options.textCommentPrefix;
    return startsWith(value, prefix);
}

std::vector<std::string> readAllLines(const std::string& path)
{
    std::ifstream in(path.c_str(), std::ios::in | std::ios::binary);
    if (!in) throw PclError("Cannot open point cloud file: " + path);
    std::vector<std::string> lines;
    std::string line;
    bool first = true;
    while (readAsciiLine(in, line))
    {
        if (first && startsWith(line, "\xEF\xBB\xBF")) line = line.substr(3);
        first = false;
        lines.push_back(line);
    }
    return lines;
}

Document makeDocument(const std::string& path, FileKind kind, const std::shared_ptr<CachedScan>& scan)
{
    Document document;
    document.filePath = path;
    document.fileSize = fileLength(path);
    document.kind = kind;
    document.scans.push_back(scan);
    return document;
}
}

Document openXyz(const std::string& path, const ReadOptions& options)
{
    std::vector<std::string> lines = readAllLines(path);
    size_t firstLine = 0;
    std::string candidate;
    TextLayout layout;
    bool hasHeader = false, headerIsComment = false;
    while (firstLine < lines.size())
    {
        std::string line = trim(lines[firstLine]);
        if (line.empty()) { ++firstLine; continue; }
        std::string effective = line;
        if (isComment(line, options))
        {
            size_t begin = line.find_first_not_of("#/ ");
            if (begin == std::string::npos) { ++firstLine; continue; }
            effective = trim(line.substr(begin));
            if (options.textColumns.empty())
            {
                std::string commentDelimiter = detectDelimiter(effective);
                TextLayout commentLayout;
                if (commentLayout.fromTokens(splitDelimited(effective, commentDelimiter[0])))
                {
                    layout = commentLayout;
                    hasHeader = true; headerIsComment = true; candidate = effective;
                    break;
                }
            }
            ++firstLine;
            continue;
        }
        candidate = line;
        break;
    }
    if (firstLine == lines.size()) throw PclError("Point cloud file is truncated; expected XYZ data.");

    std::string delimiter = options.textDelimiter.empty() ? detectDelimiter(candidate) : options.textDelimiter;
    std::vector<std::string> headerTokens = splitDelimited(candidate, delimiter[0]);
    TextLayout headerLayout;
    bool candidateIsHeader = !headerIsComment && headerLayout.fromTokens(headerTokens);

    if (!options.textColumns.empty())
    {
        std::vector<std::string> columns = splitDelimited(options.textColumns, ',');
        if (!layout.fromTokens(columns)) throw PclError("TextColumns must include x, y and z");
        if (candidateIsHeader) { hasHeader = true; headerIsComment = false; }
    }
    else if (candidateIsHeader)
    {
        layout = headerLayout; hasHeader = true; headerIsComment = false;
    }
    else if (!hasHeader && !layout.fromColumnCount(headerTokens))
        throw PclError("Unsupported XYZ column layout");

    std::shared_ptr<CachedScan> scan(new CachedScan);
    scan->id = "0"; scan->name = stemName(path);
    scan->hasColors = layout.r >= 0;
    scan->hasNormals = layout.nx >= 0;
    scan->hasIntensities = layout.i >= 0;
    scan->properties["Format"] = "Delimited Text (XYZ)";
    scan->properties["Delimiter"] = delimiter == " " ? "space" : delimiter;
    scan->properties["ColumnLayout"] = std::to_string(layout.total);

    bool headerSkipped = false;
    for (size_t lineIndex = firstLine; lineIndex < lines.size(); ++lineIndex)
    {
        std::string line = trim(lines[lineIndex]);
        if (line.empty()) continue;
        if (isComment(lines[lineIndex], options))
        {
            if (hasHeader && headerIsComment && !headerSkipped) headerSkipped = true;
            continue;
        }
        if (hasHeader && !headerSkipped && !headerIsComment)
        {
            headerSkipped = true;
            continue;
        }
        std::vector<std::string> tokens = splitDelimited(line, delimiter[0]);
        if ((int)tokens.size() != layout.total) throw PclError("XYZ column count mismatch");
        Point point = layout.parse(tokens, options.textCoordinateScale);
        if (!finite(point.position)) continue;
        point.index = (uint64_t)scan->points.size();
        scan->bounds.expand(point.position);
        scan->points.push_back(point);
    }
    scan->pointCount = (long long)scan->points.size();
    return makeDocument(path, FileKind::Xyz, scan);
}

Document openPts(const std::string& path, const ReadOptions& options)
{
    std::vector<std::string> lines = readAllLines(path);
    size_t firstLine = 0;
    while (firstLine < lines.size() && trim(lines[firstLine]).empty()) ++firstLine;
    if (firstLine == lines.size()) throw PclError("Point cloud file is truncated; expected PTS header.");

    long long declaredCount = -1;
    std::vector<std::string> countTokens = splitWhitespace(trim(lines[firstLine]));
    if (countTokens.size() == 1)
    {
        long long value = 0;
        if (parseInteger(countTokens[0], value))
        {
            if (value < 0) throw PclError("Malformed point cloud file: negative PTS point count");
            declaredCount = value;
            ++firstLine;
            while (firstLine < lines.size() && trim(lines[firstLine]).empty()) ++firstLine;
        }
    }
    if (firstLine == lines.size())
    {
        if (declaredCount == 0) return makeDocument(path, FileKind::Pts, std::shared_ptr<CachedScan>(new CachedScan));
        throw PclError("Point cloud file is truncated; expected PTS points.");
    }

    std::vector<std::string> firstTokens = splitWhitespace(trim(lines[firstLine]));
    TextLayout layout;
    if (!layout.fromColumnCountPts(firstTokens)) throw PclError("Unsupported PTS column layout");
    if (declaredCount > (long long)(fileLength(path) / 5)) throw PclError("Malformed point cloud file: PTS count too large");

    std::shared_ptr<CachedScan> scan(new CachedScan);
    scan->id = "0"; scan->name = stemName(path);
    scan->hasColors = layout.r >= 0;
    scan->hasNormals = layout.nx >= 0;
    scan->hasIntensities = layout.i >= 0;
    scan->properties["Format"] = "Leica PTS";
    scan->properties["Columns"] = std::to_string(layout.total);
    if (declaredCount >= 0)
    {
        scan->pointCount = declaredCount;
        scan->properties["DeclaredPoints"] = std::to_string(declaredCount);
    }

    long long consumed = 0;
    for (size_t lineIndex = firstLine; lineIndex < lines.size(); ++lineIndex)
    {
        std::string line = trim(lines[lineIndex]);
        if (line.empty()) continue;
        if (declaredCount >= 0 && consumed >= declaredCount) break;
        std::vector<std::string> tokens = splitWhitespace(line);
        if ((int)tokens.size() != layout.total) throw PclError("PTS column count mismatch");
        Point point = layout.parse(tokens, 1.0);
        if (finite(point.position))
        {
            point.index = (uint64_t)scan->points.size();
            scan->bounds.expand(point.position);
            scan->points.push_back(point);
        }
        ++consumed;
    }
    if (declaredCount >= 0 && consumed < declaredCount)
        throw PclError("Point cloud file is truncated; expected PTS points.");
    if (declaredCount < 0) scan->pointCount = consumed;
    return makeDocument(path, FileKind::Pts, scan);
}
}
