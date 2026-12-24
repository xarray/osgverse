#include "GeoReference.h"
#include <cctype>

namespace
{
    std::string upperCopy(const std::string& s)
    {
        std::string r(s);
        for (size_t i = 0; i < r.size(); ++i)
            r[i] = (char)std::toupper((unsigned char)r[i]);
        return r;
    }

    bool containsToken(const std::string& s, const char* token)
    { return s.find(token) != std::string::npos; }
}

namespace osgVerse
{
    int parseEPSGCode(const std::string& text)
    {
        std::string upper = upperCopy(text);
        size_t pos = upper.rfind("EPSG");
        if (pos == std::string::npos) return 0;
        size_t p = pos + 4;
        while (p < upper.size() && !std::isdigit((unsigned char)upper[p])) ++p;
        int code = 0, digits = 0;
        while (p < upper.size() && std::isdigit((unsigned char)upper[p]) && digits < 6)
        { code = code * 10 + (upper[p] - '0'); ++p; ++digits; }
        return digits > 0 ? code : 0;
    }

    std::string detectCRSFromWKT(const std::string& wkt)
    {
        if (wkt.empty()) return std::string();
        std::string upper = upperCopy(wkt);
        int code = parseEPSGCode(upper);
        if (code == 4326 || code == 4490 || code == 4978 || code == 3857 ||
            code == 900913 || (code >= 32601 && code <= 32660) || (code >= 32701 && code <= 32760))
            return "EPSG:" + std::to_string(code);

        bool projected = containsToken(upper, "PROJCS") || containsToken(upper, "PROJCRS");
        bool geographic = containsToken(upper, "GEOGCS") || containsToken(upper, "GEOGCRS");
        if (projected)
        {
            if (containsToken(upper, "WEB_MERCATOR") || containsToken(upper, "WEB MERCATOR") ||
                containsToken(upper, "PSEUDO-MERCATOR") || containsToken(upper, "PSEUDO_MERCATOR") ||
                containsToken(upper, "MERCATOR_AUXILIARY_SPHERE") ||
                containsToken(upper, "MERCATOR AUXILIARY SPHERE"))
                return "EPSG:3857";

            size_t utmPos = upper.find("UTM");
            if (utmPos != std::string::npos)
            {
                size_t p = utmPos + 3;
                while (p < upper.size() && !std::isdigit((unsigned char)upper[p])) ++p;
                int zone = 0, digits = 0;
                while (p < upper.size() && std::isdigit((unsigned char)upper[p]) && digits < 2)
                { zone = zone * 10 + (upper[p] - '0'); ++p; ++digits; }
                while (p < upper.size() && !std::isalpha((unsigned char)upper[p])) ++p;
                bool north = (p >= upper.size() || upper[p] != 'S');
                if (zone >= 1 && zone <= 60)
                    return "EPSG:" + std::to_string((north ? 32600 : 32700) + zone);
            }
            return std::string();
        }
        if (geographic &&
            (containsToken(upper, "WGS_1984") || containsToken(upper, "WGS 84") ||
             containsToken(upper, "WGS84") || containsToken(upper, "WGS_84")))
            return "EPSG:4326";
        return std::string();
    }
}
