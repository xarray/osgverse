#include "OnvifClient.h"

#include "3rdparty/libhv/all/base64.h"
#include "3rdparty/libhv/all/client/requests.h"
#include "3rdparty/libhv/all/md5.h"
#include "3rdparty/libhv/all/sha1.h"

#include <libhv/mbedtls/sha256.h>
#include <rapidxml.hpp>

#include <osg/Notify>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <iomanip>
#include <random>
#include <sstream>

using namespace osgVerse;

namespace
{
    const char* kNsSoap = "http://www.w3.org/2003/05/soap-envelope";
    const char* kNsDevice = "http://www.onvif.org/ver10/device/wsdl";
    const char* kNsMedia = "http://www.onvif.org/ver10/media/wsdl";
    const char* kNsMedia2 = "http://www.onvif.org/ver20/media/wsdl";
    const char* kNsPTZ = "http://www.onvif.org/ver20/ptz/wsdl";
    const char* kNsImaging = "http://www.onvif.org/ver20/imaging/wsdl";
    const char* kNsSchema = "http://www.onvif.org/ver10/schema";
    const char* kNsWsse = "http://docs.oasis-open.org/wss/2004/01/oasis-200401-wss-wssecurity-secext-1.0.xsd";
    const char* kNsWsu = "http://docs.oasis-open.org/wss/2004/01/oasis-200401-wss-wssecurity-utility-1.0.xsd";

    typedef rapidxml::xml_node<> XmlNode;

    void setError(std::string* error, const std::string& message)
    {
        if (error) *error = message;
    }

    std::string trim(const std::string& text)
    {
        size_t begin = 0, end = text.size();
        while (begin < end && std::isspace((unsigned char)text[begin])) ++begin;
        while (end > begin && std::isspace((unsigned char)text[end - 1])) --end;
        return text.substr(begin, end - begin);
    }

    std::string toLower(std::string text)
    {
        for (size_t i = 0; i < text.size(); ++i)
            text[i] = (char)std::tolower((unsigned char)text[i]);
        return text;
    }

    std::string toUpper(std::string text)
    {
        for (size_t i = 0; i < text.size(); ++i)
            text[i] = (char)std::toupper((unsigned char)text[i]);
        return text;
    }

    bool iequals(const std::string& a, const std::string& b)
    { return a.size() == b.size() && toLower(a) == toLower(b); }

    bool containsI(const std::string& text, const std::string& part)
    { return toLower(text).find(toLower(part)) != std::string::npos; }

    std::string localName(const char* qname)
    {
        if (!qname) return std::string();
        const char* colon = std::strchr(qname, ':');
        return colon ? std::string(colon + 1) : std::string(qname);
    }

    std::string escapeXml(const std::string& text)
    {
        std::string out; out.reserve(text.size());
        for (size_t i = 0; i < text.size(); ++i)
        {
            switch (text[i])
            {
            case '&': out += "&amp;"; break;
            case '<': out += "&lt;"; break;
            case '>': out += "&gt;"; break;
            case '"': out += "&quot;"; break;
            case '\'': out += "&apos;"; break;
            default: out += text[i]; break;
            }
        }
        return out;
    }

    std::string formatNumber(double value)
    {
        std::ostringstream os; os << std::setprecision(6) << value;
        std::string text = os.str();
        if (text.find('.') != std::string::npos && text.find('e') == std::string::npos &&
            text.find('E') == std::string::npos)
        {
            size_t end = text.size();
            while (end > 0 && text[end - 1] == '0') --end;
            if (end > 0 && text[end - 1] == '.') --end;
            text = text.substr(0, end);
        }
        return text.empty() ? "0" : text;
    }

    bool parseBoolText(const std::string& text, bool defaultValue = false)
    {
        std::string v = toLower(trim(text));
        if (v == "true" || v == "1" || v == "yes") return true;
        if (v == "false" || v == "0" || v == "no") return false;
        return defaultValue;
    }

    int parseIntText(const std::string& text, int defaultValue = 0)
    {
        if (text.empty()) return defaultValue;
        char* end = NULL;
        long v = std::strtol(text.c_str(), &end, 10);
        return (end && end != text.c_str()) ? (int)v : defaultValue;
    }

    double parseDoubleText(const std::string& text, double defaultValue = 0.0)
    {
        if (text.empty()) return defaultValue;
        char* end = NULL;
        double v = std::strtod(text.c_str(), &end);
        return (end && end != text.c_str()) ? v : defaultValue;
    }

    XmlNode* findChild(XmlNode* parent, const std::string& name)
    {
        if (!parent) return NULL;
        for (XmlNode* node = parent->first_node(); node; node = node->next_sibling())
        {
            if (node->type() != rapidxml::node_element) continue;
            if (iequals(localName(node->name()), name)) return node;
        }
        return NULL;
    }

    std::vector<XmlNode*> findChildren(XmlNode* parent, const std::string& name)
    {
        std::vector<XmlNode*> result;
        if (!parent) return result;
        for (XmlNode* node = parent->first_node(); node; node = node->next_sibling())
        {
            if (node->type() != rapidxml::node_element) continue;
            if (iequals(localName(node->name()), name)) result.push_back(node);
        }
        return result;
    }

    XmlNode* findDescendant(XmlNode* parent, const std::string& name)
    {
        if (!parent) return NULL;
        for (XmlNode* node = parent->first_node(); node; node = node->next_sibling())
        {
            if (node->type() != rapidxml::node_element) continue;
            if (iequals(localName(node->name()), name)) return node;
            if (XmlNode* found = findDescendant(node, name)) return found;
        }
        return NULL;
    }

    std::string nodeText(XmlNode* node)
    {
        if (!node) return std::string();
        // In RapidXML an element's own value already holds its text content;
        // only fall back to child data nodes when the value itself is empty.
        if (node->value_size() > 0)
            return trim(std::string(node->value(), node->value_size()));
        std::string result;
        for (XmlNode* child = node->first_node(); child; child = child->next_sibling())
        {
            if (child->type() == rapidxml::node_data || child->type() == rapidxml::node_cdata)
                result.append(child->value(), child->value_size());
        }
        return trim(result);
    }

    std::string childText(XmlNode* parent, const std::string& name, bool* found = NULL)
    {
        XmlNode* child = findChild(parent, name);
        if (found) *found = (child != NULL);
        return child ? nodeText(child) : std::string();
    }

    std::string descendantText(XmlNode* parent, const std::string& name, bool* found = NULL)
    {
        XmlNode* child = findDescendant(parent, name);
        if (found) *found = (child != NULL);
        return child ? nodeText(child) : std::string();
    }

    std::string firstNonEmpty(const std::string& a, const std::string& b)
    { return a.empty() ? b : a; }

    std::string attrText(XmlNode* node, const std::string& name, const std::string& defaultValue = "")
    {
        if (!node) return defaultValue;
        for (rapidxml::xml_attribute<>* attr = node->first_attribute(); attr; attr = attr->next_attribute())
        {
            std::string key = attr->name();
            if (key == "xmlns" || key.compare(0, 6, "xmlns:") == 0) continue;
            if (iequals(localName(attr->name()), name))
                return trim(std::string(attr->value(), attr->value_size()));
        }
        return defaultValue;
    }

    struct XmlDoc
    {
        std::vector<char> buffer;
        rapidxml::xml_document<> document;

        XmlDoc() {}
        XmlDoc(const XmlDoc&) = delete;
        XmlDoc& operator=(const XmlDoc&) = delete;

        bool parse(const std::string& xml, std::string* error)
        {
            buffer.assign(xml.begin(), xml.end()); buffer.push_back('\0');
            try
            {
                document.parse<rapidxml::parse_default | rapidxml::parse_trim_whitespace>(buffer.data());
            }
            catch (const rapidxml::parse_error& ex)
            {
                setError(error, std::string("XML parse error: ") + ex.what()); return false;
            }
            if (!document.first_node())
            { setError(error, "XML parse error: empty document"); return false; }
            return true;
        }

        XmlNode* root()
        {
            XmlNode* node = document.first_node();
            while (node && node->type() != rapidxml::node_element) node = node->next_sibling();
            return node;
        }
    };

    struct SoapDocument
    {
        XmlDoc doc;
        XmlNode* body;
        SoapDocument() : body(NULL) {}
    };

    bool parseSoapResponse(const std::string& xml, SoapDocument& out, std::string* error)
    {
        if (trim(xml).empty()) { setError(error, "Empty SOAP response"); return false; }
        if (!out.doc.parse(xml, error)) return false;
        XmlNode* root = out.doc.root();
        XmlNode* body = findDescendant(root, "Body");
        if (!body) { setError(error, "Invalid SOAP response: missing Body"); return false; }

        XmlNode* fault = findChild(body, "Fault");
        if (fault)
        {
            std::string reason = childText(fault, "faultstring");
            if (reason.empty())
            {
                XmlNode* reasonNode = findChild(fault, "Reason") ? findChild(fault, "Reason")
                                                                 : findDescendant(fault, "Reason");
                if (reasonNode) reason = childText(reasonNode, "Text");
            }
            if (reason.empty()) reason = descendantText(fault, "Text");
            std::string code = childText(fault, "faultcode");
            if (code.empty()) code = descendantText(fault, "Value");
            std::string message = "SOAP Fault";
            if (!code.empty()) message += " [" + code + "]";
            if (!reason.empty()) message += ": " + reason;
            setError(error, message); return false;
        }

        XmlNode* response = NULL;
        for (XmlNode* child = body->first_node(); child; child = child->next_sibling())
        {
            if (child->type() == rapidxml::node_element) { response = child; break; }
        }
        if (!response) { setError(error, "Empty SOAP response body"); return false; }
        out.body = response;
        return true;
    }

    // ---------------------------------------------------------------------
    // URL / HTTP helpers
    // ---------------------------------------------------------------------
    struct UrlParts
    {
        std::string scheme, userinfo, host, path;
        int port;
        UrlParts() : port(80) {}
    };

    bool parseUrl(const std::string& url, UrlParts& out)
    {
        std::string text = trim(url);
        if (text.empty()) return false;
        out = UrlParts();
        size_t pos = text.find("://");
        if (pos != std::string::npos)
        {
            out.scheme = toLower(text.substr(0, pos)); text = text.substr(pos + 3);
        }
        else out.scheme = "http";
        if (out.scheme.empty()) out.scheme = "http";

        size_t slash = text.find('/');
        std::string authority = (slash == std::string::npos) ? text : text.substr(0, slash);
        out.path = (slash == std::string::npos) ? "/" : text.substr(slash);
        if (out.path.empty()) out.path = "/";

        size_t at = authority.rfind('@');
        if (at != std::string::npos)
        {
            out.userinfo = authority.substr(0, at); authority = authority.substr(at + 1);
        }
        int schemeDefaultPort = (out.scheme == "https") ? 443 : ((out.scheme == "http") ? 80 : 0);
        out.port = schemeDefaultPort;
        if (authority.empty()) return false;
        if (authority[0] == '[')
        {
            size_t close = authority.find(']');
            if (close == std::string::npos) return false;
            out.host = authority.substr(1, close - 1);
            if (close + 1 < authority.size() && authority[close + 1] == ':')
                out.port = parseIntText(authority.substr(close + 2), out.port);
            if (out.port < 0 || out.port > 65535) out.port = schemeDefaultPort;
        }
        else
        {
            size_t firstColon = authority.find(':');
            size_t lastColon = authority.rfind(':');
            if (firstColon != std::string::npos && firstColon == lastColon)
            {
                std::string portText = authority.substr(lastColon + 1);
                bool digits = !portText.empty();
                for (size_t i = 0; i < portText.size(); ++i)
                    if (!std::isdigit((unsigned char)portText[i])) { digits = false; break; }
                if (digits)
                {
                    int port = parseIntText(portText, out.port);
                    if (port > 0 && port <= 65535) { out.host = authority.substr(0, lastColon); out.port = port; }
                    else out.host = authority;
                }
                else out.host = authority;
            }
            else out.host = authority;
        }
        return !out.host.empty();
    }

    std::string buildUrl(const UrlParts& parts, bool includeScheme, bool includeUserInfo)
    {
        std::string url;
        if (includeScheme) url += parts.scheme + "://";
        if (includeUserInfo && !parts.userinfo.empty()) url += parts.userinfo + "@";
        url += parts.host;
        bool defaultPort = (parts.scheme == "https" && parts.port == 443) ||
                           (parts.scheme != "https" && parts.port == 80);
        if (parts.port > 0 && !defaultPort && (parts.scheme == "http" || parts.scheme == "https"))
            url += ":" + std::to_string(parts.port);
        else if (parts.port > 0 && parts.scheme != "http" && parts.scheme != "https")
            url += ":" + std::to_string(parts.port);
        url += parts.path.empty() ? "/" : parts.path;
        return url;
    }

