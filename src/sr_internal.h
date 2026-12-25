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
bool sr_get_global_auto_transform();

void sr_fill_task_result(Task& v, SrTaskResult& result, bool preserve_file_data = false);

#endif // SR_INTERNAL_H
