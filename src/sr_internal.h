#ifndef SR_INTERNAL_H
#define SR_INTERNAL_H

#include "sr_main.h"

bool sr_lifecycle_try_acquire(bool requireReady);
void sr_lifecycle_release();

struct SrLifecycleCallGuard
{
    bool acquired = false;

    explicit SrLifecycleCallGuard(bool requireReady)
    {
        acquired = sr_lifecycle_try_acquire(requireReady);
    }

    ~SrLifecycleCallGuard()
    {
        if (acquired)
        {
            sr_lifecycle_release();
        }
    }

    SrLifecycleCallGuard(const SrLifecycleCallGuard&) = delete;
    SrLifecycleCallGuard& operator=(const SrLifecycleCallGuard&) = delete;
};

int sr_get_runtime_gpu_id();
int sr_get_runtime_num_threads();
bool sr_is_sync_only_mode();
int sr_get_global_webp_quality();
int sr_get_global_avif_quality();
int sr_get_global_avif_speed();
int sr_get_global_jpeg_quality();
int sr_get_global_jxl_quality();
int sr_get_global_gif_quality();
bool sr_get_global_auto_transform();

inline bool sr_is_valid_quality_override(int qualityOverride)
{
    return qualityOverride == -1 || (qualityOverride >= 1 && qualityOverride <= 100);
}

inline void sr_apply_task_quality(Task& v, int qualityOverride)
{
    if (qualityOverride >= 1 && qualityOverride <= 100)
    {
        v.webp_quality = qualityOverride;
        v.avif_quality = qualityOverride;
        v.jpeg_quality = qualityOverride;
        v.jxl_quality = qualityOverride;
        v.gif_quality = qualityOverride;
    }
    else
    {
        v.webp_quality = sr_get_global_webp_quality();
        v.avif_quality = sr_get_global_avif_quality();
        v.jpeg_quality = sr_get_global_jpeg_quality();
        v.jxl_quality = sr_get_global_jxl_quality();
        v.gif_quality = sr_get_global_gif_quality();
    }
}

void sr_fill_task_result(Task& v, SrTaskResult& result, bool preserve_file_data = false);

#endif // SR_INTERNAL_H