    // ---------------------------------------------------------------------
    // Crypto / time helpers
    // ---------------------------------------------------------------------
    std::mutex g_rngMutex;
    std::mt19937_64& getRng()
    {
        static std::mt19937_64 rng((unsigned long long)std::chrono::high_resolution_clock::now()
                                       .time_since_epoch().count() ^
                                   (unsigned long long)std::random_device{}());
        return rng;
    }

    void randomBytes(unsigned char* out, size_t size)
    {
        std::lock_guard<std::mutex> lock(g_rngMutex);
        std::mt19937_64& rng = getRng();
        for (size_t i = 0; i < size; )
        {
            unsigned long long value = rng();
            size_t copy = std::min<size_t>(8, size - i);
            std::memcpy(out + i, &value, copy); i += copy;
        }
    }

    std::string randomHex(size_t bytes)
    {
        std::vector<unsigned char> buffer(bytes);
        if (bytes > 0) randomBytes(buffer.data(), bytes);
        static const char* hex = "0123456789abcdef";
        std::string out; out.reserve(bytes * 2);
        for (size_t i = 0; i < bytes; ++i)
        { out += hex[buffer[i] >> 4]; out += hex[buffer[i] & 0x0F]; }
        return out;
    }

    std::string toHex(const unsigned char* data, size_t size)
    {
        static const char* hex = "0123456789abcdef";
        std::string out; out.reserve(size * 2);
        for (size_t i = 0; i < size; ++i)
        { out += hex[data[i] >> 4]; out += hex[data[i] & 0x0F]; }
        return out;
    }

    std::string hashHex(const std::string& algorithm, const std::string& input)
    {
        std::string alg = toUpper(trim(algorithm));
        std::string normalized;
        for (size_t i = 0; i < alg.size(); ++i)
            if (alg[i] != '-') normalized += alg[i];
        if (normalized.empty() || normalized == "MD5")
        {
            char out[33] = {0};
            hv_md5_hex((unsigned char*)input.data(), (unsigned int)input.size(), out, sizeof(out));
            return out;
        }
        if (normalized == "SHA1" || normalized == "SHA")
        {
            char out[41] = {0};
            hv_sha1_hex((unsigned char*)input.data(), (unsigned int)input.size(), out, sizeof(out));
            return out;
        }
        if (normalized == "SHA256")
        {
            unsigned char digest[32] = {0};
            mbedtls_sha256((const unsigned char*)input.data(), input.size(), digest, 0);
            return toHex(digest, sizeof(digest));
        }
        return std::string();
    }

    time_t timegmPortable(struct tm* tmValue)
    {
#ifdef _WIN32
        return _mkgmtime(tmValue);
#else
        return timegm(tmValue);
#endif
    }

    std::string formatUtcIso(time_t value)
    {
        struct tm tmValue;
#ifdef _WIN32
        gmtime_s(&tmValue, &value);
#else
        gmtime_r(&value, &tmValue);
#endif
        char buffer[40];
        std::strftime(buffer, sizeof(buffer), "%Y-%m-%dT%H:%M:%SZ", &tmValue);
        return buffer;
    }

    std::string quoteDigestValue(const std::string& value)
    {
        std::string out;
        for (size_t i = 0; i < value.size(); ++i)
        {
            if (value[i] == '\\' || value[i] == '"') out += '\\';
            out += value[i];
        }
        return out;
    }

    std::map<std::string, std::string> parseAuthChallenges(const std::string& header, std::string& scheme)
    {
        scheme.clear();
        std::map<std::string, std::string> params;
        std::string lowered = toLower(header);
        size_t digestPos = lowered.find("digest ");
        if (lowered.compare(0, 7, "digest ") == 0) digestPos = 0;
        if (digestPos == std::string::npos)
        {
            size_t basicPos = lowered.find("basic");
            if (basicPos != std::string::npos)
            {
                scheme = "Basic";
                size_t i = basicPos + 5;
                while (i < header.size())
                {
                    while (i < header.size() && (header[i] == ',' || std::isspace((unsigned char)header[i]))) ++i;
                    size_t keyStart = i;
                    while (i < header.size() && (std::isalnum((unsigned char)header[i]) || header[i] == '-' ||
                                                 header[i] == '_')) ++i;
                    std::string key = toLower(header.substr(keyStart, i - keyStart));
                    while (i < header.size() && std::isspace((unsigned char)header[i])) ++i;
                    if (key.empty() || i >= header.size() || header[i] != '=') break;
                    ++i; while (i < header.size() && std::isspace((unsigned char)header[i])) ++i;
                    std::string value;
                    if (i < header.size() && header[i] == '"')
                    {
                        ++i;
                        while (i < header.size())
                        {
                            char c = header[i++];
                            if (c == '\\' && i < header.size()) value += header[i++];
                            else if (c == '"') break;
                            else value += c;
                        }
                    }
                    else
                    {
                        size_t vstart = i;
                        while (i < header.size() && header[i] != ',') ++i;
                        value = trim(header.substr(vstart, i - vstart));
                    }
                    params[key] = value;
                }
            }
            return params;
        }

        scheme = "Digest";
        size_t i = digestPos + 7;
        while (i < header.size())
        {
            while (i < header.size() && (header[i] == ',' || std::isspace((unsigned char)header[i]))) ++i;
            if (i >= header.size()) break;
            size_t keyStart = i;
            while (i < header.size() && (std::isalnum((unsigned char)header[i]) || header[i] == '-' ||
                                         header[i] == '_')) ++i;
            std::string key = toLower(header.substr(keyStart, i - keyStart));
            while (i < header.size() && std::isspace((unsigned char)header[i])) ++i;
            if (key.empty())
            {
                if (i < header.size()) ++i; else break;
                continue;
            }
            if (i >= header.size() || header[i] != '=')
            {
                if (key == "basic" || key == "bearer" || key == "negotiate" || key == "ntlm") break;
                continue;
            }
            ++i; while (i < header.size() && std::isspace((unsigned char)header[i])) ++i;
            std::string value;
            if (i < header.size() && header[i] == '"')
            {
                ++i;
                while (i < header.size())
                {
                    char c = header[i++];
                    if (c == '\\' && i < header.size()) value += header[i++];
                    else if (c == '"') break;
                    else value += c;
                }
            }
            else
            {
                size_t vstart = i;
                while (i < header.size() && header[i] != ',') ++i;
                value = trim(header.substr(vstart, i - vstart));
            }
            params[key] = value;
        }
        return params;
    }

    // ---------------------------------------------------------------------
    // XML builders for complex types
    // ---------------------------------------------------------------------
    std::string buildPanTilt(float x, float y)
    {
        return "<tt:PanTilt x=\"" + formatNumber(x) + "\" y=\"" + formatNumber(y) + "\"/>";
    }

    std::string buildZoom(float x)
    { return "<tt:Zoom x=\"" + formatNumber(x) + "\"/>"; }

    std::string buildPTZVector(float pan, float tilt, float zoom, bool includePanTilt, bool includeZoom)
    {
        std::string xml;
        if (includePanTilt) xml += buildPanTilt(pan, tilt);
        if (includeZoom) xml += buildZoom(zoom);
        return xml;
    }

    void parseRangeNode(XmlNode* parent, const char* name, OnvifFloatRange& range)
    {
        XmlNode* node = findChild(parent, name);
        if (!node) return;
        std::string minText = childText(node, "Min"), maxText = childText(node, "Max");
        if (minText.empty() && maxText.empty()) return;
        range.minValue = (float)parseDoubleText(minText, 0.0);
        range.maxValue = (float)parseDoubleText(maxText, 0.0);
        range.valid = true;
    }

    void parseModes(XmlNode* node, const std::vector<std::string>& names, std::vector<std::string>& out)
    {
        if (!node) return;
        for (XmlNode* child = node->first_node(); child; child = child->next_sibling())
        {
            if (child->type() != rapidxml::node_element) continue;
            std::string lname = localName(child->name());
            bool match = false;
            for (size_t i = 0; i < names.size(); ++i)
                if (iequals(lname, names[i])) { match = true; break; }
            if (match)
            {
                std::string value = nodeText(child);
                if (!value.empty() && std::find(out.begin(), out.end(), value) == out.end())
                    out.push_back(value);
            }
        }
    }

    OnvifVideoEncoderConfig parseVideoEncoderConfig(XmlNode* node)
    {
        OnvifVideoEncoderConfig cfg;
        if (!node) return cfg;
        cfg.token = attrText(node, "token");
        cfg.name = childText(node, "Name", NULL);
        if (cfg.name.empty()) cfg.name = descendantText(node, "Name");
        cfg.encoding = childText(node, "Encoding");
        if (cfg.encoding.empty()) cfg.encoding = descendantText(node, "Encoding");

        XmlNode* resolution = findChild(node, "Resolution");
        if (!resolution) resolution = findDescendant(node, "Resolution");
        if (resolution)
        {
            cfg.width = parseIntText(childText(resolution, "Width"), 0);
            cfg.height = parseIntText(childText(resolution, "Height"), 0);
        }
        cfg.quality = parseDoubleText(childText(node, "Quality"), 0.0);

        XmlNode* rateControl = findChild(node, "RateControl");
        if (!rateControl) rateControl = findDescendant(node, "RateControl");
        if (rateControl)
        {
            cfg.hasRateControl = true;
            cfg.frameRate = parseDoubleText(childText(rateControl, "FrameRateLimit"), 0.0);
            cfg.encodingInterval = parseIntText(childText(rateControl, "EncodingInterval"), 1);
            if (cfg.encodingInterval <= 0) cfg.encodingInterval = 1;
            cfg.bitrate = parseDoubleText(childText(rateControl, "BitrateLimit"), 0.0);
        }

        XmlNode* h264 = findChild(node, "H264");
        if (h264)
        {
            cfg.hasH264 = true;
            cfg.govLength = parseIntText(childText(h264, "GovLength"), 0);
            cfg.h264Profile = childText(h264, "H264Profile");
        }
        std::string govAttr = attrText(node, "GovLength");
        std::string profileAttr = attrText(node, "Profile");
        if (!govAttr.empty())
        {
            cfg.hasH264 = true; cfg.govLength = parseIntText(govAttr, cfg.govLength);
        }
        if (!profileAttr.empty())
        {
            cfg.hasH264 = true; cfg.h264Profile = profileAttr;
        }

        std::string sessionTimeout = childText(node, "SessionTimeout");
        if (!sessionTimeout.empty()) cfg.sessionTimeout = sessionTimeout;

        XmlNode* multicast = findChild(node, "Multicast");
        if (multicast)
        {
            cfg.hasMulticast = true;
            XmlNode* address = findChild(multicast, "Address");
            if (address)
            {
                cfg.multicastType = childText(address, "Type");
                cfg.multicastIPv4 = childText(address, "IPv4Address");
                cfg.multicastIPv6 = childText(address, "IPv6Address");
            }
            cfg.multicastPort = parseIntText(childText(multicast, "Port"), 0);
            cfg.multicastTTL = parseIntText(childText(multicast, "TTL"), 0);
            cfg.multicastAutoStart = parseBoolText(childText(multicast, "AutoStart"), false);
        }
        return cfg;
    }

