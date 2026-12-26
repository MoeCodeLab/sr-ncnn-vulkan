#ifndef PNM_PSD_TGA_IMAGE_H
#define PNM_PSD_TGA_IMAGE_H

#include <algorithm>
#include <climits>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "sr_main.h"
#include "sr_probe.h"
#include "common_image.h"

static inline uint16_t sr_read_be16_u(const uint8_t* p)
{
    return static_cast<uint16_t>((static_cast<uint16_t>(p[0]) << 8) | static_cast<uint16_t>(p[1]));
}

// ---------------------------------------------------------------------------
// PSD header parser (shared by sr_probe and stbi_xload)
// ---------------------------------------------------------------------------
struct SrPsdHeaderInfo
{
    int width = 0;
    int height = 0;
    int channels = 0;
    int bitDepth = 8;
    int colorMode = 0;
};

static inline bool sr_parse_psd_header(const uint8_t* data, size_t size, SrPsdHeaderInfo& out, bool& matched_sig, std::string& err, std::string& errCode)
{
    matched_sig = false;
    if (!data || size < 4 || std::memcmp(data, "8BPS", 4) != 0)
        return false;
    matched_sig = true;

    if (size < 26)
    {
        err = "truncated psd header";
        errCode = "io_error";
        return false;
    }

    uint16_t version = sr_read_be16_u(data + 4);
    if (version != 1)
    {
        err = "unsupported psd version (only standard PSD v1 is supported)";
        errCode = "unsupported";
        return false;
    }

    uint16_t channels = sr_read_be16_u(data + 12);
    uint32_t height = sr_read_be32(data + 14);
    uint32_t width = sr_read_be32(data + 18);
    uint16_t depth = sr_read_be16_u(data + 22);
    uint16_t colorMode = sr_read_be16_u(data + 24);

    if (width == 0 || height == 0 || width > static_cast<uint32_t>(INT_MAX) || height > static_cast<uint32_t>(INT_MAX) || channels == 0)
    {
        err = "invalid psd dimensions";
        errCode = "io_error";
        return false;
    }

    if (depth != 8 && depth != 16)
    {
        err = "unsupported psd bit depth (only 8-bit and 16-bit RGB PSD are supported)";
        errCode = "unsupported";
        return false;
    }

    if (colorMode != 3)
    {
        err = "unsupported psd color mode (only RGB PSD is supported)";
        errCode = "unsupported";
        return false;
    }

    out.width = static_cast<int>(width);
    out.height = static_cast<int>(height);
    out.channels = static_cast<int>(channels);
    out.bitDepth = static_cast<int>(depth);
    out.colorMode = static_cast<int>(colorMode);
    return true;
}

static inline bool probe_psd(const uint8_t* data, size_t size, SrProbeResult& out, bool& matched_sig)
{
    SrPsdHeaderInfo info;
    if (!sr_parse_psd_header(data, size, info, matched_sig, out.err, out.errorCode))
        return false;

    out.format = "psd";
    out.origWidth = info.width;
    out.origHeight = info.height;
    out.isAnimated = false;
    out.frameCount = 1;
    out.hasAlpha = (info.channels >= 4);
    out.bitDepth = info.bitDepth;
    out.loopCount = 1;
    out.orientation = 1;
    return true;
}

// ---------------------------------------------------------------------------
// PNM (P1..P6: PBM/PGM/PPM) header parser & full decoder (8/16-bit)
// ---------------------------------------------------------------------------
struct SrPnmHeaderInfo
{
    int magic = 0; // 1..6
    int width = 0;
    int height = 0;
    int maxval = 1;
    size_t dataOffset = 0;
};

static inline bool sr_pnm_is_space(uint8_t c)
{
    return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\v' || c == '\f';
}

