#ifndef SR_PROBE_H
#define SR_PROBE_H

#include "sr_main.h"

int sr_probe(const unsigned char* data, unsigned int size, int autoTransformOverride, SrProbeResult& result);

#endif // SR_PROBE_H