    std::string serializeImagingSettings(const OnvifImagingSettings& s)
    {
        std::string xml;
        if (s.hasBacklightCompensation || s.hasBacklightLevel)
        {
            xml += "<tt:BacklightCompensation>";
            if (s.hasBacklightCompensation && !s.backlightMode.empty())
                xml += "<tt:Mode>" + escapeXml(s.backlightMode) + "</tt:Mode>";
            if (s.hasBacklightLevel)
                xml += "<tt:Level>" + formatNumber(s.backlightLevel) + "</tt:Level>";
            xml += "</tt:BacklightCompensation>";
        }
        if (s.hasBrightness)
            xml += "<tt:Brightness>" + formatNumber(s.brightness) + "</tt:Brightness>";
        if (s.hasColorSaturation)
            xml += "<tt:ColorSaturation>" + formatNumber(s.colorSaturation) + "</tt:ColorSaturation>";
        if (s.hasContrast)
            xml += "<tt:Contrast>" + formatNumber(s.contrast) + "</tt:Contrast>";
        if (s.hasExposure)
        {
            xml += "<tt:Exposure>";
            if (!s.exposureMode.empty()) xml += "<tt:Mode>" + escapeXml(s.exposureMode) + "</tt:Mode>";
            if (s.hasExposurePriority && !s.exposurePriority.empty())
                xml += "<tt:Priority>" + escapeXml(s.exposurePriority) + "</tt:Priority>";
            if (s.hasMinExposureTime)
                xml += "<tt:MinExposureTime>" + formatNumber(s.minExposureTime) + "</tt:MinExposureTime>";
            if (s.hasMaxExposureTime)
                xml += "<tt:MaxExposureTime>" + formatNumber(s.maxExposureTime) + "</tt:MaxExposureTime>";
            if (s.hasMinGain) xml += "<tt:MinGain>" + formatNumber(s.minGain) + "</tt:MinGain>";
            if (s.hasMaxGain) xml += "<tt:MaxGain>" + formatNumber(s.maxGain) + "</tt:MaxGain>";
            if (s.hasMinIris) xml += "<tt:MinIris>" + formatNumber(s.minIris) + "</tt:MinIris>";
            if (s.hasMaxIris) xml += "<tt:MaxIris>" + formatNumber(s.maxIris) + "</tt:MaxIris>";
            if (s.hasExposureTime)
                xml += "<tt:ExposureTime>" + formatNumber(s.exposureTime) + "</tt:ExposureTime>";
            if (s.hasGain) xml += "<tt:Gain>" + formatNumber(s.gain) + "</tt:Gain>";
            if (s.hasIris) xml += "<tt:Iris>" + formatNumber(s.iris) + "</tt:Iris>";
            xml += "</tt:Exposure>";
        }
        if (s.hasFocus)
        {
            xml += "<tt:Focus>";
            if (!s.autoFocusMode.empty())
                xml += "<tt:AutoFocusMode>" + escapeXml(s.autoFocusMode) + "</tt:AutoFocusMode>";
            if (s.hasDefaultSpeed)
                xml += "<tt:DefaultSpeed>" + formatNumber(s.defaultSpeed) + "</tt:DefaultSpeed>";
            if (s.hasNearLimit)
                xml += "<tt:NearLimit>" + formatNumber(s.nearLimit) + "</tt:NearLimit>";
            if (s.hasFarLimit)
                xml += "<tt:FarLimit>" + formatNumber(s.farLimit) + "</tt:FarLimit>";
            xml += "</tt:Focus>";
        }
        if (s.hasIrCutFilter && !s.irCutFilter.empty())
            xml += "<tt:IrCutFilter>" + escapeXml(s.irCutFilter) + "</tt:IrCutFilter>";
        if (s.hasSharpness)
            xml += "<tt:Sharpness>" + formatNumber(s.sharpness) + "</tt:Sharpness>";
        if (s.hasWideDynamicRange || s.hasWideDynamicLevel)
        {
            xml += "<tt:WideDynamicRange>";
            if (s.hasWideDynamicRange && !s.wideDynamicMode.empty())
                xml += "<tt:Mode>" + escapeXml(s.wideDynamicMode) + "</tt:Mode>";
            if (s.hasWideDynamicLevel)
                xml += "<tt:Level>" + formatNumber(s.wideDynamicLevel) + "</tt:Level>";
            xml += "</tt:WideDynamicRange>";
        }
        if (s.hasWhiteBalance || s.hasCrGain || s.hasCbGain)
        {
            xml += "<tt:WhiteBalance>";
            if (s.hasWhiteBalance && !s.whiteBalanceMode.empty())
                xml += "<tt:Mode>" + escapeXml(s.whiteBalanceMode) + "</tt:Mode>";
            if (s.hasCrGain) xml += "<tt:CrGain>" + formatNumber(s.crGain) + "</tt:CrGain>";
            if (s.hasCbGain) xml += "<tt:CbGain>" + formatNumber(s.cbGain) + "</tt:CbGain>";
            xml += "</tt:WhiteBalance>";
        }
        if (s.hasImageStabilization && !s.imageStabilizationMode.empty())
        {
            xml += "<tt:Extension><tt:ImageStabilization><tt:Mode>" +
                   escapeXml(s.imageStabilizationMode) + "</tt:Mode></tt:ImageStabilization></tt:Extension>";
        }
        return xml;
    }

    void parseImagingSettingsNode(XmlNode* root, OnvifImagingSettings& out)
    {
        out = OnvifImagingSettings();
        if (!root) return;
        XmlNode* bl = findChild(root, "BacklightCompensation");
        if (bl)
        {
            out.hasBacklightCompensation = true;
            out.backlightMode = childText(bl, "Mode");
            std::string level = childText(bl, "Level");
            if (!level.empty()) { out.hasBacklightLevel = true; out.backlightLevel = (float)parseDoubleText(level); }
        }
        std::string v;
        if ((v = childText(root, "Brightness")).size() > 0)
            { out.hasBrightness = true; out.brightness = (float)parseDoubleText(v); }
        if ((v = childText(root, "ColorSaturation")).size() > 0)
            { out.hasColorSaturation = true; out.colorSaturation = (float)parseDoubleText(v); }
        if ((v = childText(root, "Contrast")).size() > 0)
            { out.hasContrast = true; out.contrast = (float)parseDoubleText(v); }

        XmlNode* exposure = findChild(root, "Exposure");
        if (exposure)
        {
            out.hasExposure = true;
            out.exposureMode = childText(exposure, "Mode");
            std::string priority = childText(exposure, "Priority");
            if (!priority.empty()) { out.hasExposurePriority = true; out.exposurePriority = priority; }
            if ((v = childText(exposure, "MinExposureTime")).size() > 0)
                { out.hasMinExposureTime = true; out.minExposureTime = (float)parseDoubleText(v); }
            if ((v = childText(exposure, "MaxExposureTime")).size() > 0)
                { out.hasMaxExposureTime = true; out.maxExposureTime = (float)parseDoubleText(v); }
            if ((v = childText(exposure, "MinGain")).size() > 0)
                { out.hasMinGain = true; out.minGain = (float)parseDoubleText(v); }
            if ((v = childText(exposure, "MaxGain")).size() > 0)
                { out.hasMaxGain = true; out.maxGain = (float)parseDoubleText(v); }
            if ((v = childText(exposure, "MinIris")).size() > 0)
                { out.hasMinIris = true; out.minIris = (float)parseDoubleText(v); }
            if ((v = childText(exposure, "MaxIris")).size() > 0)
                { out.hasMaxIris = true; out.maxIris = (float)parseDoubleText(v); }
            if ((v = childText(exposure, "ExposureTime")).size() > 0)
                { out.hasExposureTime = true; out.exposureTime = (float)parseDoubleText(v); }
            if ((v = childText(exposure, "Gain")).size() > 0)
                { out.hasGain = true; out.gain = (float)parseDoubleText(v); }
            if ((v = childText(exposure, "Iris")).size() > 0)
                { out.hasIris = true; out.iris = (float)parseDoubleText(v); }
        }

        XmlNode* focus = findChild(root, "Focus");
        if (focus)
        {
            out.hasFocus = true;
            out.autoFocusMode = childText(focus, "AutoFocusMode");
            if ((v = childText(focus, "DefaultSpeed")).size() > 0)
                { out.hasDefaultSpeed = true; out.defaultSpeed = (float)parseDoubleText(v); }
            if ((v = childText(focus, "NearLimit")).size() > 0)
                { out.hasNearLimit = true; out.nearLimit = (float)parseDoubleText(v); }
            if ((v = childText(focus, "FarLimit")).size() > 0)
                { out.hasFarLimit = true; out.farLimit = (float)parseDoubleText(v); }
        }
        if ((v = childText(root, "IrCutFilter")).size() > 0)
            { out.hasIrCutFilter = true; out.irCutFilter = v; }
        if ((v = childText(root, "Sharpness")).size() > 0)
            { out.hasSharpness = true; out.sharpness = (float)parseDoubleText(v); }
        XmlNode* wdr = findChild(root, "WideDynamicRange");
        if (wdr)
        {
            out.hasWideDynamicRange = true;
            out.wideDynamicMode = childText(wdr, "Mode");
            if ((v = childText(wdr, "Level")).size() > 0)
                { out.hasWideDynamicLevel = true; out.wideDynamicLevel = (float)parseDoubleText(v); }
        }
        XmlNode* wb = findChild(root, "WhiteBalance");
        if (wb)
        {
            out.hasWhiteBalance = true;
            out.whiteBalanceMode = childText(wb, "Mode");
            if ((v = childText(wb, "CrGain")).size() > 0)
                { out.hasCrGain = true; out.crGain = (float)parseDoubleText(v); }
            if ((v = childText(wb, "CbGain")).size() > 0)
                { out.hasCbGain = true; out.cbGain = (float)parseDoubleText(v); }
        }
        XmlNode* extension = findChild(root, "Extension");
        if (extension)
        {
            XmlNode* stabilization = findChild(extension, "ImageStabilization");
            if (!stabilization) stabilization = findDescendant(extension, "ImageStabilization");
            if (stabilization)
            {
                out.hasImageStabilization = true;
                out.imageStabilizationMode = childText(stabilization, "Mode");
            }
        }
    }

    OnvifProfileInfo parseProfileMedia1(XmlNode* node)
    {
        OnvifProfileInfo info;
        if (!node) return info;
        info.token = attrText(node, "token");
        info.name = childText(node, "Name");
        if (info.name.empty()) info.name = descendantText(node, "Name");

        XmlNode* vsc = findChild(node, "VideoSourceConfiguration");
        if (vsc)
        {
            info.videoSourceConfigToken = attrText(vsc, "token");
            info.videoSourceToken = childText(vsc, "SourceToken");
            if (info.videoSourceToken.empty()) info.videoSourceToken = descendantText(vsc, "SourceToken");
        }
        XmlNode* vec = findChild(node, "VideoEncoderConfiguration");
        if (vec)
        {
            info.hasEncoder = true;
            OnvifVideoEncoderConfig cfg = parseVideoEncoderConfig(vec);
            info.encoderToken = cfg.token; info.encoding = cfg.encoding;
            info.width = cfg.width; info.height = cfg.height;
            info.frameRate = cfg.frameRate; info.bitrate = cfg.bitrate; info.quality = cfg.quality;
        }
        XmlNode* ptz = findChild(node, "PTZConfiguration");
        if (ptz)
        {
            info.hasPtz = true;
            info.ptzConfigToken = attrText(ptz, "token");
            info.ptzNodeToken = childText(ptz, "NodeToken");
            if (info.ptzNodeToken.empty()) info.ptzNodeToken = descendantText(ptz, "NodeToken");
        }
        return info;
    }

    OnvifProfileInfo parseProfileMedia2(XmlNode* node)
    {
        OnvifProfileInfo info;
        if (!node) return info;
        info.token = attrText(node, "token");
        info.name = childText(node, "Name");
        if (info.name.empty()) info.name = descendantText(node, "Name");

        XmlNode* configs = findChild(node, "Configurations");
        if (!configs) configs = node;
        XmlNode* vsc = findChild(configs, "VideoSource");
        if (!vsc) vsc = findChild(configs, "VideoSourceConfiguration");
        if (vsc)
        {
            info.videoSourceConfigToken = attrText(vsc, "token");
            info.videoSourceToken = childText(vsc, "SourceToken");
            if (info.videoSourceToken.empty()) info.videoSourceToken = descendantText(vsc, "SourceToken");
        }
        XmlNode* vec = findChild(configs, "VideoEncoder");
        if (!vec) vec = findChild(configs, "VideoEncoder2Configuration");
        if (vec)
        {
            info.hasEncoder = true;
            OnvifVideoEncoderConfig cfg = parseVideoEncoderConfig(vec);
            info.encoderToken = cfg.token; info.encoding = cfg.encoding;
            info.width = cfg.width; info.height = cfg.height;
            info.frameRate = cfg.frameRate; info.bitrate = cfg.bitrate; info.quality = cfg.quality;
        }
        XmlNode* ptz = findChild(configs, "PTZ");
        if (ptz)
        {
            info.hasPtz = true;
            info.ptzConfigToken = attrText(ptz, "token");
            info.ptzNodeToken = childText(ptz, "PTZNodeToken");
            if (info.ptzNodeToken.empty()) info.ptzNodeToken = descendantText(ptz, "NodeToken");
        }
        return info;
    }
}

// =========================================================================
// OnvifClient
// =========================================================================
OnvifClient::OnvifClient()
:   _devicePort(80), _timeoutSeconds(10), _useWSSecurity(true), _preserveAddress(false),
    _connected(false), _useMedia2(false), _timeShiftSeconds(0), _activeProfile(-1)
{
}

OnvifClient::~OnvifClient()
{ disconnect(); }

void OnvifClient::setDeviceAddress(const std::string& addressOrUrl)
{ _inputAddress = trim(addressOrUrl); }

void OnvifClient::setUsername(const std::string& user) { _username = user; }
void OnvifClient::setPassword(const std::string& pass) { _password = pass; }
void OnvifClient::setUseWSSecurity(bool enable) { _useWSSecurity = enable; }
void OnvifClient::setPreserveAddress(bool enable) { _preserveAddress = enable; }
void OnvifClient::setTimeoutSeconds(int seconds) { _timeoutSeconds = std::max(1, seconds); }
void OnvifClient::setPreferredProfile(const std::string& tokenOrName) { _preferredProfile = tokenOrName; }
void OnvifClient::setFixedStreamUri(const std::string& uri) { _fixedStreamUri = uri; }
void OnvifClient::setFixedSnapshotUri(const std::string& uri) { _fixedSnapshotUri = uri; }

