# Third-Party Notices

`sr-vulkan` is licensed under the **BSD 3-Clause License** (see `LICENSE`).
Source and binary distributions of `sr-vulkan` incorporate or are derived from the following third-party open-source projects, each subject to its respective license and copyright notice.

---

## 1. Upstream Super-Resolution Implementations & Bindings

- **waifu2x-ncnn-vulkan** — MIT License  
  Copyright (C) 2019 nihui (`https://github.com/nihui/waifu2x-ncnn-vulkan`)
- **realcugan-ncnn-vulkan** — MIT License  
  Copyright (C) 2022 nihui (`https://github.com/nihui/realcugan-ncnn-vulkan`)
- **realsr-ncnn-vulkan** — MIT License  
  Copyright (C) 2020 nihui (`https://github.com/nihui/realsr-ncnn-vulkan`)
- **Real-ESRGAN-ncnn-vulkan** — MIT License / BSD 3-Clause License  
  Copyright (c) 2021 Xintao Wang (`https://github.com/xinntao/Real-ESRGAN-ncnn-vulkan`)
- **Earlier `sr-vulkan` releases** — MIT License  
  Copyright (c) 2021 tonquer, mengnitj (prior releases before switching to BSD 3-Clause were distributed under the MIT License)

---

## 2. Bundled / Statically Linked Libraries

### ncnn
- **License**: BSD 3-Clause License (with bundled components under zlib, BSD 2-Clause, MIT, and Apache-2.0 licenses, including `glslang`)
- **Copyright**: Copyright (C) 2017 Tencent. All rights reserved.
- **Source**: `https://github.com/Tencent/ncnn` (`src/ncnn/LICENSE.txt`)

### libwebp
- **License**: BSD 3-Clause License
- **Copyright**: Copyright (c) 2010, Google Inc. All rights reserved.
- **Source**: `https://github.com/webmproject/libwebp` (`src/libwebp/COPYING`)

### libjpeg-turbo
- **License**: IJG (Independent JPEG Group) License, Modified (3-Clause) BSD License, and zlib License
- **Copyright**: Copyright (C) 1991-2020, Thomas G. Lane, Guido Vollbeding; Copyright (C) 2009-2024, D. R. Commander; and contributors.
- **Notice**: This software is based in part on the work of the Independent JPEG Group.
- **Source**: `https://github.com/libjpeg-turbo/libjpeg-turbo` (`src/libjpeg-turbo/LICENSE.md`)

### zlib-ng
- **License**: zlib License
- **Copyright**: Copyright (C) 1995-2024 Jean-loup Gailly and Mark Adler; zlib-ng contributors.
- **Source**: `https://github.com/zlib-ng/zlib-ng` (`src/zlib-ng/LICENSE.md`)

### libpng
- **License**: PNG Reference Library License version 2 (`libpng-2.0`)
- **Copyright**: Copyright (c) 1995-2025 The PNG Reference Library Authors; Cosmin Truta; Glenn Randers-Pehrson; Andreas Dilger; Guy Eric Schalnat, Group 42, Inc.
- **Source**: `https://github.com/pnggroup/libpng` (`src/libpng/LICENSE`)

### libspng
- **License**: BSD 2-Clause License AND PNG Reference Library License version 2 (`BSD-2-Clause AND libpng-2.0`)
- **Copyright**: Copyright (c) 2018-2023 Randy (`libspng` authors).
- **Files**: `src/spng.c`, `src/spng.h`

### libjxl (and bundled skcms, brotli, highway)
- **License**: BSD 3-Clause License (`libjxl`, `skcms`, `highway`); MIT License (`brotli`); Apache-2.0 (`highway` dual-licensed)
- **Copyright**: Copyright (c) the JPEG XL Project Authors. All rights reserved.
- Standard uses the standalone skcms sources from `src/libjxl/third_party/skcms` for ICC conversion. Full builds libjxl with `JPEGXL_ENABLE_SKCMS=ON`.
- **Source**: `https://github.com/libjxl/libjxl` (`src/libjxl/LICENSE`)

### libavif
- **License**: BSD 2-Clause License
- **Copyright**: Copyright 2019 Joe Drago. All rights reserved. (Includes portions Copyright 2018-2019 VideoLAN and dav1d authors.)
- **Source**: `https://github.com/AOMediaCodec/libavif` (`src/libavif/LICENSE`)

### libaom (AOMedia AV1 Codec)
- **License**: BSD 2-Clause License and Alliance for Open Media Patent License 1.0
- **Copyright**: Copyright (c) 2016, Alliance for Open Media. All rights reserved.
- **Source**: `https://aomedia.googlesource.com/aom` (`src/aom/LICENSE`, `src/aom/PATENTS`)

### libtiff
- **License**: LibTIFF License (permissive BSD/MIT-style)
- **Copyright**: Copyright (c) 1988-1997 Sam Leffler; Copyright (c) 1991-1997 Silicon Graphics, Inc.; LZW portions Copyright (c) 1985, 1986 The Regents of the University of California.
- **Source**: `https://gitlab.com/libtiff/libtiff` (`src/libtiff/LICENSE.md`)

### OpenJPEG
- **License**: BSD 2-Clause License
- **Copyright**: Copyright (c) 2002-2014 Universite catholique de Louvain (UCL), Belgium, and contributors. All rights reserved.
- **Source**: `https://github.com/uclouvain/openjpeg` (`src/openjpeg/LICENSE`)

### ExoQuant
- **License**: MIT License
- **Copyright**: Copyright (c) 2004 Dennis Ranke (modified for thread-safety and cross-platform C compatibility).
- **Files**: `src/exoquant.c`, `src/exoquant.h`

### stb (`stb_image`, `stb_image_resize`, `stb_image_write`)
- **License**: MIT License / Public Domain (Unlicense)
- **Copyright**: Copyright (c) 2017 Sean Barrett.
- **Files**: `src/stb_image.h`, `src/stb_image_resize.h`, `src/stb_image_write.h`

### Vulkan Headers, MoltenVK & LLVM OpenMP (platform-specific)
- **Vulkan Headers / Loader & MoltenVK** (macOS / iOS builds): Apache License 2.0 (`https://github.com/KhronosGroup/MoltenVK`)
- **LLVM OpenMP (`libomp`)** (macOS builds): Apache License 2.0 with LLVM Exception (`https://llvm.org/LICENSE.txt`)

---

## 3. Optional External Runtime Components (Not Bundled)

The following components are **not** bundled or statically linked into `sr-vulkan` distributions:

- **HEIF / HEIC decoding (`libheif`)**: Optionally loaded at runtime via dynamic library lookup (`sr-vulkan-plugin-heif` or user-provided system `libheif`). Users who install or distribute `libheif` / HEVC codecs are responsible for complying with their respective licenses (e.g., LGPL/GPL) and patent terms.
- **Video super-resolution (`ffmpeg` / `ffprobe`)**: Invoked as external user-supplied executables over OS pipes.
- **Super-resolution model weights**: Distributed separately from `sr-vulkan` (see `sr-ncnn-vulkan-models`); each model weight remains subject to its original author's license.
