#ifndef GIF_IMAGE_H
#define GIF_IMAGE_H

#include "sr_main.h"
#include "exoquant.h"

#include <algorithm>
#include <climits>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace sr_gif_detail {

static inline void write_u16_le(std::vector<uint8_t>& out, uint16_t v)
{
    out.push_back(static_cast<uint8_t>(v & 0xFFu));
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
}

// GIF89a variable-width LZW encoder (2..12 bits) with O(1) table clear.
class GifLzwEncoder
{
public:
    static constexpr uint32_t kHashSize = 8192u;
    static constexpr uint32_t kHashMask = kHashSize - 1u;
    static constexpr uint16_t kMaxCode = 4096u;

    GifLzwEncoder()
        : stamps_(kHashSize, 0u), keys_(kHashSize, 0u), codes_(kHashSize, 0u), gen_(1u)
    {
    }

    void encode(const uint8_t* indices, size_t count, int minCodeSize, std::vector<uint8_t>& out)
    {
        if (minCodeSize < 2)
            minCodeSize = 2;
        if (minCodeSize > 8)
            minCodeSize = 8;

        out.push_back(static_cast<uint8_t>(minCodeSize));

        const uint16_t clearCode = static_cast<uint16_t>(1u << minCodeSize);
        const uint16_t eoiCode = static_cast<uint16_t>(clearCode + 1u);
        uint16_t nextCode = static_cast<uint16_t>(clearCode + 2u);
        int codeSize = minCodeSize + 1;

        uint32_t bitBuf = 0u;
        int bitCount = 0;
        uint8_t subBlock[255];
        int subLen = 0;

        auto flushSubBlock = [&]() {
            if (subLen > 0)
            {
                out.push_back(static_cast<uint8_t>(subLen));
                out.insert(out.end(), subBlock, subBlock + subLen);
                subLen = 0;
            }
        };

        auto emitCode = [&](uint16_t code, int bits) {
            bitBuf |= (static_cast<uint32_t>(code) << bitCount);
            bitCount += bits;
            while (bitCount >= 8)
            {
                subBlock[subLen++] = static_cast<uint8_t>(bitBuf & 0xFFu);
                bitBuf >>= 8;
                bitCount -= 8;
                if (subLen == 255)
                    flushSubBlock();
            }
        };

        auto resetTable = [&]() {
            ++gen_;
            if (gen_ == 0u)
            {
                std::fill(stamps_.begin(), stamps_.end(), 0u);
                gen_ = 1u;
            }
            nextCode = static_cast<uint16_t>(clearCode + 2u);
            codeSize = minCodeSize + 1;
        };

        resetTable();
        emitCode(clearCode, codeSize);

        if (count > 0)
        {
            uint16_t prefix = indices[0];
            for (size_t i = 1; i < count; ++i)
            {
                const uint8_t suffix = indices[i];
                const uint32_t key = (static_cast<uint32_t>(prefix) << 8) | static_cast<uint32_t>(suffix);
                uint32_t slot = ((key * 2654435761u) >> 19) & kHashMask;
                bool found = false;
                while (stamps_[slot] == gen_)
                {
                    if (keys_[slot] == key)
                    {
                        prefix = codes_[slot];
                        found = true;
                        break;
                    }
                    slot = (slot + 1u) & kHashMask;
                }

                if (!found)
                {
                    emitCode(prefix, codeSize);
                    if (nextCode < kMaxCode)
                    {
                        stamps_[slot] = gen_;
                        keys_[slot] = key;
                        codes_[slot] = nextCode;
                        if (nextCode == static_cast<uint16_t>(1u << codeSize) && codeSize < 12)
                            ++codeSize;
                        ++nextCode;
                    }
                    else
                    {
                        emitCode(clearCode, codeSize);
                        resetTable();
                    }
                    prefix = suffix;
                }
            }

            emitCode(prefix, codeSize);
            if (nextCode == static_cast<uint16_t>(1u << codeSize) && codeSize < 12)
                ++codeSize;
        }

        emitCode(eoiCode, codeSize);

        if (bitCount > 0)
        {
            subBlock[subLen++] = static_cast<uint8_t>(bitBuf & 0xFFu);
            if (subLen == 255)
                flushSubBlock();
        }
        flushSubBlock();
        out.push_back(0x00u); // Block terminator
    }

private:
    std::vector<uint32_t> stamps_;
    std::vector<uint32_t> keys_;
    std::vector<uint16_t> codes_;
    uint32_t gen_;
};