void OnvifClient::disconnect()
{
    _connected = false;
    _services.clear();
    _profiles.clear();
    _activeProfile = -1;
    _useMedia2 = false;
    _deviceInfo = OnvifDeviceInfo();
    _digest = DigestChallenge();
}

bool OnvifClient::hasService(const std::string& serviceKey) const
{ return _services.find(serviceKey) != _services.end(); }

const OnvifProfileInfo* OnvifClient::getActiveProfile() const
{
    if (_activeProfile < 0 || _activeProfile >= (int)_profiles.size()) return NULL;
    return &_profiles[(size_t)_activeProfile];
}

const std::string& OnvifClient::getActiveProfileToken() const
{
    static const std::string empty;
    const OnvifProfileInfo* profile = getActiveProfile();
    return profile ? profile->token : empty;
}

const std::string& OnvifClient::getVideoSourceToken() const
{
    static const std::string empty;
    const OnvifProfileInfo* profile = getActiveProfile();
    return profile ? profile->videoSourceToken : empty;
}

bool OnvifClient::selectProfile(const std::string& tokenOrName, std::string* error)
{
    if (_profiles.empty()) { setError(error, "No media profiles available"); return false; }
    std::string key = trim(tokenOrName);
    if (key.empty()) return true;

    // Numeric index first if it is a pure number and no token matches
    for (size_t i = 0; i < _profiles.size(); ++i)
    {
        if (_profiles[i].token == key || _profiles[i].name == key)
        { _activeProfile = (int)i; return true; }
    }
    for (size_t i = 0; i < _profiles.size(); ++i)
    {
        if (iequals(_profiles[i].name, key) || iequals(_profiles[i].token, key))
        { _activeProfile = (int)i; return true; }
    }
    bool digits = !key.empty();
    for (size_t i = 0; i < key.size(); ++i)
        if (!std::isdigit((unsigned char)key[i])) { digits = false; break; }
    if (digits)
    {
        int index = parseIntText(key, -1);
        if (index >= 0 && index < (int)_profiles.size())
        { _activeProfile = index; return true; }
    }
    setError(error, "Profile not found: " + tokenOrName); return false;
}

std::string OnvifClient::guessServiceUrl(const std::string& serviceName) const
{
    if (_deviceScheme.empty() || _deviceHost.empty()) return std::string();
    UrlParts base;
    base.scheme = _deviceScheme; base.host = _deviceHost; base.port = _devicePort;
    base.path = _deviceUrl.empty() ? "/onvif/device_service" : _deviceUrl;
    // _deviceUrl is a full URL; parse it to retrieve its path
    UrlParts deviceParts;
    if (parseUrl(_deviceUrl, deviceParts)) base = deviceParts;
    const std::string suffix = "device_service";
    std::string path = base.path;
    size_t pos = path.rfind(suffix);
    if (pos != std::string::npos && pos + suffix.size() == path.size())
        path = path.substr(0, pos) + serviceName + "_service";
    else
    {
        if (!path.empty() && path[path.size() - 1] != '/') path += "/";
        path += "onvif/" + serviceName + "_service";
    }
    base.path = path;
    return buildUrl(base, true, false);
}

std::string OnvifClient::getServiceUrl(const std::string& serviceKey) const
{
    std::map<std::string, std::string>::const_iterator itr = _services.find(serviceKey);
    if (itr != _services.end() && !itr->second.empty()) return itr->second;
    if (serviceKey == "device") return _deviceUrl;
    std::string serviceName = serviceKey;
    if (serviceKey == "media2") serviceName = "media2";
    else if (serviceKey == "ptz") serviceName = "ptz";
    else if (serviceKey == "imaging") serviceName = "imaging";
    else if (serviceKey == "media") serviceName = "media";
    else return std::string();
    return guessServiceUrl(serviceName);
}

void OnvifClient::applyPreserveAddress(std::string& url) const
{
    if (!_preserveAddress || _deviceHost.empty()) return;
    UrlParts parts;
    if (!parseUrl(url, parts)) return;
    // Keep scheme and port of media URIs: e.g. an RTSP URL must not become the HTTP SOAP port.
    parts.host = _deviceHost;
    parts.userinfo.clear();
    url = buildUrl(parts, true, false);
}

std::string OnvifClient::rewriteHost(const std::string& url, const std::string& host, int port,
                                     bool useDeviceScheme) const
{
    UrlParts parts;
    if (!parseUrl(url, parts)) return url;
    if (useDeviceScheme && !_deviceScheme.empty()) parts.scheme = _deviceScheme;
    parts.host = host;
    if (port > 0) parts.port = port;
    parts.userinfo.clear();
    return buildUrl(parts, true, false);
}

std::string OnvifClient::buildAuthorization(const std::string& method, const std::string& path)
{
    if (!_digest.valid || _username.empty()) return std::string();
    if (_digest.scheme == "Basic")
    {
        std::string raw = _username + ":" + _password;
        return "Basic " + hv::Base64Encode((const unsigned char*)raw.data(), (unsigned int)raw.size());
    }
    if (_digest.scheme != "Digest") return std::string();
    std::string hashAlg = _digest.algorithm.empty() ? "MD5" : _digest.algorithm;
    std::string ha1 = hashHex(hashAlg, _username + ":" + _digest.realm + ":" + _password);
    std::string ha2 = hashHex(hashAlg, method + ":" + path);
    if (ha1.empty() || ha2.empty()) return std::string();

    std::string qop = toLower(trim(_digest.qop));
    bool useQop = false;
    if (!qop.empty())
    {
        if (qop.find("auth") != std::string::npos) { qop = "auth"; useQop = true; }
    }
    std::string nc, cnonce;
    if (useQop)
    {
        ++_digest.nc;
        if (_digest.nc > 99999999u) _digest.nc = 1;
        char buffer[16]; std::snprintf(buffer, sizeof(buffer), "%08x", _digest.nc);
        nc = buffer; cnonce = randomHex(8);
    }
    std::string response;
    if (useQop)
        response = hashHex(hashAlg, ha1 + ":" + _digest.nonce + ":" + nc + ":" +
                                     cnonce + ":" + qop + ":" + ha2);
    else
        response = hashHex(hashAlg, ha1 + ":" + _digest.nonce + ":" + ha2);
    if (response.empty()) return std::string();

    std::string auth = "Digest username=\"" + quoteDigestValue(_username) +
                       "\", realm=\"" + quoteDigestValue(_digest.realm) +
                       "\", nonce=\"" + quoteDigestValue(_digest.nonce) +
                       "\", uri=\"" + quoteDigestValue(path) + "\"";
    if (!_digest.algorithm.empty()) auth += ", algorithm=" + _digest.algorithm;
    if (useQop)
        auth += ", qop=" + qop + ", nc=" + nc + ", cnonce=\"" + cnonce + "\"";
    auth += ", response=\"" + response + "\"";
    if (!_digest.opaque.empty()) auth += ", opaque=\"" + quoteDigestValue(_digest.opaque) + "\"";
    return auth;
}

bool OnvifClient::sendHttpOnce(HttpMethod method, const std::string& url,
                               const std::map<std::string, std::string>& headers,
                               const std::string& body, HttpResponseData& response, std::string* error)
{
    HttpRequest request;
    request.method = (method == HttpGet) ? HTTP_GET : HTTP_POST;
    request.url = url;
    for (std::map<std::string, std::string>::const_iterator itr = headers.begin();
         itr != headers.end(); ++itr)
        request.headers[itr->first.c_str()] = itr->second;
    if (method == HttpPost) request.body = body;
    request.timeout = (unsigned short)std::max(1, _timeoutSeconds);
    request.connect_timeout = (unsigned short)std::max(1, std::min(_timeoutSeconds, 5));

    HttpResponse resp;
    int result = http_client_send(&request, &resp);
    if (result != 0)
    {
        if (error)
            *error = std::string("HTTP request failed: ") + http_client_strerror(result) +
                     " (" + std::to_string(result) + ")";
        return false;
    }
    response.statusCode = (int)resp.status_code;
    response.body = resp.body;
    response.contentType = resp.GetHeader("Content-Type");
    response.wwwAuthenticate = resp.GetHeader("WWW-Authenticate");
    return true;
}

bool OnvifClient::httpRequest(HttpMethod method, const std::string& url,
                              const std::map<std::string, std::string>& headers,
                              const std::string& body, HttpResponseData& response, std::string* error)
{
    std::lock_guard<std::mutex> lock(_requestMutex);
    std::string currentUrl = url;
    if (_preserveAddress) applyPreserveAddress(currentUrl);
    bool rewroteHost = false;
    std::string lastError;
    const std::string methodName = (method == HttpGet) ? "GET" : "POST";

    for (int attempt = 0; attempt < 5; ++attempt)
    {
        UrlParts parts;
        if (!parseUrl(currentUrl, parts))
        {
            setError(error, "Invalid URL: " + currentUrl); return false;
        }
        std::string path = parts.path.empty() ? "/" : parts.path;
        std::map<std::string, std::string> reqHeaders = headers;
        if (!_username.empty() && _digest.valid)
        {
            std::string authorization = buildAuthorization(methodName, path);
            if (!authorization.empty()) reqHeaders["Authorization"] = authorization;
        }

        HttpResponseData resp; std::string sendError;
        if (!sendHttpOnce(method, currentUrl, reqHeaders, body, resp, &sendError))
        {
            if (!rewroteHost && !_deviceHost.empty() &&
                (!iequals(parts.host, _deviceHost) || parts.port != _devicePort))
            {
                currentUrl = rewriteHost(currentUrl, _deviceHost, _devicePort, false);
                rewroteHost = true; lastError = sendError; continue;
            }
            setError(error, sendError); return false;
        }

        if (resp.statusCode == 401 && !_username.empty())
        {
            std::string scheme;
            std::map<std::string, std::string> params =
                parseAuthChallenges(resp.wwwAuthenticate, scheme);
            if (!scheme.empty())
            {
                DigestChallenge challenge;
                challenge.valid = true; challenge.scheme = scheme;
                challenge.realm = params.count("realm") ? params["realm"] : std::string();
                challenge.nonce = params.count("nonce") ? params["nonce"] : std::string();
                challenge.qop = params.count("qop") ? params["qop"] : std::string();
                challenge.opaque = params.count("opaque") ? params["opaque"] : std::string();
                challenge.algorithm = params.count("algorithm") ? params["algorithm"] : std::string();
                if (scheme == "Digest" && (challenge.realm.empty() || challenge.nonce.empty()))
                {
                    setError(error, "Invalid Digest authentication challenge"); return false;
                }
                _digest = challenge;
                // Reject unsupported digest algorithms before wasting another request
                if (scheme == "Digest")
                {
                    std::string alg = toUpper(trim(_digest.algorithm));
                    std::string normalized;
                    for (size_t i = 0; i < alg.size(); ++i)
                        if (alg[i] != '-') normalized += alg[i];
                    if (!normalized.empty() && normalized != "MD5" && normalized != "SHA1" &&
                        normalized != "SHA256")
                    { setError(error, "Unsupported Digest algorithm: " + _digest.algorithm); return false; }
                }
                continue;
            }
        }
        response = resp;
        return true;
    }
    setError(error, lastError.empty() ? "HTTP authentication failed" : lastError);
    return false;
}

std::string OnvifClient::makeSecurityHeader() const
{
    if (!_useWSSecurity || _username.empty()) return std::string();
    unsigned char nonce[16];
    randomBytes(nonce, sizeof(nonce));
    std::string nonceBase64 = hv::Base64Encode(nonce, (unsigned int)sizeof(nonce));
    std::string created = formatUtcIso(time(NULL) + _timeShiftSeconds);
    std::string input((const char*)nonce, sizeof(nonce));
    input += created; input += _password;
    unsigned char digest[20] = {0};
    hv_sha1((unsigned char*)input.data(), (uint32_t)input.size(), digest);
    std::string digestBase64 = hv::Base64Encode(digest, (unsigned int)sizeof(digest));

    std::ostringstream os;
    os << "<wsse:Security s:mustUnderstand=\"1\" xmlns:wsse=\"" << kNsWsse
       << "\" xmlns:wsu=\"" << kNsWsu << "\">"
       << "<wsse:UsernameToken>"
       << "<wsse:Username>" << escapeXml(_username) << "</wsse:Username>"
       << "<wsse:Password Type=\"http://docs.oasis-open.org/wss/2004/01/oasis-200401-wss-username-token-profile-1.0#PasswordDigest\">"
       << digestBase64 << "</wsse:Password>"
       << "<wsse:Nonce EncodingType=\"http://docs.oasis-open.org/wss/2004/01/oasis-200401-wss-soap-message-security-1.0#Base64Binary\">"
       << nonceBase64 << "</wsse:Nonce>"
       << "<wsu:Created>" << created << "</wsu:Created>"
       << "</wsse:UsernameToken></wsse:Security>";
    return os.str();
}

