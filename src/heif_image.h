#ifndef HEIF_IMAGE_H
#define HEIF_IMAGE_H

#include <cstddef>
#include <cstdint>
#include <string>

#include "sr_main.h"
#include "sr_probe.h"

// Pure-MIT runtime dynamic loader for the stable libheif C ABI.
// No LGPL headers or binaries are compiled into or linked with sr-vulkan.
bool sr_register_heif_library(const char* path, std::string& err);
bool sr_has_heif_plugin();
std::string sr_get_heif_version();
bool probe_heif(const uint8_t* data, size_t size, SrProbeResult& out, bool& matched_sig, bool autoTransform = true);
bool load_heif(Task& v);

#endif // HEIF_IMAGE_H