static inline int calc_color_table_bits(int numEntries)
{
    int bits = 1;
    while ((1 << bits) < numEntries && bits < 8)
        ++bits;
    return bits;
}

static inline int clamp_i(int v, int lo, int hi)
{
    return (v < lo) ? lo : ((v > hi) ? hi : v);
}

// Fast exact-key nearest palette color lookup using ExoQuant perceptual RGB weights (5^2=25, 6^2=36, 4^2=16).
struct PaletteLookupCache
{
    static constexpr size_t kCacheSize = 16384u;
    static constexpr size_t kCacheMask = kCacheSize - 1u;

    std::vector<uint32_t> cacheKeys;
    std::vector<uint8_t> cacheVals;
    int numColors = 0;
    uint8_t palR[256];
    uint8_t palG[256];
    uint8_t palB[256];

    void init(const uint8_t* palRGB, int count)
    {
        numColors = clamp_i(count, 0, 256);
        for (int i = 0; i < numColors; ++i)
        {
            palR[i] = palRGB[i * 3 + 0];
            palG[i] = palRGB[i * 3 + 1];
            palB[i] = palRGB[i * 3 + 2];
        }
        cacheKeys.assign(kCacheSize, 0xFFFFFFFFu);
        cacheVals.assign(kCacheSize, 0u);
    }

    uint8_t findNearest(int r, int g, int b)
    {
        const uint32_t key = static_cast<uint32_t>(r) | (static_cast<uint32_t>(g) << 8) | (static_cast<uint32_t>(b) << 16);
        const size_t slot = ((key * 2654435761u) >> 18) & kCacheMask;
        if (cacheKeys[slot] == key)
            return cacheVals[slot];

        int bestIdx = 0;
        int bestDist = INT_MAX;
        for (int i = 0; i < numColors; ++i)
        {
            const int dr = r - static_cast<int>(palR[i]);
            const int dg = g - static_cast<int>(palG[i]);
            const int db = b - static_cast<int>(palB[i]);
            const int dist = dr * dr * 25 + dg * dg * 36 + db * db * 16;
            if (dist < bestDist)
            {
                bestDist = dist;
                bestIdx = i;
                if (dist == 0)
                    break;
            }
        }
        cacheKeys[slot] = key;
        cacheVals[slot] = static_cast<uint8_t>(bestIdx);
        return static_cast<uint8_t>(bestIdx);
    }
};

