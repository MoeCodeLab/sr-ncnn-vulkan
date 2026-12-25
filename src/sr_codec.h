#ifndef SR_CODEC_H
#define SR_CODEC_H

#include "sr_main.h"
#include <string>

bool sr_is_valid_save_format(const std::string& fmt);
bool sr_format_is_known_unsupported_save(const std::string& fmt);
bool sr_format_is_single_frame(const std::string& fmt);
bool sr_image_load(Task& v);
bool sr_image_save(Task& v);
bool sr_image_resize(Task& v);
bool sr_image_ensure_8bit(Task& v);
bool sr_image_is_grayscale(const Task& v);
const char* sr_image_last_error();
bool sr_resize_u8_pixels(const uint8_t* src, int srcW, int srcH, uint8_t* dst, int dstW, int dstH, int channels);
bool sr_convert_pixel_format_u8(const uint8_t* src, int w, int h, int srcC,
                                const std::string& reqPixelFmt,
                                std::vector<uint8_t>& outBuf, int& outC, std::string& finalPixelFmt);
bool sr_convert_pixel_format_into(const uint8_t* src, SrPixFmt srcFmt,
                                  uint8_t* dst, SrPixFmt dstFmt,
                                  int w, int h);

#endif // SR_CODEC_H
