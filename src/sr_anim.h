#ifndef SR_ANIM_H
#define SR_ANIM_H

#include "sr_main.h"
#include "sr_cms.h"
#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

struct SrAnimFrame
{
    enum Status
    {
        OK = 0,
        EOF_REACHED = 1,
        ERR = 2
    };

    Status status = EOF_REACHED;
    std::vector<uint8_t> pixels;
    bool usedExternalBuf = false;
    int width = 0;
    int height = 0;
    int channels = 0;
    std::string pixelFormat;
    int durationMs = 0;
    int frameIndex = 0;
    std::string err;
    std::string errorCode = "ok";
};

struct SrAnimSnapshot
{
    bool isValid = false;
    std::string format;
    int width = 0;
    int height = 0;
    int origWidth = 0;
    int origHeight = 0;
    bool isAnimated = false;
    int frameCount = 0;
    int loopCount = 0;
    std::string error;
    std::string errorCode = "ok";
};

class IAnimBackend;

class SrAnimDecoder
{
public:
    SrAnimDecoder();
    ~SrAnimDecoder();

    SrAnimDecoder(const SrAnimDecoder&) = delete;
    SrAnimDecoder& operator=(const SrAnimDecoder&) = delete;

    void init(const uint8_t* data, size_t size,
              int maxEdge, int maxWidth, int maxHeight,
              int autoTransformOverride, const char* pixelFormat);

    SrAnimSnapshot getSnapshot() const;
    size_t expectedOutBytes() const;
    SrAnimFrame nextFrame();
    SrAnimFrame nextFrameInto(uint8_t* externalBuf, size_t externalBufSize);
    bool setTargetSize(int maxWidth, int maxHeight, int maxEdge);
    bool reset();
    void close();

private:
    void computeTargetDimsLocked();
    void updateExpectedOutBytesLocked();
    void releaseWorkBuffersLocked();
    void setInvalidLocked(const std::string& msg, const std::string& code);

    mutable std::mutex mtx_;
    bool valid_ = false;
    bool closed_ = false;
    bool autoTransform_ = true;
    bool backendHandlesTransform_ = false;
    bool sourceHasAlpha_ = true;
    int orientation_ = 1;

    std::string format_;
    std::string reqPixelFormat_ = "bgra";
    int origWidth_ = 0;
    int origHeight_ = 0;
    int targetWidth_ = 0;
    int targetHeight_ = 0;
    int maxEdge_ = 0;
    int maxWidth_ = 0;
    int maxHeight_ = 0;
    bool isAnimated_ = false;
    int frameCount_ = 0;
    int loopCount_ = 1;
    int nextFrameIndex_ = 0;
    std::atomic<size_t> expectedOutBytes_{0};

    std::string error_;
    std::string errorCode_ = "ok";

    SrIccToSrgbConverter cmsConverter_;
    std::vector<uint8_t> rawBuf_;
    std::vector<uint8_t> orientBuf_;
    std::vector<uint8_t> resizedBuf_;
    std::vector<uint8_t> rawData_;
    std::unique_ptr<IAnimBackend> backend_;
};

#endif // SR_ANIM_H