// Serpentine Floyd-Steinberg error diffusion for high-quality single-frame GIFs.
static void dither_floyd_steinberg(
    const uint8_t* rectRGBA,
    int rw,
    int rh,
    const uint8_t* palRGB,
    int numOpaqueColors,
    bool hasTrans,
    uint8_t transIdx,
    uint8_t* outIndices)
{
    PaletteLookupCache lookup;
    lookup.init(palRGB, numOpaqueColors);

    const size_t stride = static_cast<size_t>(rw + 2) * 3u;
    std::vector<int> curErr(stride, 0);
    std::vector<int> nxtErr(stride, 0);

    for (int y = 0; y < rh; ++y)
    {
        std::fill(nxtErr.begin(), nxtErr.end(), 0);
        const bool rtl = (y & 1) != 0;
        const int xStart = rtl ? (rw - 1) : 0;
        const int xEnd = rtl ? -1 : rw;
        const int xStep = rtl ? -1 : 1;

        for (int x = xStart; x != xEnd; x += xStep)
        {
            const size_t pixIdx = static_cast<size_t>(y) * static_cast<size_t>(rw) + static_cast<size_t>(x);
            const uint8_t* px = rectRGBA + pixIdx * 4u;
            if (hasTrans && px[3] == 0u)
            {
                outIndices[pixIdx] = transIdx;
                continue;
            }

            const size_t eIdx = static_cast<size_t>(x + 1) * 3u;
            const int r = clamp_i(static_cast<int>(px[0]) + (curErr[eIdx + 0] / 16), 0, 255);
            const int g = clamp_i(static_cast<int>(px[1]) + (curErr[eIdx + 1] / 16), 0, 255);
            const int b = clamp_i(static_cast<int>(px[2]) + (curErr[eIdx + 2] / 16), 0, 255);

            const uint8_t best = lookup.findNearest(r, g, b);
            outIndices[pixIdx] = best;

            // Clamp propagated error to suppress color bleeding across high-contrast edges.
            const int er = clamp_i(r - static_cast<int>(lookup.palR[best]), -32, 32);
            const int eg = clamp_i(g - static_cast<int>(lookup.palG[best]), -32, 32);
            const int eb = clamp_i(b - static_cast<int>(lookup.palB[best]), -32, 32);

            if (er == 0 && eg == 0 && eb == 0)
                continue;

            const size_t eFwd = static_cast<size_t>(x + 1 + xStep) * 3u;
            const size_t eBwd = static_cast<size_t>(x + 1 - xStep) * 3u;

            curErr[eFwd + 0] += er * 7;
            curErr[eFwd + 1] += eg * 7;
            curErr[eFwd + 2] += eb * 7;

            nxtErr[eBwd + 0] += er * 3;
            nxtErr[eBwd + 1] += eg * 3;
            nxtErr[eBwd + 2] += eb * 3;

            nxtErr[eIdx + 0] += er * 5;
            nxtErr[eIdx + 1] += eg * 5;
            nxtErr[eIdx + 2] += eb * 5;

            nxtErr[eFwd + 0] += er;
            nxtErr[eFwd + 1] += eg;
            nxtErr[eFwd + 2] += eb;
        }
        curErr.swap(nxtErr);
    }
}

struct EncodedFrame
{
    int x = 0;
    int y = 0;
    int w = 0;
    int h = 0;
    int delayCs = 0;
    uint8_t disposal = 0;
    bool hasTrans = false;
    uint8_t transIdx = 0;
    int colorTableBits = 1; // 1..8 -> 2..256 entries
    std::vector<uint8_t> paletteRGB; // (1 << colorTableBits) * 3 bytes
    std::vector<uint8_t> indices;
};