static inline bool sr_pnm_next_token(const uint8_t* data, size_t size, size_t& pos, std::string& tok)
{
    tok.clear();
    while (pos < size)
    {
        uint8_t c = data[pos];
        if (sr_pnm_is_space(c))
        {
            ++pos;
            continue;
        }
        if (c == '#')
        {
            while (pos < size && data[pos] != '\n' && data[pos] != '\r')
                ++pos;
            continue;
        }
        break;
    }
    if (pos >= size)
        return false;
    while (pos < size && !sr_pnm_is_space(data[pos]) && data[pos] != '#')
    {
        tok.push_back(static_cast<char>(data[pos]));
        ++pos;
        if (tok.size() > 32)
            return false;
    }
    return !tok.empty();
}

static inline bool sr_pnm_parse_uint(const std::string& tok, int& outVal)
{
    if (tok.empty())
        return false;
    uint64_t acc = 0;
    for (char ch : tok)
    {
        if (ch < '0' || ch > '9')
            return false;
        acc = acc * 10ULL + static_cast<uint64_t>(ch - '0');
        if (acc > static_cast<uint64_t>(INT_MAX))
            return false;
    }
    outVal = static_cast<int>(acc);
    return true;
}

static inline bool sr_parse_pnm_header(const uint8_t* data, size_t size, SrPnmHeaderInfo& out, bool& matched_sig, std::string& err, std::string& errCode)
{
    matched_sig = false;
    if (!data || size < 7 || data[0] != 'P' || data[1] < '1' || data[1] > '6')
        return false;
    if (!sr_pnm_is_space(data[2]) && data[2] != '#')
        return false;
    matched_sig = true;

    const int magic = data[1] - '0';
    size_t pos = 2;
    std::string tokW, tokH, tokM;
    int w = 0, h = 0, maxval = 1;

    if (!sr_pnm_next_token(data, size, pos, tokW) || !sr_pnm_parse_uint(tokW, w) ||
        !sr_pnm_next_token(data, size, pos, tokH) || !sr_pnm_parse_uint(tokH, h) ||
        w <= 0 || h <= 0)
    {
        err = "invalid pnm header dimensions";
        errCode = "io_error";
        return false;
    }

    if (magic == 2 || magic == 3 || magic == 5 || magic == 6)
    {
        if (!sr_pnm_next_token(data, size, pos, tokM) || !sr_pnm_parse_uint(tokM, maxval) ||
            maxval <= 0 || maxval > 65535)
        {
            err = "invalid pnm maxval";
            errCode = "io_error";
            return false;
        }
    }

    // Binary formats (P4/P5/P6) have exactly one whitespace delimiter after the last header token.
    if (magic >= 4)
    {
        if (pos >= size || !sr_pnm_is_space(data[pos]))
        {
            err = "truncated pnm binary header";
            errCode = "io_error";
            return false;
        }
        // Handle CRLF if present after maxval/height, otherwise advance 1 whitespace byte
        if (data[pos] == '\r' && pos + 1 < size && data[pos + 1] == '\n')
            pos += 2;
        else
            pos += 1;
    }

    out.magic = magic;
    out.width = w;
    out.height = h;
    out.maxval = maxval;
    out.dataOffset = pos;
    return true;
}

static inline bool probe_pnm(const uint8_t* data, size_t size, SrProbeResult& out, bool& matched_sig)
{
    SrPnmHeaderInfo info;
    if (!sr_parse_pnm_header(data, size, info, matched_sig, out.err, out.errorCode))
        return false;

    out.format = "pnm";
    out.origWidth = info.width;
    out.origHeight = info.height;
    out.isAnimated = false;
    out.frameCount = 1;
    out.hasAlpha = false;
    out.bitDepth = (info.maxval > 255) ? 16 : 8;
    out.loopCount = 1;
    out.orientation = 1;
    return true;
}

