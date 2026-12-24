#include "sr_model_diag.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <set>
#include <vector>

static FILE* sr_fopen_rb(const SrPath& path)
{
#if _WIN32
    return _wfopen(path.c_str(), L"rb");
#else
    return fopen(path.c_str(), "rb");
#endif
}

static bool sr_read_line_prefix(FILE* fp, std::string& outLine, size_t maxCapture = 1024)
{
    outLine.clear();
    int ch = fgetc(fp);
    if (ch == EOF)
    {
        return false;
    }
    while (ch != EOF && ch != '\n')
    {
        if (ch != '\r' && outLine.size() < maxCapture)
        {
            outLine.push_back(static_cast<char>(ch));
        }
        ch = fgetc(fp);
    }
    return true;
}

static const char* sr_skip_ws(const char* p)
{
    while (*p && std::isspace(static_cast<unsigned char>(*p)))
    {
        ++p;
    }
    return p;
}

static bool sr_read_next_nonempty_line(FILE* fp, std::string& outLine)
{
    while (sr_read_line_prefix(fp, outLine))
    {
        if (*sr_skip_ws(outLine.c_str()) != '\0')
        {
            return true;
        }
    }
    return false;
}

static bool sr_ncnn_layer_supported(const char* layerType, bool useVulkan)
{
    ncnn::Layer* layer = nullptr;
#if NCNN_VULKAN
    if (useVulkan)
    {
        layer = ncnn::create_layer_vulkan(layerType);
    }
#else
    (void)useVulkan;
#endif
    if (!layer)
    {
        layer = ncnn::create_layer_cpu(layerType);
    }
    if (!layer)
    {
        return false;
    }
    delete layer;
    return true;
}

std::string sr_diagnose_model_load_error(const SrPath& paramPath, const SrPath& binPath, bool useVulkan)
{
    FILE* fp = sr_fopen_rb(paramPath);
    if (!fp)
    {
        return "failed to load model: cannot open param file";
    }

    std::string line;
    if (!sr_read_next_nonempty_line(fp, line))
    {
        fclose(fp);
        return "failed to load model: empty param file";
    }

    if (line.size() >= 3 &&
        static_cast<unsigned char>(line[0]) == 0xEF &&
        static_cast<unsigned char>(line[1]) == 0xBB &&
        static_cast<unsigned char>(line[2]) == 0xBF)
    {
        fclose(fp);
        return "failed to load model: param file has UTF-8 BOM";
    }

    int magic = 0;
    int layerCount = 0;
    int blobCount = 0;
    int n = sscanf(sr_skip_ws(line.c_str()), "%d %d %d", &magic, &layerCount, &blobCount);
    if (n < 1)
    {
        fclose(fp);
        return "failed to load model: invalid param header";
    }
    if (magic != 7767517)
    {
        fclose(fp);
        return "failed to load model: unsupported param format (invalid magic)";
    }
    if (n == 1)
    {
        if (!sr_read_next_nonempty_line(fp, line) ||
            sscanf(sr_skip_ws(line.c_str()), "%d %d", &layerCount, &blobCount) != 2)
        {
            fclose(fp);
            return "failed to load model: invalid layer/blob count in param";
        }
    }
    else if (n == 2)
    {
        if (!sr_read_next_nonempty_line(fp, line) ||
            sscanf(sr_skip_ws(line.c_str()), "%d", &blobCount) != 1)
        {
            fclose(fp);
            return "failed to load model: invalid layer/blob count in param";
        }
    }
    if (layerCount <= 0 || blobCount <= 0)
    {
        fclose(fp);
        return "failed to load model: invalid layer/blob count in param";
    }

    std::set<std::string> checkedTypes;
    std::vector<std::string> missingLayers;
    int parsedLayers = 0;
    bool malformedLine = false;
    int malformedLayerIdx = -1;

    while (sr_read_next_nonempty_line(fp, line))
    {
        char layerType[256] = { 0 };
        char layerName[256] = { 0 };
        int bottomCount = 0;
        int topCount = 0;
        if (sscanf(sr_skip_ws(line.c_str()), "%255s %255s %d %d", layerType, layerName, &bottomCount, &topCount) != 4 ||
            bottomCount < 0 || topCount < 0)
        {
            if (!malformedLine)
            {
                malformedLine = true;
                malformedLayerIdx = parsedLayers;
            }
            continue;
        }

        ++parsedLayers;
        std::string typeStr(layerType);
        if (checkedTypes.insert(typeStr).second)
        {
            if (!sr_ncnn_layer_supported(layerType, useVulkan))
            {
                missingLayers.push_back(typeStr);
            }
        }
    }
    fclose(fp);

    if (!missingLayers.empty())
    {
        std::string msg = "failed to load model: unsupported ncnn layer(s): ";
        const size_t maxShown = 16;
        size_t count = std::min(missingLayers.size(), maxShown);
        for (size_t i = 0; i < count; ++i)
        {
            if (i > 0)
            {
                msg += ", ";
            }
            msg += missingLayers[i];
        }
        if (missingLayers.size() > maxShown)
        {
            msg += " (+" + std::to_string(missingLayers.size() - maxShown) + " more)";
        }
        return msg;
    }

    if (malformedLine)
    {
        return "failed to load model: malformed param at layer " + std::to_string(malformedLayerIdx);
    }

    if (parsedLayers < layerCount)
    {
        return "failed to load model: incomplete param file (expected " +
            std::to_string(layerCount) + " layers, found " + std::to_string(parsedLayers) + ")";
    }

    FILE* binFp = sr_fopen_rb(binPath);
    if (!binFp)
    {
        return "failed to load model: cannot open bin file";
    }
    fclose(binFp);

    return "failed to load model";
}