static bool quantize_subframe(
    const uint8_t* rectRGBA,
    int rx,
    int ry,
    int rw,
    int rh,
    int maxColors,
    int bitsPerChannel,
    int optIter,
    bool useDither,
    bool useFloydSteinberg,
    bool forceTransSlot,
    EncodedFrame& outFrame)
{
    const size_t rectPixels = static_cast<size_t>(rw) * static_cast<size_t>(rh);
    std::vector<uint8_t> opaquePixels;
    opaquePixels.reserve(rectPixels * 4u);

    bool anyTrans = false;
    for (size_t i = 0; i < rectPixels; ++i)
    {
        const uint8_t* p = rectRGBA + i * 4u;
        if (p[3] == 0u)
        {
            anyTrans = true;
        }
        else
        {
            opaquePixels.push_back(p[0]);
            opaquePixels.push_back(p[1]);
            opaquePixels.push_back(p[2]);
            opaquePixels.push_back(255u);
        }
    }

    const bool hasTrans = anyTrans || forceTransSlot;
    outFrame.x = rx;
    outFrame.y = ry;
    outFrame.w = rw;
    outFrame.h = rh;
    outFrame.hasTrans = hasTrans;
    outFrame.indices.assign(rectPixels, 0u);

    // Completely transparent frame/sub-rect (e.g. duplicate animated frame)
    if (opaquePixels.empty())
    {
        outFrame.hasTrans = true;
        outFrame.transIdx = 0u;
        outFrame.colorTableBits = 1; // 2 entries
        outFrame.paletteRGB.assign(2u * 3u, 0u);
        return true;
    }

    int maxOpaque = hasTrans ? (maxColors - 1) : maxColors;
    if (maxOpaque < 1)
        maxOpaque = 1;
    if (maxOpaque > 256)
        maxOpaque = 256;

    exq_data* exq = exq_init();
    if (!exq)
        return false;
    exq_no_transparency(exq);
    exq_set_bits_per_channel(exq, bitsPerChannel);

    const size_t opaqueCount = opaquePixels.size() / 4u;
    // Feed in chunks so int nPixels never overflows on huge frames.
    size_t offset = 0;
    while (offset < opaqueCount)
    {
        const size_t chunk = std::min<size_t>(opaqueCount - offset, static_cast<size_t>(INT_MAX / 4));
        exq_feed(exq, opaquePixels.data() + offset * 4u, static_cast<int>(chunk));
        if (exq->failed)
        {
            exq_free(exq);
            return false;
        }
        offset += chunk;
    }

    exq_quantize(exq, maxOpaque);
    if (exq->failed || exq->numColors <= 0)
    {
        exq_free(exq);
        return false;
    }
    exq_optimize_palette(exq, optIter);

    const int numOpaque = exq->numColors;
    uint8_t palRGBA[256 * 4];
    std::memset(palRGBA, 0, sizeof(palRGBA));
    exq_get_palette(exq, palRGBA, numOpaque);

    const int totalSlots = hasTrans ? (numOpaque + 1) : numOpaque;
    const int tableBits = calc_color_table_bits(totalSlots);
    const int tableSize = 1 << tableBits;
    outFrame.colorTableBits = tableBits;
    outFrame.paletteRGB.assign(static_cast<size_t>(tableSize) * 3u, 0u);
    for (int i = 0; i < numOpaque; ++i)
    {
        outFrame.paletteRGB[static_cast<size_t>(i) * 3u + 0u] = palRGBA[i * 4 + 0];
        outFrame.paletteRGB[static_cast<size_t>(i) * 3u + 1u] = palRGBA[i * 4 + 1];
        outFrame.paletteRGB[static_cast<size_t>(i) * 3u + 2u] = palRGBA[i * 4 + 2];
    }
    outFrame.transIdx = hasTrans ? static_cast<uint8_t>(numOpaque) : 0u;

    if (useDither && useFloydSteinberg)
    {
        dither_floyd_steinberg(
            rectRGBA, rw, rh,
            outFrame.paletteRGB.data(), numOpaque,
            hasTrans, outFrame.transIdx,
            outFrame.indices.data());
    }
    else
    {
        // Map via ExoQuant (ordered Bayer 2x2 or nearest), then stamp transparent pixels cleanly.
        if (useDither)
        {
            exq_map_image_ordered_offset(exq, rw, rh, rx, ry, rectRGBA, outFrame.indices.data());
        }
        else
        {
            const size_t maxChunk = static_cast<size_t>(INT_MAX / 4);
            size_t mapped = 0;
            while (mapped < rectPixels)
            {
                const size_t chunk = std::min(rectPixels - mapped, maxChunk);
                exq_map_image(exq, static_cast<int>(chunk), rectRGBA + mapped * 4u, outFrame.indices.data() + mapped);
                mapped += chunk;
            }
        }

        if (hasTrans)
        {
            for (size_t i = 0; i < rectPixels; ++i)
            {
                if (rectRGBA[i * 4u + 3u] == 0u)
                    outFrame.indices[i] = outFrame.transIdx;
            }
        }
    }

    exq_free(exq);
    return true;
}

static inline bool pixel_within_fuzz(const uint8_t* a, const uint8_t* b, int fuzz)
{
    if (a[3] != b[3])
        return false;
    if (a[3] == 0u)
        return true;
    if (fuzz <= 0)
        return a[0] == b[0] && a[1] == b[1] && a[2] == b[2];
    const int dr = std::abs(static_cast<int>(a[0]) - static_cast<int>(b[0]));
    const int dg = std::abs(static_cast<int>(a[1]) - static_cast<int>(b[1]));
    const int db = std::abs(static_cast<int>(a[2]) - static_cast<int>(b[2]));
    return dr <= fuzz && dg <= fuzz && db <= fuzz;
}