std::string OnvifClient::buildSoapEnvelope(const std::string& namespaceUri, const std::string& prefix,
                                           const std::string& operation, const std::string& innerXml,
                                           bool includeSecurity) const
{
    std::string header = includeSecurity ? makeSecurityHeader() : std::string();
    std::string opTag = prefix + ":" + operation;
    std::string body = innerXml.empty() ? ("<" + opTag + "/>")
                                        : ("<" + opTag + ">" + innerXml + "</" + opTag + ">");
    std::ostringstream os;
    os << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>"
       << "<s:Envelope xmlns:s=\"" << kNsSoap << "\""
       << " xmlns:a=\"http://www.w3.org/2005/08/addressing\""
       << " xmlns:tds=\"" << kNsDevice << "\""
       << " xmlns:trt=\"" << kNsMedia << "\""
       << " xmlns:tr2=\"" << kNsMedia2 << "\""
       << " xmlns:tptz=\"" << kNsPTZ << "\""
       << " xmlns:timg=\"" << kNsImaging << "\""
       << " xmlns:tt=\"" << kNsSchema << "\">"
       << "<s:Header>" << header << "</s:Header>"
       << "<s:Body>" << body << "</s:Body></s:Envelope>";
    return os.str();
}

bool OnvifClient::postSoap(const std::string& serviceKey, const std::string& namespaceUri,
                           const std::string& prefix, const std::string& operation,
                           const std::string& innerXml, std::string& responseXml,
                           std::string* error, bool includeSecurity)
{
    std::string url = getServiceUrl(serviceKey);
    if (url.empty())
    { setError(error, "ONVIF service endpoint not available: " + serviceKey); return false; }

    std::string envelope = buildSoapEnvelope(namespaceUri, prefix, operation, innerXml, includeSecurity);
    std::string action = namespaceUri + "/" + operation;
    std::map<std::string, std::string> headers;
    headers["Content-Type"] = "application/soap+xml; charset=utf-8; action=\"" + action + "\"";
    headers["SOAPAction"] = "\"" + action + "\"";
    headers["Accept"] = "application/soap+xml, text/xml, */*";

    HttpResponseData response; std::string httpError;
    if (!httpRequest(HttpPost, url, headers, envelope, response, &httpError))
    { setError(error, httpError); return false; }

    if (response.statusCode < 200 || response.statusCode >= 300)
    {
        if (!containsI(response.body, "Envelope") && !containsI(response.body, "Fault"))
        {
            std::string snippet = trim(response.body.substr(0, 160));
            std::string message = "HTTP " + std::to_string(response.statusCode);
            if (!snippet.empty()) message += ": " + snippet;
            setError(error, message); return false;
        }
    }
    if (response.body.empty())
    {
        setError(error, "Empty SOAP response (HTTP " + std::to_string(response.statusCode) + ")");
        return false;
    }
    responseXml = response.body;
    return true;
}

bool OnvifClient::parseServicesResponse(const std::string& xml, bool& foundAny, std::string* error)
{
    foundAny = false;
    SoapDocument soap; std::string parseError;
    if (!parseSoapResponse(xml, soap, &parseError)) { setError(error, parseError); return false; }
    std::vector<XmlNode*> services = findChildren(soap.body, "Service");
    for (size_t i = 0; i < services.size(); ++i)
    {
        std::string ns = childText(services[i], "Namespace");
        std::string xaddr = childText(services[i], "XAddr");
        if (ns.empty() || xaddr.empty()) continue;
        std::string key; std::string lowerNs = toLower(ns);
        if (lowerNs.find("ver10/device") != std::string::npos) key = "device";
        else if (lowerNs.find("ver20/media") != std::string::npos) key = "media2";
        else if (lowerNs.find("ver10/media") != std::string::npos) key = "media";
        else if (lowerNs.find("/ptz/") != std::string::npos) key = "ptz";
        else if (lowerNs.find("/imaging/") != std::string::npos) key = "imaging";
        else continue;
        normalizeEndpoint(xaddr);
        if (!xaddr.empty()) { _services[key] = xaddr; foundAny = true; }
    }
    return !foundAny ? false : true;
}

bool OnvifClient::parseCapabilitiesResponse(const std::string& xml, bool& foundAny, std::string* error)
{
    foundAny = false;
    SoapDocument soap; std::string parseError;
    if (!parseSoapResponse(xml, soap, &parseError)) { setError(error, parseError); return false; }
    XmlNode* caps = findChild(soap.body, "Capabilities");
    if (!caps) { setError(error, "Invalid GetCapabilities response"); return false; }

    // Walk direct children and one level of Extension
    for (int pass = 0; pass < 2; ++pass)
    {
        XmlNode* parent = caps;
        if (pass == 1)
        {
            parent = findChild(caps, "Extension");
            if (!parent) break;
        }
        for (XmlNode* child = parent->first_node(); child; child = child->next_sibling())
        {
            if (child->type() != rapidxml::node_element) continue;
            std::string lname = toLower(localName(child->name()));
            std::string key;
            if (lname == "device") key = "device";
            else if (lname == "media") key = "media";
            else if (lname == "media2") key = "media2";
            else if (lname == "ptz") key = "ptz";
            else if (lname == "imaging") key = "imaging";
            else continue;
            std::string xaddr = childText(child, "XAddr");
            if (xaddr.empty()) xaddr = descendantText(child, "XAddr");
            if (xaddr.empty()) continue;
            normalizeEndpoint(xaddr);
            if (!xaddr.empty()) { _services[key] = xaddr; foundAny = true; }
        }
    }
    return foundAny;
}

bool OnvifClient::tryDiscoverServices(const std::string& deviceServiceUrl, std::string* error)
{
    bool foundAny = false; std::string lastError;
    std::string xml, soapError;
    if (postSoap("device", kNsDevice, "tds", "GetServices",
                 "<tds:IncludeCapability>false</tds:IncludeCapability>", xml, &soapError, true))
    {
        if (parseServicesResponse(xml, foundAny, &lastError) && foundAny) return true;
    }
    else lastError = soapError;

    xml.clear(); soapError.clear();
    if (postSoap("device", kNsDevice, "tds", "GetCapabilities",
                 "<tds:Category>All</tds:Category>", xml, &soapError, true))
    {
        bool found2 = false; std::string parseError;
        if (parseCapabilitiesResponse(xml, found2, &parseError) && found2) return true;
        if (lastError.empty()) lastError = parseError;
    }
    else if (lastError.empty()) lastError = soapError;

    if (error) *error = lastError.empty() ? "ONVIF service discovery failed" : lastError;
    return false;
}

void OnvifClient::normalizeEndpoint(std::string& url) const
{
    url = trim(url);
    if (url.empty()) return;
    if (url[0] == '/')
    {
        UrlParts base; base.scheme = _deviceScheme.empty() ? "http" : _deviceScheme;
        base.host = _deviceHost; base.port = _devicePort; base.path = url;
        url = buildUrl(base, true, false);
    }
    else if (url.find("://") == std::string::npos)
        url = std::string(_deviceScheme.empty() ? "http" : _deviceScheme) + "://" + url;
    if (_preserveAddress && !_deviceHost.empty())
        url = rewriteHost(url, _deviceHost, _devicePort, true);
}

bool OnvifClient::getDeviceInformation(std::string* error)
{
    std::string xml, soapError;
    if (!postSoap("device", kNsDevice, "tds", "GetDeviceInformation", "", xml, &soapError, true))
    { setError(error, soapError); return false; }
    SoapDocument soap; std::string parseError;
    if (!parseSoapResponse(xml, soap, &parseError)) { setError(error, parseError); return false; }
    _deviceInfo.manufacturer = childText(soap.body, "Manufacturer");
    _deviceInfo.model = childText(soap.body, "Model");
    _deviceInfo.firmwareVersion = childText(soap.body, "FirmwareVersion");
    _deviceInfo.serialNumber = childText(soap.body, "SerialNumber");
    _deviceInfo.hardwareId = childText(soap.body, "HardwareId");
    return true;
}

bool OnvifClient::loadProfilesMedia1(std::string* error)
{
    std::string xml, soapError;
    if (!postSoap("media", kNsMedia, "trt", "GetProfiles", "", xml, &soapError, true))
    { setError(error, soapError); return false; }
    SoapDocument soap; std::string parseError;
    if (!parseSoapResponse(xml, soap, &parseError)) { setError(error, parseError); return false; }

    std::vector<OnvifProfileInfo> profiles;
    std::vector<XmlNode*> nodes = findChildren(soap.body, "Profiles");
    if (nodes.empty()) nodes = findChildren(soap.body, "Profile");
    for (size_t i = 0; i < nodes.size(); ++i)
    {
        OnvifProfileInfo info = parseProfileMedia1(nodes[i]);
        if (!info.token.empty()) profiles.push_back(info);
    }
    if (profiles.empty()) { setError(error, "No profiles returned by Media.GetProfiles"); return false; }

    // Fill in missing physical video source tokens via GetVideoSources
    bool needSources = false;
    for (size_t i = 0; i < profiles.size(); ++i)
        if (profiles[i].videoSourceToken.empty()) { needSources = true; break; }
    if (needSources)
    {
        std::string srcXml, srcErr;
        if (postSoap("media", kNsMedia, "trt", "GetVideoSources", "", srcXml, &srcErr, true))
        {
            SoapDocument srcSoap;
            if (parseSoapResponse(srcXml, srcSoap, NULL))
            {
                std::string token;
                std::vector<XmlNode*> sources = findChildren(srcSoap.body, "VideoSources");
                if (sources.empty()) sources = findChildren(srcSoap.body, "VideoSource");
                for (size_t i = 0; i < sources.size(); ++i)
                {
                    token = attrText(sources[i], "token"); if (!token.empty()) break;
                }
                if (!token.empty())
                    for (size_t i = 0; i < profiles.size(); ++i)
                        if (profiles[i].videoSourceToken.empty()) profiles[i].videoSourceToken = token;
            }
        }
    }
    _profiles = profiles; _useMedia2 = false; return true;
}

bool OnvifClient::loadProfilesMedia2(std::string* error)
{
    std::string xml, soapError;
    if (!postSoap("media2", kNsMedia2, "tr2", "GetProfiles",
                  "<tr2:Type>All</tr2:Type>", xml, &soapError, true))
    { setError(error, soapError); return false; }
    SoapDocument soap; std::string parseError;
    if (!parseSoapResponse(xml, soap, &parseError)) { setError(error, parseError); return false; }

    std::vector<OnvifProfileInfo> profiles;
    std::vector<XmlNode*> nodes = findChildren(soap.body, "Profiles");
    if (nodes.empty()) nodes = findChildren(soap.body, "Profile");
    for (size_t i = 0; i < nodes.size(); ++i)
    {
        OnvifProfileInfo info = parseProfileMedia2(nodes[i]);
        if (!info.token.empty()) profiles.push_back(info);
    }
    if (profiles.empty()) { setError(error, "No profiles returned by Media2.GetProfiles"); return false; }
    _profiles = profiles; _useMedia2 = true; return true;
}

bool OnvifClient::loadProfiles(std::string* error)
{
    _profiles.clear(); _useMedia2 = false;
    std::string media1Error, media2Error;
    if (loadProfilesMedia1(&media1Error)) return true;
    if (loadProfilesMedia2(&media2Error)) return true;
    if (media2Error.empty()) media2Error = "Media2 service not available";
    setError(error, "Failed to load media profiles: " + media1Error + " / " + media2Error);
    return false;
}

bool OnvifClient::refreshProfiles(std::string* error)
{
    std::string activeToken = getActiveProfileToken();
    if (!loadProfiles(error)) return false;
    if (!activeToken.empty())
    {
        std::string ignored;
        if (!selectProfile(activeToken, &ignored)) _activeProfile = _profiles.empty() ? -1 : 0;
    }
    else _activeProfile = _profiles.empty() ? -1 : 0;
    return true;
}

