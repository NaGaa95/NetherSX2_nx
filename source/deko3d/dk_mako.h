// SPDX-License-Identifier: GPL-3.0-or-later AND MIT
// Open MAKO Spatial Scaler (GPL-3.0-or-later) and MAKO SMAA 1x HIGH (MIT)
// compute passes for the native Deko3D / Drako3D backend.
#pragma once

#include "dk_native.h"
#include <cstdint>

namespace nxdk {

// Runs 3-pass SMAA 1x HIGH on an RGBA8 source texture, returning the filtered texture
// (or nullptr on failure, leaving the caller to present source unchanged).
NativeTexture *mako_apply_smaa(NativeTexture *source);

// Runs the single-pass MAKO Spatial Scaler from src_rect (in source pixels) into an
// internal dst_w x dst_h RGBA8 texture (or nullptr on failure).
NativeTexture *mako_apply_scale(NativeTexture *source, const Rect &src_rect,
                                uint32_t dst_w, uint32_t dst_h, float sharpness);

} // namespace nxdk