static void convert_mat_to_binary_rgba(const ncnn::Mat& mat, std::vector<uint8_t>& dst)
{
    const size_t pixels = static_cast<size_t>(mat.w) * static_cast<size_t>(mat.h);
    dst.resize(pixels * 4u);
    const uint8_t* src = static_cast<const uint8_t*>(mat.data);
    if (mat.elempack == 4)
    {
        for (size_t i = 0; i < pixels; ++i)
        {
            const uint8_t a = src[i * 4u + 3u];
            if (a >= 128u)
            {
                dst[i * 4u + 0u] = src[i * 4u + 0u];
                dst[i * 4u + 1u] = src[i * 4u + 1u];
                dst[i * 4u + 2u] = src[i * 4u + 2u];
                dst[i * 4u + 3u] = 255u;
            }
            else
            {
                dst[i * 4u + 0u] = 0u;
                dst[i * 4u + 1u] = 0u;
                dst[i * 4u + 2u] = 0u;
                dst[i * 4u + 3u] = 0u;
            }
        }
    }
    else
    {
        for (size_t i = 0; i < pixels; ++i)
        {
            dst[i * 4u + 0u] = src[i * 3u + 0u];
            dst[i * 4u + 1u] = src[i * 3u + 1u];
            dst[i * 4u + 2u] = src[i * 3u + 2u];
            dst[i * 4u + 3u] = 255u;
        }
    }
}

static void apply_encoded_frame_to_canvas(
    const EncodedFrame& ef,
    int canvasW,
    std::vector<uint8_t>& canvasRGBA)
{
    for (int row = 0; row < ef.h; ++row)
    {
        const size_t dstRow = static_cast<size_t>(ef.y + row) * static_cast<size_t>(canvasW) + static_cast<size_t>(ef.x);
        const size_t srcRow = static_cast<size_t>(row) * static_cast<size_t>(ef.w);
        for (int col = 0; col < ef.w; ++col)
        {
            const uint8_t idx = ef.indices[srcRow + static_cast<size_t>(col)];
            if (ef.hasTrans && idx == ef.transIdx)
                continue;
            uint8_t* dst = canvasRGBA.data() + (dstRow + static_cast<size_t>(col)) * 4u;
            dst[0] = ef.paletteRGB[static_cast<size_t>(idx) * 3u + 0u];
            dst[1] = ef.paletteRGB[static_cast<size_t>(idx) * 3u + 1u];
            dst[2] = ef.paletteRGB[static_cast<size_t>(idx) * 3u + 2u];
            dst[3] = 255u;
        }
    }
}

} // namespace sr_gif_detail