bool OnvifClient::connect(std::string* error)
{
    {
        std::lock_guard<std::mutex> lock(_requestMutex);
        _connected = false;
        _services.clear(); _profiles.clear(); _activeProfile = -1;
        _useMedia2 = false; _deviceInfo = OnvifDeviceInfo();
        _digest = DigestChallenge(); _timeShiftSeconds = 0;
    }

    std::string input = trim(_inputAddress);
    if (input.empty())
    { setError(error, "No ONVIF device address specified"); return false; }

    std::string candidate = input;
    if (candidate.find("://") == std::string::npos) candidate = "http://" + candidate;
    UrlParts base;
    if (!parseUrl(candidate, base))
    { setError(error, "Invalid ONVIF device address: " + input); return false; }
    if (base.path.empty() || base.path == "/") base.path = "/onvif/device_service";
    if (!base.userinfo.empty() && _username.empty())
    {
        size_t colon = base.userinfo.find(':');
        if (colon == std::string::npos) _username = base.userinfo;
        else { _username = base.userinfo.substr(0, colon); _password = base.userinfo.substr(colon + 1); }
    }

    _deviceScheme = base.scheme.empty() ? "http" : base.scheme;
    _deviceHost = base.host; _devicePort = base.port;
    _deviceUrl = buildUrl(base, true, false);
    _services["device"] = _deviceUrl;

    // Synchronize time for WS-Security if the camera allows it anonymously.
    {
        std::string timeXml, timeError;
        bool gotTime = postSoap("device", kNsDevice, "tds", "GetSystemDateAndTime", "",
                                timeXml, &timeError, false);
        if (!gotTime && !_username.empty())
            gotTime = postSoap("device", kNsDevice, "tds", "GetSystemDateAndTime", "",
                               timeXml, &timeError, true);
        if (gotTime)
        {
            SoapDocument soap;
            if (parseSoapResponse(timeXml, soap, NULL))
            {
                XmlNode* utc = findDescendant(soap.body, "UTCDateTime");
                if (utc)
                {
                    XmlNode* date = findChild(utc, "Date");
                    XmlNode* timeNode = findChild(utc, "Time");
                    int year = parseIntText(date ? childText(date, "Year") : "", 0);
                    int month = parseIntText(date ? childText(date, "Month") : "", 0);
                    int day = parseIntText(date ? childText(date, "Day") : "", 0);
                    int hour = parseIntText(timeNode ? childText(timeNode, "Hour") : "", 0);
                    int minute = parseIntText(timeNode ? childText(timeNode, "Minute") : "", 0);
                    int second = parseIntText(timeNode ? childText(timeNode, "Second") : "", 0);
                    if (year > 1970 && month >= 1 && month <= 12 && day >= 1 && day <= 31)
                    {
                        struct tm tmValue; std::memset(&tmValue, 0, sizeof(tmValue));
                        tmValue.tm_year = year - 1900; tmValue.tm_mon = month - 1; tmValue.tm_mday = day;
                        tmValue.tm_hour = hour; tmValue.tm_min = minute; tmValue.tm_sec = second;
                        time_t deviceTime = timegmPortable(&tmValue);
                        _timeShiftSeconds = (long long)(deviceTime - time(NULL));
                    }
                }
            }
        }
    }

    std::string discoveryError;
    bool discovered = tryDiscoverServices(_deviceUrl, &discoveryError);
    if (!discovered)
        OSG_INFO << "[OnvifClient] Service discovery incomplete: " << discoveryError
                 << "; falling back to guessed endpoints" << std::endl;

    std::string infoError;
    if (!getDeviceInformation(&infoError))
    {
        if (!discovered)
        { setError(error, "ONVIF device unreachable or rejected request: " + infoError); return false; }
        OSG_WARN << "[OnvifClient] GetDeviceInformation failed: " << infoError << std::endl;
    }

    if (!loadProfiles(error)) return false;
    if (!_preferredProfile.empty())
    {
        if (!selectProfile(_preferredProfile, error)) return false;
    }
    else _activeProfile = _profiles.empty() ? -1 : 0;

    _connected = true;
    if (error) error->clear();
    return true;
}

// -------------------------------------------------------------------------
// Media services
// -------------------------------------------------------------------------
bool OnvifClient::getStreamUri(const std::string& profileToken, std::string& uri, std::string* error)
{
    if (!_fixedStreamUri.empty())
    { uri = _fixedStreamUri; return true; }
    std::string token = profileToken.empty() ? getActiveProfileToken() : profileToken;
    if (token.empty()) { setError(error, "No active profile for GetStreamUri"); return false; }

    std::string firstError, xml, soapError;
    auto tryMedia2 = [&]() -> bool {
        if (!postSoap("media2", kNsMedia2, "tr2", "GetStreamUri",
                      "<tr2:Protocol>RtspUnicast</tr2:Protocol><tr2:ProfileToken>" +
                      escapeXml(token) + "</tr2:ProfileToken>", xml, &soapError, true))
        { firstError = soapError; return false; }
        SoapDocument soap;
        if (!parseSoapResponse(xml, soap, &soapError)) { firstError = soapError; return false; }
        std::string value = descendantText(soap.body, "Uri");
        if (value.empty()) { firstError = "GetStreamUri response has no Uri"; return false; }
        uri = value; applyPreserveAddress(uri); return true;
    };
    auto tryMedia1 = [&]() -> bool {
        std::string inner = "<trt:StreamSetup><tt:Stream>RTP-Unicast</tt:Stream>"
                            "<tt:Transport><tt:Protocol>RTSP</tt:Protocol></tt:Transport></trt:StreamSetup>"
                            "<trt:ProfileToken>" + escapeXml(token) + "</trt:ProfileToken>";
        if (!postSoap("media", kNsMedia, "trt", "GetStreamUri", inner, xml, &soapError, true))
        { firstError = soapError; return false; }
        SoapDocument soap;
        if (!parseSoapResponse(xml, soap, &soapError)) { firstError = soapError; return false; }
        std::string value = descendantText(soap.body, "Uri");
        if (value.empty()) { firstError = "GetStreamUri response has no Uri"; return false; }
        uri = value; applyPreserveAddress(uri); return true;
    };

    if (_useMedia2)
    {
        if (tryMedia2()) return true;
        if (tryMedia1()) { _useMedia2 = false; return true; }
    }
    else
    {
        if (tryMedia1()) return true;
        if (tryMedia2()) { _useMedia2 = true; return true; }
    }
    setError(error, firstError.empty() ? "GetStreamUri failed" : firstError); return false;
}

bool OnvifClient::getSnapshotUri(const std::string& profileToken, std::string& uri, std::string* error)
{
    if (!_fixedSnapshotUri.empty())
    { uri = _fixedSnapshotUri; return true; }
    std::string token = profileToken.empty() ? getActiveProfileToken() : profileToken;
    if (token.empty()) { setError(error, "No active profile for GetSnapshotUri"); return false; }

    std::string firstError, xml, soapError;
    auto tryMedia2 = [&]() -> bool {
        if (!postSoap("media2", kNsMedia2, "tr2", "GetSnapshotUri",
                      "<tr2:ProfileToken>" + escapeXml(token) + "</tr2:ProfileToken>",
                      xml, &soapError, true))
        { firstError = soapError; return false; }
        SoapDocument soap;
        if (!parseSoapResponse(xml, soap, &soapError)) { firstError = soapError; return false; }
        std::string value = descendantText(soap.body, "Uri");
        if (value.empty()) { firstError = "GetSnapshotUri response has no Uri"; return false; }
        uri = value; applyPreserveAddress(uri); return true;
    };
    auto tryMedia1 = [&]() -> bool {
        if (!postSoap("media", kNsMedia, "trt", "GetSnapshotUri",
                      "<trt:ProfileToken>" + escapeXml(token) + "</trt:ProfileToken>",
                      xml, &soapError, true))
        { firstError = soapError; return false; }
        SoapDocument soap;
        if (!parseSoapResponse(xml, soap, &soapError)) { firstError = soapError; return false; }
        std::string value = descendantText(soap.body, "Uri");
        if (value.empty()) { firstError = "GetSnapshotUri response has no Uri"; return false; }
        uri = value; applyPreserveAddress(uri); return true;
    };

    if (_useMedia2)
    {
        if (tryMedia2()) return true;
        if (tryMedia1()) { _useMedia2 = false; return true; }
    }
    else
    {
        if (tryMedia1()) return true;
        if (tryMedia2()) { _useMedia2 = true; return true; }
    }
    setError(error, firstError.empty() ? "GetSnapshotUri failed" : firstError); return false;
}

bool OnvifClient::getVideoEncoderConfigurations(const std::string& configurationToken,
                                                OnvifVideoEncoderConfig& config, std::string* error)
{
    std::string token = configurationToken;
    if (token.empty())
    {
        const OnvifProfileInfo* profile = getActiveProfile();
        if (profile) token = profile->encoderToken;
    }
    if (token.empty()) { setError(error, "No video encoder configuration token"); return false; }

    std::string media1Error, media2Error, xml, soapError;
    auto tryMedia1 = [&]() -> bool {
        if (!postSoap("media", kNsMedia, "trt", "GetVideoEncoderConfiguration",
                      "<trt:ConfigurationToken>" + escapeXml(token) + "</trt:ConfigurationToken>",
                      xml, &soapError, true))
        { media1Error = soapError; return false; }
        SoapDocument soap;
        if (!parseSoapResponse(xml, soap, &soapError)) { media1Error = soapError; return false; }
        XmlNode* node = findChild(soap.body, "Configuration");
        if (!node) node = findDescendant(soap.body, "Configuration");
        if (!node) { media1Error = "GetVideoEncoderConfiguration response has no Configuration"; return false; }
        config = parseVideoEncoderConfig(node); config.token = token;
        return true;
    };
    auto tryMedia2 = [&]() -> bool {
        if (!postSoap("media2", kNsMedia2, "tr2", "GetVideoEncoderConfigurations",
                      "<tr2:ConfigurationToken>" + escapeXml(token) + "</tr2:ConfigurationToken>",
                      xml, &soapError, true))
        { media2Error = soapError; return false; }
        SoapDocument soap;
        if (!parseSoapResponse(xml, soap, &soapError)) { media2Error = soapError; return false; }
        std::vector<XmlNode*> nodes = findChildren(soap.body, "Configurations");
        if (nodes.empty()) nodes = findChildren(soap.body, "Configuration");
        XmlNode* chosen = NULL;
        for (size_t i = 0; i < nodes.size(); ++i)
        {
            if (attrText(nodes[i], "token") == token) { chosen = nodes[i]; break; }
            if (!chosen) chosen = nodes[i];
        }
        if (!chosen) { media2Error = "GetVideoEncoderConfigurations response has no Configuration"; return false; }
        config = parseVideoEncoderConfig(chosen); config.token = token;
        return true;
    };

    if (_useMedia2)
    {
        if (tryMedia2()) return true;
        if (tryMedia1()) { _useMedia2 = false; return true; }
    }
    else
    {
        if (tryMedia1()) return true;
        if (tryMedia2()) { _useMedia2 = true; return true; }
    }
    setError(error, media1Error.empty() ? media2Error : media1Error); return false;
}

