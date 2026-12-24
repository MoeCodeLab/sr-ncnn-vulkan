#ifndef SR_PIPELINE_H
#define SR_PIPELINE_H

#include "sr_main.h"

void sr_pipeline_start(int decodeJobs, int procJobs, int encodeJobs);
void sr_pipeline_signal_stop(int decodeJobs, int encodeJobs);
void sr_pipeline_join_and_clear();
void sr_pipeline_clear_queues();

#endif // SR_PIPELINE_H