static inline bool load_pnm(Task& v)
{
    if (!v.fileDate || v.fileSize <= 0)
        return false;

    const uint8_t* data = static_cast<const uint8_t*>(v.fileDate);
    const size_t size = static_cast<size_t>(v.fileSize);
    bool matchedSig = false;
    SrPnmHeaderInfo info;
    if (!sr_parse_pnm_header(data, size, info, matchedSig, v.err, v.err_code))
        return false;

    if (!sr_check_decode_dims(static_cast<uint64_t>(info.width), static_cast<uint64_t>(info.height), v.err, v.err_code))
        return false;

    const int w = info.width;
    const int h = info.height;
    const bool is16 = (info.maxval > 255);
    const size_t bytesPerSample = is16 ? 2u : 1u;

    ncnn::Mat* mat = new ncnn::Mat();
    mat->create(w, h, 3u * bytesPerSample, 3);
    if (mat->empty())
    {
        delete mat;
        v.err = "failed to allocate pnm image buffer";
        v.err_code = "oom";
        return false;
    }

    const size_t numPixels = static_cast<size_t>(w) * static_cast<size_t>(h);
    const size_t avail = (info.dataOffset <= size) ? (size - info.dataOffset) : 0u;
    const uint8_t* payload = data + info.dataOffset;

    if (info.magic == 4) // Binary PBM (1 bit per pixel, 1=black, 0=white)
    {
        const size_t rowBytes = (static_cast<size_t>(w) + 7u) / 8u;
        if (avail < rowBytes * static_cast<size_t>(h))
        {
            delete mat;
            v.err = "truncated pbm pixel data";
            v.err_code = "io_error";
            return false;
        }
        uint8_t* dst = static_cast<uint8_t*>(mat->data);
        for (int y = 0; y < h; ++y)
        {
            const uint8_t* row = payload + static_cast<size_t>(y) * rowBytes;
            uint8_t* dstRow = dst + static_cast<size_t>(y) * static_cast<size_t>(w) * 3u;
            for (int x = 0; x < w; ++x)
            {
                uint8_t bit = (row[x >> 3] >> (7 - (x & 7))) & 1u;
                uint8_t val = bit ? 0u : 255u;
                dstRow[x * 3 + 0] = val;
                dstRow[x * 3 + 1] = val;
                dstRow[x * 3 + 2] = val;
            }
        }
    }
    else if (info.magic == 5 || info.magic == 6) // Binary PGM / PPM
    {
        const size_t srcCh = (info.magic == 6) ? 3u : 1u;
        const size_t need = numPixels * srcCh * bytesPerSample;
        if (avail < need)
        {
            delete mat;
            v.err = "truncated pnm pixel data";
            v.err_code = "io_error";
            return false;
        }

        if (!is16)
        {
            uint8_t* dst = static_cast<uint8_t*>(mat->data);
            const uint32_t mv = static_cast<uint32_t>(info.maxval);
            if (srcCh == 3)
            {
                if (mv == 255u)
                {
                    std::memcpy(dst, payload, numPixels * 3u);
                }
                else
                {
                    for (size_t i = 0; i < numPixels * 3u; ++i)
                    {
                        uint32_t val = std::min<uint32_t>(payload[i], mv);
                        dst[i] = static_cast<uint8_t>((val * 255u + mv / 2u) / mv);
                    }
                }
            }
            else
            {
                for (size_t i = 0; i < numPixels; ++i)
                {
                    uint32_t val = std::min<uint32_t>(payload[i], mv);
                    uint8_t g = (mv == 255u) ? static_cast<uint8_t>(val) : static_cast<uint8_t>((val * 255u + mv / 2u) / mv);
                    dst[i * 3 + 0] = g;
                    dst[i * 3 + 1] = g;
                    dst[i * 3 + 2] = g;
                }
            }
        }
        else
        {
            uint16_t* dst = static_cast<uint16_t*>(mat->data);
            const uint32_t mv = static_cast<uint32_t>(info.maxval);
            if (srcCh == 3)
            {
                for (size_t i = 0; i < numPixels * 3u; ++i)
                {
                    uint32_t val = sr_read_be16_u(payload + i * 2u);
                    if (val > mv) val = mv;
                    dst[i] = (mv == 65535u) ? static_cast<uint16_t>(val) : static_cast<uint16_t>((val * 65535u + mv / 2u) / mv);
                }
            }
            else
            {
                for (size_t i = 0; i < numPixels; ++i)
                {
                    uint32_t val = sr_read_be16_u(payload + i * 2u);
                    if (val > mv) val = mv;
                    uint16_t g = (mv == 65535u) ? static_cast<uint16_t>(val) : static_cast<uint16_t>((val * 65535u + mv / 2u) / mv);
                    dst[i * 3 + 0] = g;
                    dst[i * 3 + 1] = g;
                    dst[i * 3 + 2] = g;
                }
            }
        }
    }
    else // ASCII P1 / P2 / P3
    {
        size_t pos = info.dataOffset;
        if (info.magic == 1)
        {
            uint8_t* dst = static_cast<uint8_t*>(mat->data);
            for (size_t i = 0; i < numPixels; ++i)
            {
                while (pos < size)
                {
                    uint8_t c = data[pos];
                    if (sr_pnm_is_space(c)) { ++pos; continue; }
                    if (c == '#') { while (pos < size && data[pos] != '\n' && data[pos] != '\r') ++pos; continue; }
                    break;
                }
                if (pos >= size || (data[pos] != '0' && data[pos] != '1'))
                {
                    delete mat;
                    v.err = "truncated ascii pbm data";
                    v.err_code = "io_error";
                    return false;
                }
                uint8_t val = (data[pos++] == '1') ? 0u : 255u;
                dst[i * 3 + 0] = val;
                dst[i * 3 + 1] = val;
                dst[i * 3 + 2] = val;
            }
        }
        else
        {
            const size_t srcCh = (info.magic == 3) ? 3u : 1u;
            const uint32_t mv = static_cast<uint32_t>(info.maxval);
            std::string tok;
            for (size_t i = 0; i < numPixels; ++i)
            {
                uint32_t vals[3] = { 0, 0, 0 };
                for (size_t c = 0; c < srcCh; ++c)
                {
                    int parsed = 0;
                    if (!sr_pnm_next_token(data, size, pos, tok) || !sr_pnm_parse_uint(tok, parsed))
                    {
                        delete mat;
                        v.err = "truncated ascii pnm data";
                        v.err_code = "io_error";
                        return false;
                    }
                    vals[c] = std::min<uint32_t>(static_cast<uint32_t>(parsed), mv);
                }
                if (srcCh == 1)
                    vals[1] = vals[2] = vals[0];

                if (!is16)
                {
                    uint8_t* dst = static_cast<uint8_t*>(mat->data);
                    for (size_t c = 0; c < 3; ++c)
                        dst[i * 3 + c] = (mv == 255u) ? static_cast<uint8_t>(vals[c]) : static_cast<uint8_t>((vals[c] * 255u + mv / 2u) / mv);
                }
                else
                {
                    uint16_t* dst = static_cast<uint16_t*>(mat->data);
                    for (size_t c = 0; c < 3; ++c)
                        dst[i * 3 + c] = (mv == 65535u) ? static_cast<uint16_t>(vals[c]) : static_cast<uint16_t>((vals[c] * 65535u + mv / 2u) / mv);
                }
            }
        }
    }

    v.inImage.push_back(mat);
    v.inFrame.push_back(100);
    v.bitDepth = is16 ? 16 : 8;
    v.inBitDepth = is16 ? 16 : 8;
    v.isAnimated = false;
    v.loop_count = 1;
    v.load_format = "pnm";
    if (v.save_format.empty())
        v.save_format = "png";
    return true;
}

