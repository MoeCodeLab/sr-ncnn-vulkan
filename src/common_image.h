#ifndef COMMON_IMAGE_H
#define COMMON_IMAGE_H
#include <cstring>
#include <stdint.h>
#include <stdlib.h>

static void write_jpg_to_mem(void* writeData, void* data, int size)
{
    WriteData* write = static_cast<WriteData*>(writeData);
    if (!write || write->failed || !data || size <= 0)
        return;

    size_t add_size = static_cast<size_t>(size);
    if (add_size > SIZE_MAX - write->writeSize)
    {
        write->failed = true;
        return;
    }

    size_t needed = write->writeSize + add_size;
    if (!write->data || write->capacity < needed)
    {
        size_t new_capacity = write->capacity == 0 ? 4096 : write->capacity;
        while (new_capacity < needed)
        {
            if (new_capacity > SIZE_MAX / 2)
            {
                new_capacity = needed;
                break;
            }
            new_capacity *= 2;
        }
        void* new_ptr = std::realloc(write->data, new_capacity);
        if (!new_ptr)
        {
            write->failed = true;
            return;
        }
        write->data = static_cast<uint8_t*>(new_ptr);
        write->capacity = new_capacity;
    }
    std::memcpy(static_cast<unsigned char*>(write->data) + write->writeSize, data, add_size);
    write->writeSize = needed;
}

static int parse_tiff_exif_orientation(const uint8_t* tiff, size_t tiffLen)
{
    // TIFF header is at least 8 bytes ("II*\0" or "MM\0*" + 4-byte IFD offset)
    if (!tiff || tiffLen < 8)
        return 1;

    bool isLE = (tiff[0] == 'I' && tiff[1] == 'I');
    if (!isLE && !(tiff[0] == 'M' && tiff[1] == 'M'))
        return 1;

    auto read16 = [&](size_t offset) -> uint16_t {
        if (offset > tiffLen || tiffLen - offset < 2)
            return 0;
        return isLE
            ? static_cast<uint16_t>(static_cast<uint32_t>(tiff[offset]) | (static_cast<uint32_t>(tiff[offset + 1]) << 8))
            : static_cast<uint16_t>((static_cast<uint32_t>(tiff[offset]) << 8) | static_cast<uint32_t>(tiff[offset + 1]));
    };
    auto read32 = [&](size_t offset) -> uint32_t {
        if (offset > tiffLen || tiffLen - offset < 4)
            return 0;
        return isLE
            ? (static_cast<uint32_t>(tiff[offset]) |
               (static_cast<uint32_t>(tiff[offset + 1]) << 8) |
               (static_cast<uint32_t>(tiff[offset + 2]) << 16) |
               (static_cast<uint32_t>(tiff[offset + 3]) << 24))
            : ((static_cast<uint32_t>(tiff[offset]) << 24) |
               (static_cast<uint32_t>(tiff[offset + 1]) << 16) |
               (static_cast<uint32_t>(tiff[offset + 2]) << 8) |
               static_cast<uint32_t>(tiff[offset + 3]));
    };

    // Validate TIFF magic 42 (0x002A) and first IFD offset
    if (read16(2) != 0x002A)
        return 1;
    size_t ifdOffset = static_cast<size_t>(read32(4));
    if (ifdOffset > tiffLen || tiffLen - ifdOffset < 2)
        return 1;

    // Scan IFD entries for Orientation tag (0x0112)
    uint16_t numEntries = read16(ifdOffset);
    for (uint16_t i = 0; i < numEntries; ++i)
    {
        size_t entryOffset = ifdOffset + 2 + static_cast<size_t>(i) * 12;
        if (entryOffset > tiffLen || tiffLen - entryOffset < 12)
            break;

        uint16_t tag = read16(entryOffset);
        if (tag == 0x0112)
        {
            uint16_t val = read16(entryOffset + 8);
            return (val >= 1 && val <= 8) ? val : 1;
        }
    }
    return 1;
}

static int get_exif_orientation(const uint8_t* rawExifData, size_t len)
{
    if (!rawExifData || len < 8)
        return 1;

    // Skip optional JPEG-style 6-byte "Exif\0\0" prefix
    if (len >= 14 && std::memcmp(rawExifData, "Exif\0\0", 6) == 0)
        return parse_tiff_exif_orientation(rawExifData + 6, len - 6);

    // Pure TIFF header (PNG eXIf, WebP EXIF)
    return parse_tiff_exif_orientation(rawExifData, len);
}

