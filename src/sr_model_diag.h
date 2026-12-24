#ifndef SR_MODEL_DIAG_H
#define SR_MODEL_DIAG_H

#include "sr_base.h"
#include <string>

std::string sr_diagnose_model_load_error(const SrPath& paramPath, const SrPath& binPath, bool useVulkan);

#endif // SR_MODEL_DIAG_H
