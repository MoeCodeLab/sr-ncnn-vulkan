// waifu2x implemented with ncnn library

#ifndef WAIFU2X_H
#define WAIFU2X_H

#include "sr_base.h"

class Waifu2x: public SuperResolution
{
public:
    Waifu2x(int gpuid, bool tta_mode = false, int num_threads = 1, const char* name=NULL);
    ~Waifu2x();

    int load(const SrPath& parampath, const SrPath& modelpath) override;

    int process(const ncnn::Mat& inimage, ncnn::Mat& outimage, int tileSize = 0, bool tta_mode = false) const override;

    int process_cpu(const ncnn::Mat& inimage, ncnn::Mat& outimage, int tileSize = 0, bool tta_mode = false) const;

    int default_prepadding() const override;
    int default_tilesize(int gpuid, uint32_t heap_budget) const override;

private:
    ncnn::VulkanDevice* vkdev;
    ncnn::Net net;
    ncnn::Pipeline* waifu2x_preproc;
    ncnn::Pipeline* waifu2x_postproc;
    ncnn::Pipeline* waifu2x_preproc_tta;
    ncnn::Pipeline* waifu2x_postproc_tta;
    ncnn::Pipeline* waifu2x_preproc_f32;
    ncnn::Pipeline* waifu2x_postproc_f32;
    ncnn::Pipeline* waifu2x_preproc_tta_f32;
    ncnn::Pipeline* waifu2x_postproc_tta_f32;
    ncnn::Layer* bicubic_2x;
    ncnn::Layer* bicubic_3x;
    ncnn::Layer* bicubic_4x;
    int input_blob_index;
    int output_blob_index;
};

#endif // WAIFU2X_H