static inline bool sr_is_little_endian()
{
    const uint16_t v = 1;
    return *reinterpret_cast<const uint8_t*>(&v) == 1;
}

static inline bool sr_is_valid_rgb_icc(const uint8_t* data, size_t len)
{
    if (!data || len < 128 || len > 16u * 1024u * 1024u)
        return false;
    if (std::memcmp(data + 36, "acsp", 4) != 0)
        return false;
    if (std::memcmp(data + 16, "RGB ", 4) != 0)
        return false;
    return true;
}

template <int BPP, typename MapFunc>
static inline void copy_transformed_pixels_tiled(const uint8_t* src, uint8_t* dst,
    int w, int h, int nw, int bytesPerPixel, bool useTile, MapFunc map_coord)
{
    const size_t sw = static_cast<size_t>(w);
    const size_t dnw = static_cast<size_t>(nw);
    const size_t bpp = (BPP > 0) ? static_cast<size_t>(BPP) : static_cast<size_t>(bytesPerPixel);

    auto copy_px = [&](int x, int y) {
        int nx = 0;
        int ny = 0;
        map_coord(x, y, nx, ny);
        const size_t srcIdx = static_cast<size_t>(y) * sw + static_cast<size_t>(x);
        const size_t dstIdx = static_cast<size_t>(ny) * dnw + static_cast<size_t>(nx);
        if (BPP == 4)
        {
            uint32_t v;
            std::memcpy(&v, src + srcIdx * 4u, 4u);
            std::memcpy(dst + dstIdx * 4u, &v, 4u);
        }
        else if (BPP == 3)
        {
            const uint8_t* sp = src + srcIdx * 3u;
            uint8_t* dp = dst + dstIdx * 3u;
            dp[0] = sp[0];
            dp[1] = sp[1];
            dp[2] = sp[2];
        }
        else
        {
            std::memcpy(dst + dstIdx * bpp, src + srcIdx * bpp, bpp);
        }
    };

    if (!useTile)
    {
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
                copy_px(x, y);
        return;
    }

    const int kTile = 32;
    for (int ty = 0; ty < h; ty += kTile)
    {
        const int yEnd = (ty + kTile < h) ? (ty + kTile) : h;
        for (int tx = 0; tx < w; tx += kTile)
        {
            const int xEnd = (tx + kTile < w) ? (tx + kTile) : w;
            for (int y = ty; y < yEnd; ++y)
                for (int x = tx; x < xEnd; ++x)
                    copy_px(x, y);
        }
    }
}

template <typename MapFunc>
static inline void copy_transformed_pixels(const uint8_t* src, uint8_t* dst,
    int w, int h, int nw, int bytesPerPixel, bool useTile, MapFunc map_coord)
{
    if (bytesPerPixel == 4)
        copy_transformed_pixels_tiled<4>(src, dst, w, h, nw, 4, useTile, map_coord);
    else if (bytesPerPixel == 3)
        copy_transformed_pixels_tiled<3>(src, dst, w, h, nw, 3, useTile, map_coord);
    else
        copy_transformed_pixels_tiled<0>(src, dst, w, h, nw, bytesPerPixel, useTile, map_coord);
}

// Writes oriented pixels into caller-provided `dst` buffer (must be at least srcW * srcH * bytesPerPixel bytes).
// Always outputs resulting dimensions into `dstW` and `dstH`.
static bool apply_orientation_into(const uint8_t* src, uint8_t* dst,
    int srcW, int srcH, int& dstW, int& dstH, int bytesPerPixel, int orientation)
{
    if (!src || !dst || srcW <= 0 || srcH <= 0 || bytesPerPixel <= 0)
        return false;
    if (orientation <= 1 || orientation > 8)
        return false;

    const bool swapWH = (orientation >= 5 && orientation <= 8);
    const int nw = swapWH ? srcH : srcW;
    const int nh = swapWH ? srcW : srcH;

    // Fast path for vertical flip (4): row-wise memcpy
    if (orientation == 4)
    {
        const size_t srcRowBytes = static_cast<size_t>(srcW) * static_cast<size_t>(bytesPerPixel);
        for (int y = 0; y < srcH; ++y)
        {
            std::memcpy(dst + static_cast<size_t>(srcH - 1 - y) * srcRowBytes,
                src + static_cast<size_t>(y) * srcRowBytes,
                srcRowBytes);
        }
        dstW = nw;
        dstH = nh;
        return true;
    }

    switch (orientation)
    {
    case 2:
        copy_transformed_pixels(src, dst, srcW, srcH, nw, bytesPerPixel, false,
            [srcW](int x, int y, int& nx, int& ny) { nx = srcW - 1 - x; ny = y; });
        break;
    case 3:
        copy_transformed_pixels(src, dst, srcW, srcH, nw, bytesPerPixel, false,
            [srcW, srcH](int x, int y, int& nx, int& ny) { nx = srcW - 1 - x; ny = srcH - 1 - y; });
        break;
    case 5:
        copy_transformed_pixels(src, dst, srcW, srcH, nw, bytesPerPixel, true,
            [](int x, int y, int& nx, int& ny) { nx = y; ny = x; });
        break;
    case 6:
        copy_transformed_pixels(src, dst, srcW, srcH, nw, bytesPerPixel, true,
            [srcH](int x, int y, int& nx, int& ny) { nx = srcH - 1 - y; ny = x; });
        break;
    case 7:
        copy_transformed_pixels(src, dst, srcW, srcH, nw, bytesPerPixel, true,
            [srcW, srcH](int x, int y, int& nx, int& ny) { nx = srcH - 1 - y; ny = srcW - 1 - x; });
        break;
    case 8:
        copy_transformed_pixels(src, dst, srcW, srcH, nw, bytesPerPixel, true,
            [srcW](int x, int y, int& nx, int& ny) { nx = y; ny = srcW - 1 - x; });
        break;
    default:
        return false;
    }

    dstW = nw;
    dstH = nh;
    return true;
}

