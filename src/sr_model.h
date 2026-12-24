#ifndef SR_MODEL_H
#define SR_MODEL_H

#include "sr_main.h"

bool sr_is_valid_model_index(int modelIndex);
bool sr_is_tta_model_index(int modelIndex);
bool sr_model_needs_color_detect(int initModel);
void sr_model_clear_cache();
void sr_model_reset_custom_and_cache();

#endif // SR_MODEL_H
