#include <osgDB/Options>
#include <readerwriter/Utilities.h>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "lzma/Lzma2Dec.h"

namespace osgVerse
{
namespace
{
    static void* xzAlloc(ISzAllocPtr, size_t size)
    { return std::malloc(size); }

    static void xzFree(ISzAllocPtr, void* address)
    { std::free(address); }

    static ISzAlloc g_xzAllocator = { xzAlloc, xzFree };

    static bool readXzVarint(const unsigned char*& ptr, const unsigned char* end, uint64_t& value)
    {
        value = 0;
        for (int shift = 0; shift < 63 && ptr < end; shift += 7)
        {
            unsigned char byte = *ptr++;
            value |= static_cast<uint64_t>(byte & 0x7f) << shift;
            if ((byte & 0x80) == 0) return true;
        }
        return false;
    }

    // Size of the integrity check field following each block, indexed by xz check ID
    static size_t xzCheckSize(unsigned char checkId)
    {
        if (checkId == 0) return 0;
        if (checkId <= 3) return 4;      // CRC32 and reserved 32-bit checks
        if (checkId <= 6) return 8;      // CRC64 and reserved 64-bit checks
        if (checkId <= 9) return 16;     // reserved 128-bit checks
        if (checkId <= 12) return 32;    // SHA-256 and reserved 256-bit checks
        return 64;                       // reserved 512-bit checks
    }
}

bool decompressXz(const unsigned char* data, size_t size, std::vector<unsigned char>& output)
{
    output.clear();
    static const unsigned char xzMagic[6] = { 0xfd, 0x37, 0x7a, 0x58, 0x5a, 0x00 };
    if (!data || size < 12 || std::memcmp(data, xzMagic, sizeof(xzMagic)) != 0)
        return false;

    // Stream flags: data[6] must be 0, data[7] holds the check type
    unsigned char checkId = static_cast<unsigned char>(data[7] & 0x0f);
    size_t pos = 12;  // skip stream header and its CRC32
    bool sawBlock = false;

    while (pos < size)
    {
        if (data[pos] == 0x00) break;  // index indicator marks the end of blocks

        size_t headerSize = (static_cast<size_t>(data[pos]) + 1) * 4;
        if (headerSize < 8 || pos + headerSize > size) return false;

        const unsigned char* header = data + pos;
        const unsigned char* headerEnd = header + headerSize;
        const unsigned char* field = header + 2;
        unsigned char flags = header[1];
        uint64_t compressedSize = 0, uncompressedSize = 0;
        if ((flags & 0x40) && !readXzVarint(field, headerEnd, compressedSize)) return false;
        if ((flags & 0x80) && !readXzVarint(field, headerEnd, uncompressedSize)) return false;

        size_t filterCount = static_cast<size_t>(flags & 0x03) + 1;
        bool hasLzma2 = false, unsupported = false;
        unsigned char lzma2Property = 0;
        for (size_t i = 0; i < filterCount; ++i)
        {
            uint64_t filterId = 0, propertySize = 0;
            if (!readXzVarint(field, headerEnd, filterId)) return false;
            if (!readXzVarint(field, headerEnd, propertySize)) return false;
            if (field + propertySize > headerEnd) return false;

            if (filterId == 0x21)  // LZMA2
            {
                hasLzma2 = true;
                if (propertySize != 1) return false;
                lzma2Property = field[0];
            }
            else
                unsupported = true;
            field += propertySize;
        }
        if (unsupported || !hasLzma2) return false;
        pos += headerSize;

        if (uncompressedSize > 0)
            output.reserve(output.size() + static_cast<size_t>(uncompressedSize));

        CLzma2Dec decoder;
        Lzma2Dec_Construct(&decoder);
        if (Lzma2Dec_Allocate(&decoder, lzma2Property, &g_xzAllocator) != SZ_OK)
            return false;
        Lzma2Dec_Init(&decoder);

        const unsigned char* input = data + pos;
        const unsigned char* inputEnd = data + size;
        unsigned char buffer[65536];
        bool finished = false;
        while (!finished)
        {
            if (input >= inputEnd)
            {
                Lzma2Dec_Free(&decoder, &g_xzAllocator);
                return false;
            }

            SizeT srcLength = static_cast<SizeT>(inputEnd - input);
            SizeT dstLength = sizeof(buffer);
            ELzmaStatus status = LZMA_STATUS_NOT_SPECIFIED;
            // LZMA_FINISH_ANY keeps the decoder usable when the output buffer is
            // filled exactly at a chunk boundary; the end marker is still reported
            // through LZMA_STATUS_FINISHED_WITH_MARK on a later call.
            SRes result = Lzma2Dec_DecodeToBuf(&decoder, buffer, &dstLength, input, &srcLength,
                                               LZMA_FINISH_ANY, &status);
            input += srcLength;
            if (dstLength > 0)
                output.insert(output.end(), buffer, buffer + dstLength);

            if (status == LZMA_STATUS_FINISHED_WITH_MARK) { finished = true; break; }
            if (result != SZ_OK) { Lzma2Dec_Free(&decoder, &g_xzAllocator); return false; }
            if (srcLength == 0 && dstLength == 0)
            {
                Lzma2Dec_Free(&decoder, &g_xzAllocator);
                return false;
            }
        }
        Lzma2Dec_Free(&decoder, &g_xzAllocator);

        size_t consumed = static_cast<size_t>(input - (data + pos));
        pos += consumed;
        pos += (4 - (consumed & 3)) & 3;  // block padding
        pos += xzCheckSize(checkId);
        if (pos > size) return false;
        sawBlock = true;
    }
    return sawBlock;
}
}