// ---------------------------------------------------------------------------
// Strict TGA header validator (shared by sr_probe and stbi_xload)
// Prevents false positives on random/corrupted binaries since TGA has no magic.
// ---------------------------------------------------------------------------
struct SrTgaHeaderInfo
{
    int width = 0;
    int height = 0;
    int bpp = 0;
    bool hasAlpha = false;
    bool flipHorizontal = false;
};

static inline bool sr_parse_tga_header(const uint8_t* data, size_t size, SrTgaHeaderInfo& out)
{
    if (!data || size < 18)
        return false;

    const uint8_t idLen = data[0];
    const uint8_t colorMapType = data[1];
    const uint8_t imageType = data[2];
    const uint16_t colorMapLength = sr_read_le16(data + 5);
    const uint8_t colorMapEntrySize = data[7];
    const uint16_t width = sr_read_le16(data + 12);
    const uint16_t height = sr_read_le16(data + 14);
    const uint8_t pixelDepth = data[16];
    const uint8_t imageDesc = data[17];

    if (colorMapType != 0 && colorMapType != 1)
        return false;

    if (imageType != 1 && imageType != 2 && imageType != 3 &&
        imageType != 9 && imageType != 10 && imageType != 11)
        return false;

    if (width == 0 || height == 0)
        return false;

    // Reserved top 2 bits of descriptor must be 0 in standard TGA
    if ((imageDesc & 0xC0u) != 0)
        return false;

    const uint8_t alphaBits = imageDesc & 0x0Fu;
    if (alphaBits > 8)
        return false;

    const bool isColorMapped = (imageType == 1 || imageType == 9);
    const bool isGray = (imageType == 3 || imageType == 11);
    const bool isRle = (imageType >= 9);

    if (isColorMapped)
    {
        if (colorMapType != 1 || colorMapLength == 0 || pixelDepth != 8)
            return false;
        if (colorMapEntrySize != 15 && colorMapEntrySize != 16 && colorMapEntrySize != 24 && colorMapEntrySize != 32)
            return false;
    }
    else
    {
        if (colorMapType == 0 && colorMapLength != 0)
            return false;
        if (colorMapType == 1)
        {
            if (colorMapEntrySize != 15 && colorMapEntrySize != 16 && colorMapEntrySize != 24 && colorMapEntrySize != 32)
                return false;
        }
        if (isGray)
        {
            if (pixelDepth != 8 && pixelDepth != 16)
                return false;
        }
        else // True-color (type 2 or 10)
        {
            if (pixelDepth != 15 && pixelDepth != 16 && pixelDepth != 24 && pixelDepth != 32)
                return false;
        }
    }

    if (pixelDepth == 24 && alphaBits != 0)
        return false;

    const size_t cmEntryBytes = (colorMapType == 1) ? static_cast<size_t>((colorMapEntrySize + 7u) / 8u) : 0u;
    const uint64_t cmBytes = (colorMapType == 1) ? static_cast<uint64_t>(colorMapLength) * static_cast<uint64_t>(cmEntryBytes) : 0ULL;
    const uint64_t dataOffset = 18ULL + static_cast<uint64_t>(idLen) + cmBytes;
    if (dataOffset >= static_cast<uint64_t>(size))
        return false;

    const uint64_t bytesPerPixel = static_cast<uint64_t>((pixelDepth + 7u) / 8u);
    if (!isRle)
    {
        const uint64_t pixelBytes = static_cast<uint64_t>(width) * static_cast<uint64_t>(height) * bytesPerPixel;
        if (static_cast<uint64_t>(size) - dataOffset < pixelBytes)
            return false;
    }

    bool hasAlpha = false;
    if (isColorMapped)
        hasAlpha = (colorMapEntrySize == 32);
    else if (isGray)
        hasAlpha = (pixelDepth == 16 && alphaBits > 0);
    else
        hasAlpha = (pixelDepth == 32) || (pixelDepth == 16 && alphaBits > 0);

    out.width = static_cast<int>(width);
    out.height = static_cast<int>(height);
    out.bpp = static_cast<int>(pixelDepth);
    out.hasAlpha = hasAlpha;
    out.flipHorizontal = ((imageDesc & 0x10u) != 0);
    return true;
}

static inline bool probe_tga(const uint8_t* data, size_t size, SrProbeResult& out, bool& matched_sig)
{
    SrTgaHeaderInfo info;
    if (!sr_parse_tga_header(data, size, info))
        return false;
    matched_sig = true;

    out.format = "tga";
    out.origWidth = info.width;
    out.origHeight = info.height;
    out.isAnimated = false;
    out.frameCount = 1;
    out.hasAlpha = info.hasAlpha;
    out.bitDepth = 8;
    out.loopCount = 1;
    out.orientation = 1;
    return true;
}

#endif // PNM_PSD_TGA_IMAGE_H
