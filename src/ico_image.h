#ifndef ICO_IMAGE_H
#define ICO_IMAGE_H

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

static inline uint32_t sr_ico_read_le32(const uint8_t* p)
{
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

static inline int32_t sr_ico_read_le32s(const uint8_t* p)
{
    return static_cast<int32_t>(sr_ico_read_le32(p));
}

static inline void sr_ico_write_le16(uint8_t* p, uint16_t v)
{
    p[0] = static_cast<uint8_t>(v & 0xFFu);
    p[1] = static_cast<uint8_t>((v >> 8) & 0xFFu);
}

static inline void sr_ico_write_le32(uint8_t* p, uint32_t v)
{
    p[0] = static_cast<uint8_t>(v & 0xFFu);
    p[1] = static_cast<uint8_t>((v >> 8) & 0xFFu);
    p[2] = static_cast<uint8_t>((v >> 16) & 0xFFu);
    p[3] = static_cast<uint8_t>((v >> 24) & 0xFFu);
}

struct SrIcoEntryInfo
{
    uint32_t offset = 0;
    uint32_t size = 0;
    int width = 0;
    int height = 0;
    int bpp = 0;
    int bitDepth = 8;
    bool isPng = false;
    bool hasAlpha = true;
};

static inline bool sr_ico_inspect_entry(const uint8_t* data, size_t len, uint16_t icoType,
                                        const uint8_t* entry, SrIcoEntryInfo& info)
{
    info = SrIcoEntryInfo();
    const uint32_t imgSize = sr_ico_read_le32(entry + 8);
    const uint32_t imgOffset = sr_ico_read_le32(entry + 12);
    if (imgSize < 8 || imgOffset < 22 || imgOffset > len || imgSize > len - imgOffset)
        return false;

    const uint8_t* payload = data + imgOffset;
    info.offset = imgOffset;
    info.size = imgSize;

    int dirW = (entry[0] == 0) ? 256 : static_cast<int>(entry[0]);
    int dirH = (entry[1] == 0) ? 256 : static_cast<int>(entry[1]);
    int dirBpp = (icoType == 1) ? static_cast<int>(sr_read_le16(entry + 6)) : 0;

    static const uint8_t kPngSig[8] = { 0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n' };
    if (imgSize >= 24 && std::memcmp(payload, kPngSig, 8) == 0 && std::memcmp(payload + 12, "IHDR", 4) == 0)
    {
        uint32_t pw = sr_read_be32(payload + 16);
        uint32_t ph = sr_read_be32(payload + 20);
        uint8_t bd = payload[24];
        uint8_t ct = payload[25];
        if (pw == 0 || ph == 0 || pw > static_cast<uint32_t>(INT_MAX) || ph > static_cast<uint32_t>(INT_MAX))
            return false;
        info.isPng = true;
        info.width = static_cast<int>(pw);
        info.height = static_cast<int>(ph);
        info.bitDepth = (bd == 16) ? 16 : 8;
        int ch = (ct == 6) ? 4 : (ct == 2 ? 3 : (ct == 4 ? 2 : 1));
        info.bpp = ch * static_cast<int>(bd > 0 ? bd : 8);
        info.hasAlpha = (ct == 4 || ct == 6 || ct == 3);
        return true;
    }

    // DIB (BITMAPINFOHEADER)
    if (imgSize < 40)
        return false;
    uint32_t biSize = sr_ico_read_le32(payload + 0);
    if (biSize < 40 || biSize > imgSize)
        return false;
    int32_t biW = sr_ico_read_le32s(payload + 4);
    int32_t biH = sr_ico_read_le32s(payload + 8);
    uint16_t biPlanes = sr_read_le16(payload + 12);
    uint16_t biBitCount = sr_read_le16(payload + 14);
    uint32_t biCompression = sr_ico_read_le32(payload + 16);
    if (biW <= 0 || biH == 0 || biPlanes != 1)
        return false;
    if (biCompression != 0 && !(biCompression == 3 && biBitCount == 32))
        return false;
    if (biBitCount != 1 && biBitCount != 4 && biBitCount != 8 && biBitCount != 24 && biBitCount != 32)
        return false;

    int64_t absH = (biH < 0) ? -static_cast<int64_t>(biH) : static_cast<int64_t>(biH);
    int actualH = static_cast<int>(absH / 2);
    if (actualH <= 0)
        actualH = dirH;

    info.isPng = false;
    info.width = static_cast<int>(biW);
    info.height = actualH;
    info.bpp = (biBitCount > 0) ? static_cast<int>(biBitCount) : (dirBpp > 0 ? dirBpp : 32);
    info.bitDepth = 8;
    info.hasAlpha = true;
    (void)dirW;
    return true;
}

static inline bool sr_ico_select_best(const uint8_t* data, size_t len, bool& isCur, SrIcoEntryInfo& best, bool& matched_sig)
{
    matched_sig = false;
    if (!data || len < 6)
        return false;

    uint16_t reserved = sr_read_le16(data + 0);
    uint16_t type = sr_read_le16(data + 2);
    uint16_t count = sr_read_le16(data + 4);
    if (reserved != 0 || (type != 1 && type != 2) || count == 0)
        return false;

    const size_t dirEnd = 6u + static_cast<size_t>(count) * 16u;
    if (dirEnd > len)
        return false;

    // Validate that at least one directory entry has an in-bounds payload before claiming signature match
    bool foundAny = false;
    SrIcoEntryInfo chosen;
    uint64_t bestArea = 0;

    for (uint16_t i = 0; i < count; ++i)
    {
        const uint8_t* entry = data + 6u + static_cast<size_t>(i) * 16u;
        SrIcoEntryInfo cand;
        if (!sr_ico_inspect_entry(data, len, type, entry, cand))
            continue;

        const uint64_t area = static_cast<uint64_t>(cand.width) * static_cast<uint64_t>(cand.height);
        if (!foundAny ||
            area > bestArea ||
            (area == bestArea && cand.bpp > chosen.bpp) ||
            (area == bestArea && cand.bpp == chosen.bpp && cand.isPng && !chosen.isPng))
        {
            chosen = cand;
            bestArea = area;
            foundAny = true;
        }
    }

    if (!foundAny)
        return false;

    matched_sig = true;
    isCur = (type == 2);
    best = chosen;
    return true;
}

static inline bool probe_ico(const uint8_t* data, size_t size, SrProbeResult& out, bool& matched_sig)
{
    bool isCur = false;
    SrIcoEntryInfo best;
    if (!sr_ico_select_best(data, size, isCur, best, matched_sig))
        return false;

    out.format = isCur ? "cur" : "ico";
    out.origWidth = best.width;
    out.origHeight = best.height;
    out.isAnimated = false;
    out.frameCount = 1;
    out.hasAlpha = best.hasAlpha;
    out.bitDepth = best.bitDepth;
    out.loopCount = 1;
    out.orientation = 1;
    return true;
}

static inline bool sr_ico_decode_dib(const uint8_t* payload, size_t payloadSize, ncnn::Mat*& outMat, std::string& err, std::string& errCode)
{
    outMat = nullptr;
    if (!payload || payloadSize < 40)
    {
        err = "truncated ico dib header";
        errCode = "io_error";
        return false;
    }

    uint32_t biSize = sr_ico_read_le32(payload + 0);
    if (biSize < 40 || biSize > payloadSize)
    {
        err = "invalid ico dib header size";
        errCode = "io_error";
        return false;
    }

    int32_t biW = sr_ico_read_le32s(payload + 4);
    int32_t biH = sr_ico_read_le32s(payload + 8);
    uint16_t biBitCount = sr_read_le16(payload + 14);
    uint32_t biCompression = sr_ico_read_le32(payload + 16);
    uint32_t biClrUsed = sr_ico_read_le32(payload + 32);

    if (biW <= 0 || biH == 0)
    {
        err = "invalid ico dib dimensions";
        errCode = "io_error";
        return false;
    }

    const bool topDown = (biH < 0);
    const int64_t absH = topDown ? -static_cast<int64_t>(biH) : static_cast<int64_t>(biH);
    const int w = static_cast<int>(biW);
    const int h = static_cast<int>(absH / 2);
    if (w <= 0 || h <= 0)
    {
        err = "invalid ico dib height";
        errCode = "io_error";
        return false;
    }

    if (!sr_check_decode_dims(static_cast<uint64_t>(w), static_cast<uint64_t>(h), err, errCode))
        return false;

    size_t paletteOffset = static_cast<size_t>(biSize);
    size_t paletteCount = 0;
    if (biBitCount <= 8)
    {
        paletteCount = (biClrUsed > 0) ? static_cast<size_t>(biClrUsed) : (static_cast<size_t>(1) << biBitCount);
        if (paletteCount > 256)
            paletteCount = 256;
    }
    else if (biCompression == 3 && biSize == 40)
    {
        // BI_BITFIELDS stores 3 DWORD channel masks after a 40-byte BITMAPINFOHEADER
        paletteOffset += 12;
    }

    const size_t paletteBytes = paletteCount * 4u;
    if (paletteOffset > payloadSize || paletteBytes > payloadSize - paletteOffset)
    {
        err = "truncated ico palette";
        errCode = "io_error";
        return false;
    }

    const uint8_t* palette = payload + paletteOffset;
    const size_t xorOffset = paletteOffset + paletteBytes;
    const uint64_t xorRowBits = static_cast<uint64_t>(w) * static_cast<uint64_t>(biBitCount);
    const uint64_t xorStride = ((xorRowBits + 31ULL) / 32ULL) * 4ULL;
    const uint64_t xorBytes = xorStride * static_cast<uint64_t>(h);
    if (xorBytes > payloadSize - xorOffset)
    {
        err = "truncated ico pixel data";
        errCode = "io_error";
        return false;
    }

    const uint8_t* xorData = payload + xorOffset;
    const size_t andOffset = xorOffset + static_cast<size_t>(xorBytes);
    const uint64_t andStride = ((static_cast<uint64_t>(w) + 31ULL) / 32ULL) * 4ULL;
    const uint64_t andBytes = andStride * static_cast<uint64_t>(h);
    const bool hasAndMask = (andOffset <= payloadSize && andBytes <= payloadSize - andOffset);
    const uint8_t* andData = hasAndMask ? (payload + andOffset) : nullptr;

    ncnn::Mat* mat = new ncnn::Mat();
    mat->create(w, h, static_cast<size_t>(4), 4);
    if (mat->empty())
    {
        delete mat;
        err = "failed to allocate ico image buffer";
        errCode = "oom";
        return false;
    }

    uint8_t* dst = static_cast<uint8_t*>(mat->data);
    bool anyNonZeroAlpha32 = false;

    for (int y = 0; y < h; ++y)
    {
        const int srcY = topDown ? y : (h - 1 - y);
        const uint8_t* srcRow = xorData + static_cast<size_t>(srcY) * static_cast<size_t>(xorStride);
        uint8_t* dstRow = dst + static_cast<size_t>(y) * static_cast<size_t>(w) * 4u;

        if (biBitCount == 32)
        {
            for (int x = 0; x < w; ++x)
            {
                uint8_t b = srcRow[x * 4 + 0];
                uint8_t g = srcRow[x * 4 + 1];
                uint8_t r = srcRow[x * 4 + 2];
                uint8_t a = srcRow[x * 4 + 3];
                if (a != 0)
                    anyNonZeroAlpha32 = true;
                dstRow[x * 4 + 0] = r;
                dstRow[x * 4 + 1] = g;
                dstRow[x * 4 + 2] = b;
                dstRow[x * 4 + 3] = a;
            }
        }
        else if (biBitCount == 24)
        {
            for (int x = 0; x < w; ++x)
            {
                dstRow[x * 4 + 0] = srcRow[x * 3 + 2];
                dstRow[x * 4 + 1] = srcRow[x * 3 + 1];
                dstRow[x * 4 + 2] = srcRow[x * 3 + 0];
                dstRow[x * 4 + 3] = 255;
            }
        }
        else
        {
            for (int x = 0; x < w; ++x)
            {
                unsigned idx = 0;
                if (biBitCount == 8)
                    idx = srcRow[x];
                else if (biBitCount == 4)
                    idx = (x & 1) ? (srcRow[x >> 1] & 0x0Fu) : ((srcRow[x >> 1] >> 4) & 0x0Fu);
                else // 1-bit
                    idx = (srcRow[x >> 3] >> (7 - (x & 7))) & 1u;

                if (idx < paletteCount)
                {
                    dstRow[x * 4 + 0] = palette[idx * 4 + 2];
                    dstRow[x * 4 + 1] = palette[idx * 4 + 1];
                    dstRow[x * 4 + 2] = palette[idx * 4 + 0];
                }
                else
                {
                    dstRow[x * 4 + 0] = 0;
                    dstRow[x * 4 + 1] = 0;
                    dstRow[x * 4 + 2] = 0;
                }
                dstRow[x * 4 + 3] = 255;
            }
        }
    }

    // Apply 1-bit AND mask for <32bpp, or for 32bpp DIBs whose alpha channel is entirely zero
    if (biBitCount < 32 || !anyNonZeroAlpha32)
    {
        if (hasAndMask)
        {
            for (int y = 0; y < h; ++y)
            {
                const int srcY = topDown ? y : (h - 1 - y);
                const uint8_t* maskRow = andData + static_cast<size_t>(srcY) * static_cast<size_t>(andStride);
                uint8_t* dstRow = dst + static_cast<size_t>(y) * static_cast<size_t>(w) * 4u;
                for (int x = 0; x < w; ++x)
                {
                    uint8_t bit = (maskRow[x >> 3] >> (7 - (x & 7))) & 1u;
                    dstRow[x * 4 + 3] = bit ? 0 : 255;
                }
            }
        }
        else if (biBitCount == 32 && !anyNonZeroAlpha32)
        {
            const size_t n = static_cast<size_t>(w) * static_cast<size_t>(h);
            for (size_t i = 0; i < n; ++i)
                dst[i * 4 + 3] = 255;
        }
    }

    outMat = mat;
    return true;
}

#ifdef PNG_IMAGE_H

static inline bool load_ico(Task& v)
{
    if (!v.fileDate || v.fileSize <= 0)
        return false;

    const uint8_t* data = static_cast<const uint8_t*>(v.fileDate);
    const size_t len = static_cast<size_t>(v.fileSize);
    bool isCur = false;
    bool matchedSig = false;
    SrIcoEntryInfo best;
    if (!sr_ico_select_best(data, len, isCur, best, matchedSig))
        return false;

    const uint8_t* payload = data + best.offset;
    const size_t payloadSize = best.size;

    if (best.isPng)
    {
        Task sub;
        sub.fileDate = const_cast<uint8_t*>(payload);
        sub.fileSize = static_cast<int>(payloadSize);
        sub.auto_transfom = false;
        sub.first_frame_only = true;
        bool ok = load_spng(sub);
        if (!ok && sub.err_code != "oom")
            ok = load_png(sub);
        sub.fileDate = NULL;
        if (!ok || sub.inImage.empty() || !sub.inImage.front())
        {
            v.err = sub.err.empty() ? "failed to decode png payload in ico" : sub.err;
            v.err_code = (!sub.err_code.empty() && sub.err_code != "ok") ? sub.err_code : "io_error";
            sub.clear_in_image();
            return false;
        }
        v.inImage = std::move(sub.inImage);
        sub.inImage.clear();
        v.inFrame.push_back(100);
        v.bitDepth = sub.bitDepth;
        v.inBitDepth = sub.inBitDepth;
        v.iccProfile = std::move(sub.iccProfile);
    }
    else
    {
        ncnn::Mat* mat = nullptr;
        if (!sr_ico_decode_dib(payload, payloadSize, mat, v.err, v.err_code))
            return false;
        v.inImage.push_back(mat);
        v.inFrame.push_back(100);
        v.bitDepth = 8;
        v.inBitDepth = 8;
    }

    v.isAnimated = false;
    v.loop_count = 1;
    v.load_format = isCur ? "cur" : "ico";
    if (v.save_format.empty())
    {
        // CUR is read-only; ICO can round-trip only when <= 256x256
        if (!isCur && !v.inImage.empty() && v.inImage.front() &&
            v.inImage.front()->w <= 256 && v.inImage.front()->h <= 256)
            v.save_format = "ico";
        else
            v.save_format = "png";
    }
    return true;
}

static inline bool ico_save(Task& v)
{
    if (v.outImage.empty() || !v.outImage.front() || v.outImage.front()->empty())
        return false;

    ncnn::Mat& outimage = *v.outImage.front();
    if (outimage.w <= 0 || outimage.h <= 0 || (outimage.elempack != 3 && outimage.elempack != 4))
        return false;

    if (outimage.w > 256 || outimage.h > 256)
    {
        v.err = "ico output dimensions must be <= 256x256";
        v.err_code = "invalid_arg";
        return false;
    }

    // Minimal PNG-in-ICO encoding (supported by Windows Vista+, macOS, Linux, browsers, Pillow)
    Task pngTask;
    if (!spng_save_memery(pngTask, outimage.w, outimage.h, outimage.elempack,
                          static_cast<const unsigned char*>(outimage.data)))
    {
        v.err = pngTask.err.empty() ? "failed to encode png payload for ico" : pngTask.err;
        v.err_code = (!pngTask.err_code.empty() && pngTask.err_code != "ok") ? pngTask.err_code : "io_error";
        if (pngTask.out) free(pngTask.out);
        return false;
    }

    const size_t pngSize = static_cast<size_t>(pngTask.outSize);
    const size_t totalSize = 22u + pngSize;
    if (totalSize > static_cast<size_t>(INT_MAX))
    {
        free(pngTask.out);
        v.err = "ico output exceeds size limit";
        v.err_code = "oom";
        return false;
    }

    uint8_t* buf = static_cast<uint8_t*>(malloc(totalSize));
    if (!buf)
    {
        free(pngTask.out);
        v.err = "failed to allocate ico output buffer";
        v.err_code = "oom";
        return false;
    }

    // ICONDIR (6 bytes)
    sr_ico_write_le16(buf + 0, 0); // reserved
    sr_ico_write_le16(buf + 2, 1); // type = ICO
    sr_ico_write_le16(buf + 4, 1); // count = 1

    // ICONDIRENTRY (16 bytes)
    buf[6] = (outimage.w == 256) ? 0 : static_cast<uint8_t>(outimage.w);
    buf[7] = (outimage.h == 256) ? 0 : static_cast<uint8_t>(outimage.h);
    buf[8] = 0;  // color palette count
    buf[9] = 0;  // reserved
    sr_ico_write_le16(buf + 10, 1);  // color planes
    sr_ico_write_le16(buf + 12, 32); // bits per pixel
    sr_ico_write_le32(buf + 14, static_cast<uint32_t>(pngSize));
    sr_ico_write_le32(buf + 18, 22u);

    std::memcpy(buf + 22, pngTask.out, pngSize);
    free(pngTask.out);

    v.out = buf;
    v.outSize = static_cast<int>(totalSize);
    return true;
}

#endif // PNG_IMAGE_H

#endif // ICO_IMAGE_H