static inline bool gif_save(Task& v)
{
    using namespace sr_gif_detail;

    if (v.outImage.empty() || !v.outImage.front() || v.outImage.front()->empty())
        return false;

    const ncnn::Mat* firstMat = v.outImage.front();
    const int canvasW = firstMat->w;
    const int canvasH = firstMat->h;
    if (canvasW <= 0 || canvasH <= 0 || canvasW > 65535 || canvasH > 65535)
    {
        v.err = "gif dimensions exceed maximum 65535 limit";
        v.err_code = "invalid_arg";
        return false;
    }

    const size_t frameCount = v.outImage.size();
    const size_t canvasPixels = static_cast<size_t>(canvasW) * static_cast<size_t>(canvasH);

    // Collect frame pointers & validate uniform dimensions / channels
    std::vector<const ncnn::Mat*> mats;
    mats.reserve(frameCount);
    for (std::list<ncnn::Mat*>::const_iterator it = v.outImage.begin(); it != v.outImage.end(); ++it)
    {
        const ncnn::Mat* m = *it;
        if (!m || m->empty() || m->w != canvasW || m->h != canvasH || (m->elempack != 3 && m->elempack != 4))
        {
            v.err = "invalid frame dimensions or channels for gif encoding";
            v.err_code = "invalid_arg";
            return false;
        }
        mats.push_back(m);
    }

    // Collect frame delays (ms)
    std::vector<int> delaysMs(frameCount, 100);
    {
        size_t idx = 0;
        for (std::list<int>::const_iterator it = v.inFrame.begin(); it != v.inFrame.end() && idx < frameCount; ++it, ++idx)
            delaysMs[idx] = (*it >= 0) ? *it : 0;
    }

    // Map quality (1..100, default 90) to quantization / dithering / delta parameters
    const int quality = clamp_i(v.gif_quality, 1, 100);
    const int maxColors = (quality >= 75) ? 256 : std::max(16, (quality * 256) / 75);
    const int bitsPerChannel = (quality >= 85 && canvasPixels <= 262144u) ? 8 : ((quality >= 50) ? 7 : 6);
    const int optIter = (quality >= 85) ? 4 : 2;
    const bool useDither = (quality >= 30);
    const bool isAnimated = (frameCount > 1);
    const bool useFloydSteinberg = (!isAnimated && quality >= 60);
    const int deltaFuzz = (quality >= 90) ? 0 : std::min(12, (90 - quality) / 6);

    // Pre-scan animated frames to check if any opaque pixel becomes transparent later.
    // If so, use Disposal=2 (Restore to Background) on every frame so canvas starts clean
    // transparent before each frame (100% consistent across stb_image, Pillow, and browsers).
    bool anyNeedsClear = false;
    if (isAnimated)
    {
        std::vector<uint8_t> prevAlpha(canvasPixels, 0u);
        for (size_t f = 0; f < frameCount && !anyNeedsClear; ++f)
        {
            const ncnn::Mat* m = mats[f];
            if (m->elempack == 3)
            {
                std::fill(prevAlpha.begin(), prevAlpha.end(), 1u);
                continue;
            }
            const uint8_t* src = static_cast<const uint8_t*>(m->data);
            for (size_t i = 0; i < canvasPixels; ++i)
            {
                const uint8_t opaque = (src[i * 4u + 3u] >= 128u) ? 1u : 0u;
                if (f > 0 && prevAlpha[i] && !opaque)
                {
                    anyNeedsClear = true;
                    break;
                }
                prevAlpha[i] = opaque;
            }
        }
    }

    // Convert delays from ms to centiseconds with cumulative rounding error diffusion.
    std::vector<int> delaysCs(frameCount, 0);
    if (isAnimated)
    {
        int64_t accMs = 0;
        for (size_t f = 0; f < frameCount; ++f)
        {
            const int ms = delaysMs[f];
            if (ms <= 0)
            {
                delaysCs[f] = 0;
                continue;
            }
            accMs += static_cast<int64_t>(ms);
            int64_t cs64 = (accMs + 5) / 10;
            if (cs64 < 0) cs64 = 0;
            if (cs64 > 65535) cs64 = 65535;
            int cs = static_cast<int>(cs64);
            accMs -= static_cast<int64_t>(cs) * 10;
            if (accMs > 655350) accMs = 655350;
            delaysCs[f] = cs;
        }
    }

    // Encode all frames (quantization + bounding-box crop + delta transparency)
    std::vector<EncodedFrame> encodedFrames(frameCount);
    std::vector<uint8_t> currRGBA;
    std::vector<uint8_t> renderedCanvas(canvasPixels * 4u, 0u);
    std::vector<uint8_t> subRGBA;

    for (size_t f = 0; f < frameCount; ++f)
    {
        convert_mat_to_binary_rgba(*mats[f], currRGBA);

        int minX = canvasW, minY = canvasH, maxX = -1, maxY = -1;
        if (f == 0 || anyNeedsClear)
        {
            if (anyNeedsClear)
            {
                // Crop to tight bounding box of opaque pixels; transparent pixels stay transparent.
                for (int y = 0; y < canvasH; ++y)
                {
                    const uint8_t* row = currRGBA.data() + static_cast<size_t>(y) * static_cast<size_t>(canvasW) * 4u;
                    for (int x = 0; x < canvasW; ++x)
                    {
                        if (row[x * 4 + 3] != 0u)
                        {
                            if (x < minX) minX = x;
                            if (x > maxX) maxX = x;
                            if (y < minY) minY = y;
                            if (y > maxY) maxY = y;
                        }
                    }
                }
            }
            else
            {
                minX = 0; minY = 0; maxX = canvasW - 1; maxY = canvasH - 1;
            }
        }
        else
        {
            // Keep mode (disposal=1): diff against the actual quantized canvas from previous frame.
            for (int y = 0; y < canvasH; ++y)
            {
                const size_t rowOff = static_cast<size_t>(y) * static_cast<size_t>(canvasW) * 4u;
                const uint8_t* cRow = currRGBA.data() + rowOff;
                const uint8_t* pRow = renderedCanvas.data() + rowOff;
                for (int x = 0; x < canvasW; ++x)
                {
                    if (!pixel_within_fuzz(cRow + x * 4, pRow + x * 4, deltaFuzz))
                    {
                        if (x < minX) minX = x;
                        if (x > maxX) maxX = x;
                        if (y < minY) minY = y;
                        if (y > maxY) maxY = y;
                    }
                }
            }
        }

        EncodedFrame& ef = encodedFrames[f];
        ef.delayCs = delaysCs[f];
        ef.disposal = !isAnimated ? 0u : (anyNeedsClear ? 2u : 1u);

        if (maxX < minX || maxY < minY)
        {
            // Completely unchanged (or completely transparent) frame: emit minimal 1x1 transparent sub-frame.
            ef.x = 0;
            ef.y = 0;
            ef.w = 1;
            ef.h = 1;
            ef.hasTrans = true;
            ef.transIdx = 0u;
            ef.colorTableBits = 1;
            ef.paletteRGB.assign(2u * 3u, 0u);
            ef.indices.assign(1u, 0u);
            continue;
        }

        const int rx = minX;
        const int ry = minY;
        const int rw = maxX - minX + 1;
        const int rh = maxY - minY + 1;

        subRGBA.resize(static_cast<size_t>(rw) * static_cast<size_t>(rh) * 4u);
        for (int row = 0; row < rh; ++row)
        {
            const size_t srcOff = (static_cast<size_t>(ry + row) * static_cast<size_t>(canvasW) + static_cast<size_t>(rx)) * 4u;
            const size_t dstOff = static_cast<size_t>(row) * static_cast<size_t>(rw) * 4u;
            const uint8_t* cRow = currRGBA.data() + srcOff;
            uint8_t* dRow = subRGBA.data() + dstOff;

            if (f > 0 && !anyNeedsClear)
            {
                const uint8_t* pRow = renderedCanvas.data() + srcOff;
                for (int col = 0; col < rw; ++col)
                {
                    if (pixel_within_fuzz(cRow + col * 4, pRow + col * 4, deltaFuzz))
                    {
                        dRow[col * 4 + 0] = 0u;
                        dRow[col * 4 + 1] = 0u;
                        dRow[col * 4 + 2] = 0u;
                        dRow[col * 4 + 3] = 0u;
                    }
                    else
                    {
                        std::memcpy(dRow + col * 4, cRow + col * 4, 4u);
                    }
                }
            }
            else
            {
                std::memcpy(dRow, cRow, static_cast<size_t>(rw) * 4u);
            }
        }

        // For Disposal=2 animations, always include a transparent index in GCE so decoders clear to transparent.
        const bool forceTransSlot = anyNeedsClear;
        if (!quantize_subframe(
                subRGBA.data(), rx, ry, rw, rh,
                maxColors, bitsPerChannel, optIter,
                useDither, useFloydSteinberg, forceTransSlot, ef))
        {
            v.err = "gif quantization failed";
            v.err_code = "oom";
            return false;
        }

        if (!anyNeedsClear && isAnimated)
        {
            if (f == 0)
                std::fill(renderedCanvas.begin(), renderedCanvas.end(), 0u);
            apply_encoded_frame_to_canvas(ef, canvasW, renderedCanvas);
        }
    }

    // Serialize GIF89a bitstream to memory
    std::vector<uint8_t> out;
    out.reserve(std::max<size_t>(4096u, canvasPixels / 2u));

    // 1. Header ("GIF89a")
    static const uint8_t kGifHeader[6] = { 'G', 'I', 'F', '8', '9', 'a' };
    out.insert(out.end(), kGifHeader, kGifHeader + 6);

    // 2. Logical Screen Descriptor (using Frame 0's palette as Global Color Table)
    const EncodedFrame& f0 = encodedFrames[0];
    write_u16_le(out, static_cast<uint16_t>(canvasW));
    write_u16_le(out, static_cast<uint16_t>(canvasH));
    const uint8_t gctSizeField = static_cast<uint8_t>((f0.colorTableBits - 1) & 0x07);
    const uint8_t lsdPacked = static_cast<uint8_t>(0x80u | (7u << 4) | gctSizeField);
    out.push_back(lsdPacked);
    out.push_back(f0.hasTrans ? f0.transIdx : 0u); // Background Color Index
    out.push_back(0u);                             // Pixel Aspect Ratio

    // 3. Global Color Table (Frame 0)
    out.insert(out.end(), f0.paletteRGB.begin(), f0.paletteRGB.end());

    // 4. NETSCAPE2.0 Application Extension (animated GIF loop count)
    // sr-vulkan unified loop_count semantics:
    //   0 = infinite loop (NETSCAPE repeat=0)
    //   1 = play once (omit NETSCAPE2.0)
    //   N (>1) = total N plays (NETSCAPE repeat = N - 1)
    if (isAnimated && v.loop_count != 1)
    {
        const uint16_t repeat = (v.loop_count <= 0)
            ? 0u
            : static_cast<uint16_t>(std::min(65535, v.loop_count - 1));
        static const uint8_t kNetscapeHeader[16] = {
            0x21u, 0xFFu, 0x0Bu,
            'N', 'E', 'T', 'S', 'C', 'A', 'P', 'E', '2', '.', '0',
            0x03u, 0x01u
        };
        out.insert(out.end(), kNetscapeHeader, kNetscapeHeader + 16);
        write_u16_le(out, repeat);
        out.push_back(0x00u);
    }

    // 5. Frames: Graphic Control Extension + Image Descriptor + Optional LCT + LZW Data
    GifLzwEncoder lzw;
    for (size_t f = 0; f < frameCount; ++f)
    {
        const EncodedFrame& ef = encodedFrames[f];

        // Write Graphic Control Extension whenever animated or transparent
        if (isAnimated || ef.hasTrans)
        {
            out.push_back(0x21u);
            out.push_back(0xF9u);
            out.push_back(0x04u);
            const uint8_t gcePacked = static_cast<uint8_t>(((ef.disposal & 0x07u) << 2) | (ef.hasTrans ? 0x01u : 0x00u));
            out.push_back(gcePacked);
            write_u16_le(out, static_cast<uint16_t>(ef.delayCs));
            out.push_back(ef.hasTrans ? ef.transIdx : 0u);
            out.push_back(0x00u);
        }

        // Image Descriptor
        out.push_back(0x2Cu);
        write_u16_le(out, static_cast<uint16_t>(ef.x));
        write_u16_le(out, static_cast<uint16_t>(ef.y));
        write_u16_le(out, static_cast<uint16_t>(ef.w));
        write_u16_le(out, static_cast<uint16_t>(ef.h));

        const bool writeLct = (f > 0);
        if (writeLct)
        {
            const uint8_t lctSizeField = static_cast<uint8_t>((ef.colorTableBits - 1) & 0x07);
            out.push_back(static_cast<uint8_t>(0x80u | lctSizeField));
            out.insert(out.end(), ef.paletteRGB.begin(), ef.paletteRGB.end());
        }
        else
        {
            out.push_back(0x00u);
        }

        const int minCodeSize = std::max(2, ef.colorTableBits);
        lzw.encode(ef.indices.data(), ef.indices.size(), minCodeSize, out);
    }

    // 6. GIF Trailer
    out.push_back(0x3Bu);

    if (out.empty() || out.size() > static_cast<size_t>(INT_MAX))
    {
        v.err = "gif encoded output size exceeds limit";
        v.err_code = "oom";
        return false;
    }

    void* mem = std::malloc(out.size());
    if (!mem)
    {
        v.err = "out of memory allocating gif output buffer";
        v.err_code = "oom";
        return false;
    }
    std::memcpy(mem, out.data(), out.size());
    v.out = mem;
    v.outSize = static_cast<int>(out.size());
    return true;
}

#endif // GIF_IMAGE_H