bool OnvifClient::setVideoEncoderConfiguration(const OnvifVideoEncoderConfig& input,
                                               bool forcePersistence, std::string* error)
{
    std::string token = input.token;
    if (token.empty())
    {
        const OnvifProfileInfo* profile = getActiveProfile();
        if (profile) token = profile->encoderToken;
    }
    if (token.empty()) { setError(error, "No video encoder configuration token"); return false; }

    OnvifVideoEncoderConfig cfg = input; cfg.token = token;
    if (cfg.width <= 0 || cfg.height <= 0 || cfg.encoding.empty() ||
        !cfg.hasRateControl || cfg.frameRate <= 0.0 || cfg.bitrate <= 0.0 ||
        !cfg.hasMulticast || cfg.sessionTimeout.empty())
    {
        OnvifVideoEncoderConfig current;
        if (getVideoEncoderConfigurations(token, current, NULL))
        {
            if (cfg.name.empty()) cfg.name = current.name;
            if (cfg.encoding.empty()) cfg.encoding = current.encoding;
            if (cfg.width <= 0) cfg.width = current.width;
            if (cfg.height <= 0) cfg.height = current.height;
            if (cfg.quality <= 0.0) cfg.quality = current.quality;
            if (cfg.hasRateControl)
            {
                if (cfg.frameRate <= 0.0) cfg.frameRate = current.frameRate;
                if (cfg.bitrate <= 0.0) cfg.bitrate = current.bitrate;
                if (cfg.encodingInterval <= 0) cfg.encodingInterval = current.encodingInterval;
            }
            else if (current.hasRateControl)
            {
                cfg.hasRateControl = true;
                cfg.frameRate = current.frameRate; cfg.bitrate = current.bitrate;
                cfg.encodingInterval = current.encodingInterval;
            }
            else if (cfg.frameRate > 0.0 || cfg.bitrate > 0.0)
                cfg.hasRateControl = true;
            if (!cfg.hasH264 && current.hasH264)
            {
                cfg.hasH264 = true; cfg.govLength = current.govLength;
                cfg.h264Profile = current.h264Profile;
            }
            if (!cfg.hasMulticast && current.hasMulticast)
            {
                cfg.hasMulticast = true; cfg.multicastType = current.multicastType;
                cfg.multicastIPv4 = current.multicastIPv4; cfg.multicastIPv6 = current.multicastIPv6;
                cfg.multicastPort = current.multicastPort; cfg.multicastTTL = current.multicastTTL;
                cfg.multicastAutoStart = current.multicastAutoStart;
            }
            if (cfg.sessionTimeout.empty()) cfg.sessionTimeout = current.sessionTimeout;
        }
    }
    if (cfg.width <= 0 || cfg.height <= 0)
    { setError(error, "Invalid video encoder resolution"); return false; }
    if (cfg.encoding.empty()) cfg.encoding = "H264";
    if (cfg.quality <= 0.0) cfg.quality = 5.0;
    if (cfg.hasRateControl)
    {
        if (cfg.frameRate <= 0.0) cfg.frameRate = 25.0;
        if (cfg.bitrate <= 0.0) cfg.bitrate = 2048.0;
        if (cfg.encodingInterval <= 0) cfg.encodingInterval = 1;
    }
    if (cfg.hasH264 && cfg.h264Profile.empty()) cfg.h264Profile = "Main";

    auto buildMulticast = [&]() -> std::string {
        if (!cfg.hasMulticast) return std::string();
        std::string type = cfg.multicastType.empty() ? "IPv4" : cfg.multicastType;
        std::string address = "<tt:Address><tt:Type>" + escapeXml(type) + "</tt:Type>";
        if (!cfg.multicastIPv4.empty()) address += "<tt:IPv4Address>" + escapeXml(cfg.multicastIPv4) + "</tt:IPv4Address>";
        if (!cfg.multicastIPv6.empty()) address += "<tt:IPv6Address>" + escapeXml(cfg.multicastIPv6) + "</tt:IPv6Address>";
        address += "</tt:Address>";
        std::string xml = "<tt:Multicast>" + address;
        xml += "<tt:Port>" + std::to_string(std::max(0, cfg.multicastPort)) + "</tt:Port>";
        xml += "<tt:TTL>" + std::to_string(std::max(0, cfg.multicastTTL)) + "</tt:TTL>";
        xml += std::string("<tt:AutoStart>") + (cfg.multicastAutoStart ? "true" : "false") + "</tt:AutoStart>";
        xml += "</tt:Multicast>";
        return xml;
    };

    std::string media1Error, media2Error, responseXml, soapError;
    auto sendMedia1 = [&]() -> bool {
        std::ostringstream os;
        os << "<trt:Configuration token=\"" << escapeXml(cfg.token) << "\">"
           << "<tt:Name>" << escapeXml(cfg.name.empty() ? "VideoEncoder" : cfg.name) << "</tt:Name>"
           << "<tt:UseCount>1</tt:UseCount>"
           << "<tt:Encoding>" << escapeXml(cfg.encoding) << "</tt:Encoding>"
           << "<tt:Resolution><tt:Width>" << cfg.width << "</tt:Width><tt:Height>"
           << cfg.height << "</tt:Height></tt:Resolution>"
           << "<tt:Quality>" << formatNumber(cfg.quality) << "</tt:Quality>";
        if (cfg.hasRateControl)
            os << "<tt:RateControl><tt:FrameRateLimit>" << formatNumber(cfg.frameRate)
               << "</tt:FrameRateLimit><tt:EncodingInterval>" << cfg.encodingInterval
               << "</tt:EncodingInterval><tt:BitrateLimit>" << formatNumber(cfg.bitrate)
               << "</tt:BitrateLimit></tt:RateControl>";
        if (cfg.hasH264)
        {
            os << "<tt:H264>";
            if (cfg.govLength > 0) os << "<tt:GovLength>" << cfg.govLength << "</tt:GovLength>";
            os << "<tt:H264Profile>" << escapeXml(cfg.h264Profile) << "</tt:H264Profile></tt:H264>";
        }
        os << buildMulticast();
        if (!cfg.sessionTimeout.empty())
            os << "<tt:SessionTimeout>" << escapeXml(cfg.sessionTimeout) << "</tt:SessionTimeout>";
        os << "</trt:Configuration>"
           << "<trt:ForcePersistence>" << (forcePersistence ? "true" : "false") << "</trt:ForcePersistence>";
        if (!postSoap("media", kNsMedia, "trt", "SetVideoEncoderConfiguration", os.str(),
                      responseXml, &soapError, true))
        { media1Error = soapError; return false; }
        SoapDocument soap;
        if (!parseSoapResponse(responseXml, soap, &soapError)) { media1Error = soapError; return false; }
        return true;
    };
    auto sendMedia2 = [&]() -> bool {
        std::ostringstream os;
        os << "<tr2:Configuration token=\"" << escapeXml(cfg.token) << "\"";
        if (cfg.hasH264 && cfg.govLength > 0) os << " GovLength=\"" << cfg.govLength << "\"";
        if (cfg.hasH264 && !cfg.h264Profile.empty()) os << " Profile=\"" << escapeXml(cfg.h264Profile) << "\"";
        os << ">"
           << "<tt:Name>" << escapeXml(cfg.name.empty() ? "VideoEncoder" : cfg.name) << "</tt:Name>"
           << "<tt:UseCount>1</tt:UseCount>"
           << "<tt:Encoding>" << escapeXml(cfg.encoding) << "</tt:Encoding>"
           << "<tt:Resolution><tt:Width>" << cfg.width << "</tt:Width><tt:Height>"
           << cfg.height << "</tt:Height></tt:Resolution>";
        if (cfg.hasRateControl)
            os << "<tt:RateControl><tt:FrameRateLimit>" << formatNumber(cfg.frameRate)
               << "</tt:FrameRateLimit><tt:BitrateLimit>" << formatNumber(cfg.bitrate)
               << "</tt:BitrateLimit></tt:RateControl>";
        os << buildMulticast()
           << "<tt:Quality>" << formatNumber(cfg.quality) << "</tt:Quality>"
           << "</tr2:Configuration>";
        if (!postSoap("media2", kNsMedia2, "tr2", "SetVideoEncoderConfiguration", os.str(),
                      responseXml, &soapError, true))
        { media2Error = soapError; return false; }
        SoapDocument soap;
        if (!parseSoapResponse(responseXml, soap, &soapError)) { media2Error = soapError; return false; }
        return true;
    };

    if (_useMedia2)
    {
        if (sendMedia2()) return true;
        if (sendMedia1()) { _useMedia2 = false; return true; }
    }
    else
    {
        if (sendMedia1()) return true;
        if (sendMedia2()) { _useMedia2 = true; return true; }
    }
    setError(error, media1Error.empty() ? media2Error : media1Error); return false;
}

bool OnvifClient::downloadResource(const std::string& url, std::vector<unsigned char>& data,
                                   std::string& mimeType, std::string* error)
{
    std::map<std::string, std::string> headers;
    headers["Accept"] = "*/*";
    HttpResponseData response; std::string httpError;
    if (!httpRequest(HttpGet, url, headers, "", response, &httpError))
    { setError(error, httpError); return false; }
    if (response.statusCode < 200 || response.statusCode >= 300)
    {
        setError(error, "HTTP " + std::to_string(response.statusCode) + " while fetching resource");
        return false;
    }
    if (response.body.empty()) { setError(error, "Empty HTTP response body"); return false; }
    data.assign(response.body.begin(), response.body.end());
    mimeType = response.contentType;
    return true;
}

// -------------------------------------------------------------------------
// Imaging services
// -------------------------------------------------------------------------
bool OnvifClient::getImagingSettings(const std::string& videoSourceToken, OnvifImagingSettings& settings,
                                     std::string* error)
{
    if (videoSourceToken.empty()) { setError(error, "No VideoSourceToken for imaging"); return false; }
    std::string xml, soapError;
    if (!postSoap("imaging", kNsImaging, "timg", "GetImagingSettings",
                  "<timg:VideoSourceToken>" + escapeXml(videoSourceToken) + "</timg:VideoSourceToken>",
                  xml, &soapError, true))
    { setError(error, soapError); return false; }
    SoapDocument soap; std::string parseError;
    if (!parseSoapResponse(xml, soap, &parseError)) { setError(error, parseError); return false; }
    XmlNode* node = findChild(soap.body, "ImagingSettings");
    if (!node) node = findDescendant(soap.body, "ImagingSettings");
    if (!node) { setError(error, "GetImagingSettings response has no ImagingSettings"); return false; }
    parseImagingSettingsNode(node, settings);
    return true;
}

bool OnvifClient::setImagingSettings(const std::string& videoSourceToken,
                                     const OnvifImagingSettings& settings,
                                     bool forcePersistence, std::string* error)
{
    if (videoSourceToken.empty()) { setError(error, "No VideoSourceToken for imaging"); return false; }
    std::string inner = "<timg:VideoSourceToken>" + escapeXml(videoSourceToken) + "</timg:VideoSourceToken>"
                        "<timg:ImagingSettings>" + serializeImagingSettings(settings) + "</timg:ImagingSettings>";
    inner += std::string("<timg:ForcePersistence>") + (forcePersistence ? "true" : "false") + "</timg:ForcePersistence>";
    std::string xml, soapError;
    if (!postSoap("imaging", kNsImaging, "timg", "SetImagingSettings", inner, xml, &soapError, true))
    { setError(error, soapError); return false; }
    SoapDocument soap; std::string parseError;
    if (!parseSoapResponse(xml, soap, &parseError)) { setError(error, parseError); return false; }
    return true;
}

bool OnvifClient::getImagingOptions(const std::string& videoSourceToken, OnvifImagingOptions& options,
                                    std::string* error)
{
    if (videoSourceToken.empty()) { setError(error, "No VideoSourceToken for imaging"); return false; }
    std::string xml, soapError;
    if (!postSoap("imaging", kNsImaging, "timg", "GetOptions",
                  "<timg:VideoSourceToken>" + escapeXml(videoSourceToken) + "</timg:VideoSourceToken>",
                  xml, &soapError, true))
    { setError(error, soapError); return false; }
    SoapDocument soap; std::string parseError;
    if (!parseSoapResponse(xml, soap, &parseError)) { setError(error, parseError); return false; }
    XmlNode* root = findChild(soap.body, "ImagingOptions");
    if (!root) root = findDescendant(soap.body, "ImagingOptions");
    if (!root) { setError(error, "GetOptions response has no ImagingOptions"); return false; }

    options = OnvifImagingOptions();
    parseRangeNode(root, "Brightness", options.brightness);
    parseRangeNode(root, "Contrast", options.contrast);
    parseRangeNode(root, "ColorSaturation", options.colorSaturation);
    parseRangeNode(root, "Sharpness", options.sharpness);

    XmlNode* exposure = findChild(root, "Exposure");
    if (exposure)
    {
        std::string minV = childText(exposure, "MinExposureTime"), maxV = childText(exposure, "MaxExposureTime");
        if (!minV.empty() || !maxV.empty())
        {
            options.exposureTime.minValue = (float)parseDoubleText(minV, 0.0);
            options.exposureTime.maxValue = (float)parseDoubleText(maxV, 0.0);
            options.exposureTime.valid = true;
        }
        minV = childText(exposure, "MinGain"); maxV = childText(exposure, "MaxGain");
        if (!minV.empty() || !maxV.empty())
        {
            options.gain.minValue = (float)parseDoubleText(minV, 0.0);
            options.gain.maxValue = (float)parseDoubleText(maxV, 0.0);
            options.gain.valid = true;
        }
        minV = childText(exposure, "MinIris"); maxV = childText(exposure, "MaxIris");
        if (!minV.empty() || !maxV.empty())
        {
            options.iris.minValue = (float)parseDoubleText(minV, 0.0);
            options.iris.maxValue = (float)parseDoubleText(maxV, 0.0);
            options.iris.valid = true;
        }
        parseModes(exposure, std::vector<std::string>{"Mode"}, options.exposureModes);
    }
    XmlNode* focus = findChild(root, "Focus");
    if (focus)
    {
        parseRangeNode(focus, "DefaultSpeed", options.focusDefaultSpeed);
        parseRangeNode(focus, "NearLimit", options.focusNearLimit);
        parseRangeNode(focus, "FarLimit", options.focusFarLimit);
        parseModes(focus, std::vector<std::string>{"AutoFocusMode", "AutoFocusModes"}, options.focusModes);
    }
    XmlNode* bl = findChild(root, "BacklightCompensation");
    if (bl)
    {
        parseRangeNode(bl, "Level", options.backlightLevel);
        parseModes(bl, std::vector<std::string>{"Mode"}, options.backlightModes);
    }
    XmlNode* wdr = findChild(root, "WideDynamicRange");
    if (wdr)
    {
        parseRangeNode(wdr, "Level", options.wideDynamicLevel);
        parseModes(wdr, std::vector<std::string>{"Mode"}, options.wideDynamicModes);
    }
    XmlNode* wb = findChild(root, "WhiteBalance");
    if (wb) parseModes(wb, std::vector<std::string>{"Mode"}, options.whiteBalanceModes);
    XmlNode* ir = findChild(root, "IrCutFilter");
    if (ir) parseModes(ir, std::vector<std::string>{"Mode"}, options.irCutFilterModes);
    else if (root) parseModes(root, std::vector<std::string>{"IrCutFilter"}, options.irCutFilterModes);
    return true;
}