static uint8_t* apply_orientation(const uint8_t* src, int& w, int& h, int bytesPerPixel, int orientation)
{
    if (!src || w <= 0 || h <= 0 || bytesPerPixel <= 0)
        return nullptr;

    if (orientation <= 1 || orientation > 8)
        return nullptr;

    const bool swapWH = (orientation >= 5 && orientation <= 8);
    const int nw = swapWH ? h : w;
    const int nh = swapWH ? w : h;

    const size_t rowBytes = static_cast<size_t>(nw) * static_cast<size_t>(bytesPerPixel);
    if (rowBytes == 0 || static_cast<size_t>(nh) > SIZE_MAX / rowBytes)
        return nullptr;

    const size_t totalBytes = rowBytes * static_cast<size_t>(nh);
    uint8_t* dst = static_cast<uint8_t*>(std::malloc(totalBytes));
    if (!dst)
        return nullptr;

    int outW = w;
    int outH = h;
    if (!apply_orientation_into(src, dst, w, h, outW, outH, bytesPerPixel, orientation))
    {
        std::free(dst);
        return nullptr;
    }
    w = outW;
    h = outH;
    return dst;
}

static inline uint32_t sr_read_be32(const uint8_t* p)
{
    return (static_cast<uint32_t>(p[0]) << 24) |
           (static_cast<uint32_t>(p[1]) << 16) |
           (static_cast<uint32_t>(p[2]) << 8) |
           static_cast<uint32_t>(p[3]);
}

static inline uint16_t sr_read_le16(const uint8_t* p)
{
    return static_cast<uint16_t>(static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8));
}

static int sr_png_find_exif_orientation(const uint8_t* data, size_t len)
{
    if (!data || len < 8)
        return 1;
    static const uint8_t sig[8] = { 0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n' };
    if (std::memcmp(data, sig, 8) != 0)
        return 1;
    size_t pos = 8;
    while (pos + 12 <= len)
    {
        uint32_t chunk_len = sr_read_be32(data + pos);
        const uint8_t* ctype = data + pos + 4;
        if (chunk_len > len - pos - 12)
            break;
        if (std::memcmp(ctype, "eXIf", 4) == 0)
        {
            return get_exif_orientation(data + pos + 8, chunk_len);
        }
        if (std::memcmp(ctype, "IEND", 4) == 0)
            break;
        pos += 12 + static_cast<size_t>(chunk_len);
    }
    return 1;
}

static bool sr_png_scan_actl(const uint8_t* data, size_t len, uint32_t& num_frames, uint32_t& num_plays, bool& first_hidden)
{
    num_frames = 1;
    num_plays = 0;
    first_hidden = false;
    if (!data || len < 8)
        return false;
    static const uint8_t sig[8] = { 0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n' };
    if (std::memcmp(data, sig, 8) != 0)
        return false;
    bool has_actl = false;
    bool seen_fctl = false;
    size_t pos = 8;
    while (pos + 12 <= len)
    {
        uint32_t chunk_len = sr_read_be32(data + pos);
        const uint8_t* ctype = data + pos + 4;
        if (chunk_len > len - pos - 12)
            break;
        if (std::memcmp(ctype, "acTL", 4) == 0 && chunk_len == 8)
        {
            uint32_t nf = sr_read_be32(data + pos + 8);
            uint32_t np = sr_read_be32(data + pos + 12);
            if (nf >= 1u && nf <= 0x7fffffffu && np <= 0x7fffffffu)
            {
                num_frames = nf;
                num_plays = np;
                has_actl = true;
            }
        }
        else if (std::memcmp(ctype, "fcTL", 4) == 0)
        {
            seen_fctl = true;
        }
        else if (std::memcmp(ctype, "IDAT", 4) == 0 || std::memcmp(ctype, "IEND", 4) == 0)
        {
            break;
        }
        pos += 12 + static_cast<size_t>(chunk_len);
    }
    if (has_actl)
        first_hidden = !seen_fctl;
    return has_actl;
}

static bool sr_gif_scan_info(const uint8_t* data, size_t len, int& width, int& height, int& frame_count, int& loop_count, bool& has_alpha, bool* out_has_dispose_prev = nullptr)
{
    width = 0;
    height = 0;
    frame_count = 0;
    loop_count = 1;
    has_alpha = false;
    if (out_has_dispose_prev)
        *out_has_dispose_prev = false;
    if (!data || len < 14)
        return false;
    if (std::memcmp(data, "GIF87a", 6) != 0 && std::memcmp(data, "GIF89a", 6) != 0)
        return false;

    width = static_cast<int>(sr_read_le16(data + 6));
    height = static_cast<int>(sr_read_le16(data + 8));
    if (width <= 0 || height <= 0)
        return false;

    uint8_t packed = data[10];
    size_t pos = 13;
    if (packed & 0x80)
    {
        size_t gct_size = static_cast<size_t>(3u) * (static_cast<size_t>(1u) << ((packed & 0x07) + 1));
        if (gct_size > len - pos)
            return false;
        pos += gct_size;
    }

    bool has_netscape_loop = false;
    int raw_repeat = 0;

    while (pos < len)
    {
        uint8_t intro = data[pos++];
        if (intro == 0x3B) // Trailer
            break;
        if (intro == 0x2C) // Image Descriptor
        {
            if (len - pos < 9)
                break;
            uint8_t img_packed = data[pos + 8];
            pos += 9;
            if (img_packed & 0x80)
            {
                size_t lct_size = static_cast<size_t>(3u) * (static_cast<size_t>(1u) << ((img_packed & 0x07) + 1));
                if (lct_size > len - pos)
                    break;
                pos += lct_size;
            }
            if (pos >= len)
                break;
            pos += 1; // LZW minimum code size
            while (pos < len)
            {
                uint8_t sub_len = data[pos++];
                if (sub_len == 0)
                    break;
                if (sub_len > len - pos)
                {
                    pos = len;
                    break;
                }
                pos += sub_len;
            }
            frame_count++;
        }
        else if (intro == 0x21) // Extension
        {
            if (pos >= len)
                break;
            uint8_t label = data[pos++];
            if (label == 0xF9 && pos + 5 <= len && data[pos] == 4)
            {
                if (data[pos + 1] & 0x01)
                    has_alpha = true;
                if (out_has_dispose_prev && (((data[pos + 1] >> 2) & 0x07) == 3))
                    *out_has_dispose_prev = true;
            }
            if (label == 0xFF && pos + 12 <= len && data[pos] == 11)
            {
                bool is_netscape = (std::memcmp(data + pos + 1, "NETSCAPE2.0", 11) == 0) ||
                                   (std::memcmp(data + pos + 1, "ANIMEXTS1.0", 11) == 0);
                size_t sub_pos = pos + 12;
                if (is_netscape && sub_pos + 4 <= len && data[sub_pos] == 3 && data[sub_pos + 1] == 1)
                {
                    raw_repeat = static_cast<int>(sr_read_le16(data + sub_pos + 2));
                    has_netscape_loop = true;
                }
            }
            while (pos < len)
            {
                uint8_t sub_len = data[pos++];
                if (sub_len == 0)
                    break;
                if (sub_len > len - pos)
                {
                    pos = len;
                    break;
                }
                pos += sub_len;
            }
        }
        else
        {
            break;
        }
    }

    if (frame_count <= 0)
        return false;
    if (frame_count <= 1)
        loop_count = 1;
    else if (has_netscape_loop)
        loop_count = (raw_repeat == 0) ? 0 : (raw_repeat + 1);
    else
        loop_count = 1;
    return true;
}

#endif // COMMON_IMAGE_H