bool OnvifClient::moveFocus(const std::string& videoSourceToken, float speed, std::string* error)
{
    if (videoSourceToken.empty()) { setError(error, "No VideoSourceToken for focus"); return false; }
    std::string inner = "<timg:VideoSourceToken>" + escapeXml(videoSourceToken) + "</timg:VideoSourceToken>"
                        "<timg:Focus><tt:Continuous><tt:Speed>" + formatNumber(speed) +
                        "</tt:Speed></tt:Continuous></timg:Focus>";
    std::string xml, soapError;
    if (!postSoap("imaging", kNsImaging, "timg", "Move", inner, xml, &soapError, true))
    { setError(error, soapError); return false; }
    SoapDocument soap; std::string parseError;
    if (!parseSoapResponse(xml, soap, &parseError)) { setError(error, parseError); return false; }
    return true;
}

bool OnvifClient::stopFocus(const std::string& videoSourceToken, std::string* error)
{
    if (videoSourceToken.empty()) { setError(error, "No VideoSourceToken for focus"); return false; }
    std::string inner = "<timg:VideoSourceToken>" + escapeXml(videoSourceToken) + "</timg:VideoSourceToken>";
    std::string xml, soapError;
    if (!postSoap("imaging", kNsImaging, "timg", "Stop", inner, xml, &soapError, true))
    { setError(error, soapError); return false; }
    SoapDocument soap; std::string parseError;
    if (!parseSoapResponse(xml, soap, &parseError)) { setError(error, parseError); return false; }
    return true;
}

// -------------------------------------------------------------------------
// PTZ services
// -------------------------------------------------------------------------
bool OnvifClient::ptzContinuousMove(const std::string& profileToken, float pan, float tilt, float zoom,
                                    float timeoutSeconds, std::string* error)
{
    std::string token = profileToken.empty() ? getActiveProfileToken() : profileToken;
    if (token.empty()) { setError(error, "No active profile for PTZ"); return false; }
    std::ostringstream inner;
    inner << "<tptz:ProfileToken>" << escapeXml(token) << "</tptz:ProfileToken>"
          << "<tptz:Velocity>" << buildPTZVector(pan, tilt, zoom, true, true) << "</tptz:Velocity>";
    if (timeoutSeconds > 0.0f)
        inner << "<tptz:Timeout>PT" << formatNumber(timeoutSeconds) << "S</tptz:Timeout>";
    std::string xml, soapError;
    if (!postSoap("ptz", kNsPTZ, "tptz", "ContinuousMove", inner.str(), xml, &soapError, true))
    { setError(error, soapError); return false; }
    SoapDocument soap; std::string parseError;
    if (!parseSoapResponse(xml, soap, &parseError)) { setError(error, parseError); return false; }
    return true;
}

bool OnvifClient::ptzStop(const std::string& profileToken, bool panTilt, bool zoom, std::string* error)
{
    std::string token = profileToken.empty() ? getActiveProfileToken() : profileToken;
    if (token.empty()) { setError(error, "No active profile for PTZ"); return false; }
    std::string inner = "<tptz:ProfileToken>" + escapeXml(token) + "</tptz:ProfileToken>"
                        "<tptz:PanTilt>" + std::string(panTilt ? "true" : "false") + "</tptz:PanTilt>"
                        "<tptz:Zoom>" + std::string(zoom ? "true" : "false") + "</tptz:Zoom>";
    std::string xml, soapError;
    if (!postSoap("ptz", kNsPTZ, "tptz", "Stop", inner, xml, &soapError, true))
    { setError(error, soapError); return false; }
    SoapDocument soap; std::string parseError;
    if (!parseSoapResponse(xml, soap, &parseError)) { setError(error, parseError); return false; }
    return true;
}

bool OnvifClient::ptzAbsoluteMove(const std::string& profileToken, float pan, float tilt, float zoom,
                                  float speedPanTilt, float speedZoom, std::string* error)
{
    std::string token = profileToken.empty() ? getActiveProfileToken() : profileToken;
    if (token.empty()) { setError(error, "No active profile for PTZ"); return false; }
    std::ostringstream inner;
    inner << "<tptz:ProfileToken>" << escapeXml(token) << "</tptz:ProfileToken>"
          << "<tptz:Position>" << buildPTZVector(pan, tilt, zoom, true, true) << "</tptz:Position>";
    if (speedPanTilt > 0.0f || speedZoom > 0.0f)
        inner << "<tptz:Speed>" << buildPanTilt(speedPanTilt, speedPanTilt)
              << buildZoom(speedZoom) << "</tptz:Speed>";
    std::string xml, soapError;
    if (!postSoap("ptz", kNsPTZ, "tptz", "AbsoluteMove", inner.str(), xml, &soapError, true))
    { setError(error, soapError); return false; }
    SoapDocument soap; std::string parseError;
    if (!parseSoapResponse(xml, soap, &parseError)) { setError(error, parseError); return false; }
    return true;
}

bool OnvifClient::ptzRelativeMove(const std::string& profileToken, float pan, float tilt, float zoom,
                                  float speedPanTilt, float speedZoom, std::string* error)
{
    std::string token = profileToken.empty() ? getActiveProfileToken() : profileToken;
    if (token.empty()) { setError(error, "No active profile for PTZ"); return false; }
    std::ostringstream inner;
    inner << "<tptz:ProfileToken>" << escapeXml(token) << "</tptz:ProfileToken>"
          << "<tptz:Translation>" << buildPTZVector(pan, tilt, zoom, true, true) << "</tptz:Translation>";
    if (speedPanTilt > 0.0f || speedZoom > 0.0f)
        inner << "<tptz:Speed>" << buildPanTilt(speedPanTilt, speedPanTilt)
              << buildZoom(speedZoom) << "</tptz:Speed>";
    std::string xml, soapError;
    if (!postSoap("ptz", kNsPTZ, "tptz", "RelativeMove", inner.str(), xml, &soapError, true))
    { setError(error, soapError); return false; }
    SoapDocument soap; std::string parseError;
    if (!parseSoapResponse(xml, soap, &parseError)) { setError(error, parseError); return false; }
    return true;
}

bool OnvifClient::ptzGetPresets(const std::string& profileToken, std::vector<OnvifPTZPreset>& presets,
                                std::string* error)
{
    std::string token = profileToken.empty() ? getActiveProfileToken() : profileToken;
    if (token.empty()) { setError(error, "No active profile for PTZ"); return false; }
    presets.clear();
    std::string inner = "<tptz:ProfileToken>" + escapeXml(token) + "</tptz:ProfileToken>";
    std::string xml, soapError;
    if (!postSoap("ptz", kNsPTZ, "tptz", "GetPresets", inner, xml, &soapError, true))
    { setError(error, soapError); return false; }
    SoapDocument soap; std::string parseError;
    if (!parseSoapResponse(xml, soap, &parseError)) { setError(error, parseError); return false; }
    std::vector<XmlNode*> nodes = findChildren(soap.body, "Preset");
    for (size_t i = 0; i < nodes.size(); ++i)
    {
        OnvifPTZPreset preset;
        preset.token = attrText(nodes[i], "token");
        preset.name = childText(nodes[i], "Name");
        if (preset.name.empty()) preset.name = descendantText(nodes[i], "Name");
        if (!preset.token.empty()) presets.push_back(preset);
    }
    return true;
}

bool OnvifClient::ptzGotoPreset(const std::string& profileToken, const std::string& presetToken,
                                std::string* error)
{
    std::string token = profileToken.empty() ? getActiveProfileToken() : profileToken;
    if (token.empty()) { setError(error, "No active profile for PTZ"); return false; }
    if (presetToken.empty()) { setError(error, "No preset token specified"); return false; }
    std::string inner = "<tptz:ProfileToken>" + escapeXml(token) + "</tptz:ProfileToken>"
                        "<tptz:PresetToken>" + escapeXml(presetToken) + "</tptz:PresetToken>";
    std::string xml, soapError;
    if (!postSoap("ptz", kNsPTZ, "tptz", "GotoPreset", inner, xml, &soapError, true))
    { setError(error, soapError); return false; }
    SoapDocument soap; std::string parseError;
    if (!parseSoapResponse(xml, soap, &parseError)) { setError(error, parseError); return false; }
    return true;
}

bool OnvifClient::ptzSetPreset(const std::string& profileToken, const std::string& name,
                               std::string& presetToken, std::string* error)
{
    std::string token = profileToken.empty() ? getActiveProfileToken() : profileToken;
    if (token.empty()) { setError(error, "No active profile for PTZ"); return false; }
    std::string inner = "<tptz:ProfileToken>" + escapeXml(token) + "</tptz:ProfileToken>"
                        "<tptz:PresetName>" + escapeXml(name) + "</tptz:PresetName>";
    if (!presetToken.empty())
        inner += "<tptz:PresetToken>" + escapeXml(presetToken) + "</tptz:PresetToken>";
    std::string xml, soapError;
    if (!postSoap("ptz", kNsPTZ, "tptz", "SetPreset", inner, xml, &soapError, true))
    { setError(error, soapError); return false; }
    SoapDocument soap; std::string parseError;
    if (!parseSoapResponse(xml, soap, &parseError)) { setError(error, parseError); return false; }
    std::string result = descendantText(soap.body, "PresetToken");
    if (!result.empty()) presetToken = result;
    return true;
}

bool OnvifClient::ptzRemovePreset(const std::string& profileToken, const std::string& presetToken,
                                  std::string* error)
{
    std::string token = profileToken.empty() ? getActiveProfileToken() : profileToken;
    if (token.empty()) { setError(error, "No active profile for PTZ"); return false; }
    if (presetToken.empty()) { setError(error, "No preset token specified"); return false; }
    std::string inner = "<tptz:ProfileToken>" + escapeXml(token) + "</tptz:ProfileToken>"
                        "<tptz:PresetToken>" + escapeXml(presetToken) + "</tptz:PresetToken>";
    std::string xml, soapError;
    if (!postSoap("ptz", kNsPTZ, "tptz", "RemovePreset", inner, xml, &soapError, true))
    { setError(error, soapError); return false; }
    SoapDocument soap; std::string parseError;
    if (!parseSoapResponse(xml, soap, &parseError)) { setError(error, parseError); return false; }
    return true;
}

bool OnvifClient::ptzGotoHomePosition(const std::string& profileToken, std::string* error)
{
    std::string token = profileToken.empty() ? getActiveProfileToken() : profileToken;
    if (token.empty()) { setError(error, "No active profile for PTZ"); return false; }
    std::string inner = "<tptz:ProfileToken>" + escapeXml(token) + "</tptz:ProfileToken>";
    std::string xml, soapError;
    if (!postSoap("ptz", kNsPTZ, "tptz", "GotoHomePosition", inner, xml, &soapError, true))
    { setError(error, soapError); return false; }
    SoapDocument soap; std::string parseError;
    if (!parseSoapResponse(xml, soap, &parseError)) { setError(error, parseError); return false; }
    return true;
}

bool OnvifClient::ptzSetHomePosition(const std::string& profileToken, std::string* error)
{
    std::string token = profileToken.empty() ? getActiveProfileToken() : profileToken;
    if (token.empty()) { setError(error, "No active profile for PTZ"); return false; }
    std::string inner = "<tptz:ProfileToken>" + escapeXml(token) + "</tptz:ProfileToken>";
    std::string xml, soapError;
    if (!postSoap("ptz", kNsPTZ, "tptz", "SetHomePosition", inner, xml, &soapError, true))
    { setError(error, soapError); return false; }
    SoapDocument soap; std::string parseError;
    if (!parseSoapResponse(xml, soap, &parseError)) { setError(error, parseError); return false; }
    return true;
}

bool OnvifClient::ptzGetStatus(const std::string& profileToken, OnvifPTZPosition& position,
                               std::string* error)
{
    std::string token = profileToken.empty() ? getActiveProfileToken() : profileToken;
    if (token.empty()) { setError(error, "No active profile for PTZ"); return false; }
    std::string inner = "<tptz:ProfileToken>" + escapeXml(token) + "</tptz:ProfileToken>";
    std::string xml, soapError;
    if (!postSoap("ptz", kNsPTZ, "tptz", "GetStatus", inner, xml, &soapError, true))
    { setError(error, soapError); return false; }
    SoapDocument soap; std::string parseError;
    if (!parseSoapResponse(xml, soap, &parseError)) { setError(error, parseError); return false; }
    position = OnvifPTZPosition();
    XmlNode* pos = findDescendant(soap.body, "Position");
    if (pos)
    {
        XmlNode* panTilt = findChild(pos, "PanTilt");
        if (panTilt)
        {
            position.hasPanTilt = true;
            position.pan = (float)parseDoubleText(attrText(panTilt, "x"), 0.0);
            position.tilt = (float)parseDoubleText(attrText(panTilt, "y"), 0.0);
        }
        XmlNode* zoom = findChild(pos, "Zoom");
        if (zoom)
        {
            position.hasZoom = true;
            position.zoom = (float)parseDoubleText(attrText(zoom, "x"), 0.0);
        }
    }
    return true;
}
