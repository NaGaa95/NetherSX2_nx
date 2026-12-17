// SPDX-License-Identifier: GPL-3.0-or-later AND MIT
// Open MAKO Spatial Scaler (GPL-3.0-or-later) and MAKO SMAA 1x HIGH (MIT)
// compute passes for the native Deko3D / Drako3D backend.

#include "dk_mako.h"
#include "dk_mako_shaders.h"
#include "../lsfg/mako_smaa_tables.h"
#include <algorithm>
#include <cstring>
#include <string>
#include <vector>

namespace nxdk {
namespace {

struct MakoState {
  std::shared_ptr<ShaderBinary> scale_shader;
  std::shared_ptr<ShaderBinary> smaa_edges;
  std::shared_ptr<ShaderBinary> smaa_weights;
  std::shared_ptr<ShaderBinary> smaa_blend;
  bool scale_failed = false;
  bool smaa_failed = false;

  NativeTexture *scale_out = nullptr;
  NativeTexture *smaa_edges_tex = nullptr;
  NativeTexture *smaa_weights_tex = nullptr;
  NativeTexture *smaa_out = nullptr;
  NativeTexture *smaa_area = nullptr;
  NativeTexture *smaa_search = nullptr;
};

MakoState s_mako;

DkSampler make_sampler(bool linear) {
  DkSampler sampler{};
  dkSamplerDefaults(&sampler);
  sampler.minFilter = sampler.magFilter = linear ? DkFilter_Linear : DkFilter_Nearest;
  for (auto &wrap : sampler.wrapMode)
    wrap = DkWrapMode_ClampToEdge;
  return sampler;
}

std::shared_ptr<ShaderBinary> compile_raw_compute(const std::string &glsl) {
  ShaderSource src{};
  src.glsl = glsl;
  std::string diagnostics;
  return compile_shader(src, DkStage_Compute, diagnostics);
}

bool ensure_rgba8(NativeTexture *&slot, uint32_t w, uint32_t h) {
  if (slot && slot->image && slot->image->width == w && slot->image->height == h)
    return true;
  if (slot) {
    destroy_texture(slot);
    slot = nullptr;
  }
  slot = create_texture(1, w, h, 1, 1);
  return slot != nullptr;
}

bool ensure_smaa_luts() {
  if (!s_mako.smaa_area) {
    const uint32_t aw = mako::layer::embedded::smaaAreaTableWidth;
    const uint32_t ah = mako::layer::embedded::smaaAreaTableHeight;
    s_mako.smaa_area = create_texture(3, aw, ah, 1, 1);
    if (!s_mako.smaa_area) return false;
    std::vector<uint8_t> rgba(size_t(aw) * ah * 4u);
    const auto &src = mako::layer::embedded::smaaAreaTable;
    for (uint32_t i = 0; i < aw * ah; ++i) {
      rgba[i * 4u + 0u] = src[i * 2u + 0u];
      rgba[i * 4u + 1u] = src[i * 2u + 1u];
      rgba[i * 4u + 2u] = 0u;
      rgba[i * 4u + 3u] = 255u;
    }
    if (!update_texture(s_mako.smaa_area, {0, 0, int(aw), int(ah)}, rgba.data(), aw * 4u)) {
      destroy_texture(s_mako.smaa_area);
      s_mako.smaa_area = nullptr;
      return false;
    }
  }
  if (!s_mako.smaa_search) {
    const uint32_t sw = mako::layer::embedded::smaaSearchTableWidth;
    const uint32_t sh = mako::layer::embedded::smaaSearchTableHeight;
    s_mako.smaa_search = create_texture(3, sw, sh, 1, 1);
    if (!s_mako.smaa_search) return false;
    std::vector<uint8_t> rgba(size_t(sw) * sh * 4u);
    const auto &src = mako::layer::embedded::smaaSearchTable;
    for (uint32_t i = 0; i < sw * sh; ++i) {
      rgba[i * 4u + 0u] = src[i];
      rgba[i * 4u + 1u] = 0u;
      rgba[i * 4u + 2u] = 0u;
      rgba[i * 4u + 3u] = 255u;
    }
    if (!update_texture(s_mako.smaa_search, {0, 0, int(sw), int(sh)}, rgba.data(), sw * 4u)) {
      destroy_texture(s_mako.smaa_search);
      s_mako.smaa_search = nullptr;
      return false;
    }
  }
  return true;
}

bool ensure_smaa_shaders() {
  if (s_mako.smaa_failed) return false;
  if (s_mako.smaa_edges && s_mako.smaa_weights && s_mako.smaa_blend) return true;
  const std::string body(mako_shaders::kMakoSmaaBodyGlsl);
  s_mako.smaa_edges = compile_raw_compute("#version 460 core\n#define MAKO_SMAA_EDGES 1\n" + body);
  s_mako.smaa_weights = compile_raw_compute("#version 460 core\n#define MAKO_SMAA_WEIGHTS 1\n" + body);
  s_mako.smaa_blend = compile_raw_compute("#version 460 core\n#define MAKO_SMAA_BLEND 1\n" + body);
  if (!s_mako.smaa_edges || !s_mako.smaa_weights || !s_mako.smaa_blend) {
    s_mako.smaa_edges.reset();
    s_mako.smaa_weights.reset();
    s_mako.smaa_blend.reset();
    s_mako.smaa_failed = true;
    return false;
  }
  return true;
}

bool ensure_scale_shader() {
  if (s_mako.scale_failed) return false;
  if (s_mako.scale_shader) return true;
  s_mako.scale_shader = compile_raw_compute(mako_shaders::kMakoScaleGlsl);
  if (!s_mako.scale_shader) {
    s_mako.scale_failed = true;
    return false;
  }
  return true;
}

} // namespace

NativeTexture *mako_apply_smaa(NativeTexture *source) {
  if (!source || !source->image || source->image->format != DkImageFormat_RGBA8_Unorm)
    return nullptr;
  const uint32_t w = source->image->width;
  const uint32_t h = source->image->height;
  if (!w || !h || !ensure_smaa_shaders() || !ensure_smaa_luts())
    return nullptr;
  if (!ensure_rgba8(s_mako.smaa_edges_tex, w, h) ||
      !ensure_rgba8(s_mako.smaa_weights_tex, w, h) ||
      !ensure_rgba8(s_mako.smaa_out, w, h))
    return nullptr;

  const uint32_t gx = (w + 7u) / 8u;
  const uint32_t gy = (h + 7u) / 8u;
  const DkSampler point = make_sampler(false);
  const DkSampler linear = make_sampler(true);

  gpu().reserve_descriptors(10);
  gpu().bind_descriptor_sets();
  DkCmdBuf cmd = gpu().commands();

  const DkImageView src_view = source->image->view();
  const DkImageView edges_view = s_mako.smaa_edges_tex->image->view();
  const DkImageView weights_view = s_mako.smaa_weights_tex->image->view();
  const DkImageView area_view = s_mako.smaa_area->image->view();
  const DkImageView search_view = s_mako.smaa_search->image->view();
  const DkImageView out_view = s_mako.smaa_out->image->view();

  const DkResHandle src_pt = gpu().descriptor(src_view, point);
  const DkResHandle src_lin = gpu().descriptor(src_view, linear);
  const DkResHandle edges_lin = gpu().descriptor(edges_view, linear);
  const DkResHandle weights_lin = gpu().descriptor(weights_view, linear);
  const DkResHandle area_lin = gpu().descriptor(area_view, linear);
  const DkResHandle search_pt = gpu().descriptor(search_view, point);
  const DkResHandle edges_st = gpu().descriptor(edges_view, point, true);
  const DkResHandle weights_st = gpu().descriptor(weights_view, point, true);
  const DkResHandle out_st = gpu().descriptor(out_view, point, true);

  gpu().barrier(DkBarrier_Primitives, DkInvalidateFlags_Image);

  // Pass 1: Edge detection
  {
    dkCmdBufBindTextures(cmd, DkStage_Compute, 0, &src_pt, 1);
    dkCmdBufBindImages(cmd, DkStage_Compute, 0, &edges_st, 1);
    const DkShader *sh = &s_mako.smaa_edges->shader;
    dkCmdBufBindShaders(cmd, DkStageFlag_Compute, &sh, 1);
    dkCmdBufDispatchCompute(cmd, gx, gy, 1);
    gpu().barrier(DkBarrier_Primitives, DkInvalidateFlags_Image);
  }

  // Pass 2: Blending weight calculation
  {
    const DkResHandle texs[3] = {edges_lin, area_lin, search_pt};
    dkCmdBufBindTextures(cmd, DkStage_Compute, 0, texs, 3);
    dkCmdBufBindImages(cmd, DkStage_Compute, 0, &weights_st, 1);
    const DkShader *sh = &s_mako.smaa_weights->shader;
    dkCmdBufBindShaders(cmd, DkStageFlag_Compute, &sh, 1);
    dkCmdBufDispatchCompute(cmd, gx, gy, 1);
    gpu().barrier(DkBarrier_Primitives, DkInvalidateFlags_Image);
  }

  // Pass 3: Neighborhood blending
  {
    const DkResHandle texs[2] = {src_lin, weights_lin};
    dkCmdBufBindTextures(cmd, DkStage_Compute, 0, texs, 2);
    dkCmdBufBindImages(cmd, DkStage_Compute, 0, &out_st, 1);
    const DkShader *sh = &s_mako.smaa_blend->shader;
    dkCmdBufBindShaders(cmd, DkStageFlag_Compute, &sh, 1);
    dkCmdBufDispatchCompute(cmd, gx, gy, 1);
    gpu().barrier(DkBarrier_Primitives, DkInvalidateFlags_Image);
  }

  gpu().image_written(s_mako.smaa_out->image.get());
  s_mako.smaa_out->abi.state = 0;
  invalidate_native_state();
  return s_mako.smaa_out;
}

NativeTexture *mako_apply_scale(NativeTexture *source, const Rect &src_rect,
                                uint32_t dst_w, uint32_t dst_h, float sharpness) {
  if (!source || !source->image || source->image->format != DkImageFormat_RGBA8_Unorm)
    return nullptr;
  const int sw = src_rect.z - src_rect.x;
  const int sh = src_rect.w - src_rect.y;
  if (sw <= 0 || sh <= 0 || !dst_w || !dst_h)
    return nullptr;
  if (!ensure_scale_shader() || !ensure_rgba8(s_mako.scale_out, dst_w, dst_h))
    return nullptr;

  struct MakoScaleCB {
    int32_t src_offset[2];
    int32_t src_size[2];
    int32_t dst_size[2];
    float sharpness;
    float pad0;
  };
  const MakoScaleCB cb = {
      {src_rect.x, src_rect.y},
      {sw, sh},
      {int32_t(dst_w), int32_t(dst_h)},
      std::clamp(sharpness, 0.0f, 1.0f),
      0.0f,
  };
  const uint32_t cb_size = align_up(sizeof(cb), DK_UNIFORM_BUF_ALIGNMENT);
  const DkSampler linear = make_sampler(true);
  const DkSampler point = make_sampler(false);
  gpu().reserve_descriptors(2);
  const Upload ub = gpu().upload(cb_size, DK_UNIFORM_BUF_ALIGNMENT);
  if (!ub.cpu) return nullptr;
  memset(ub.cpu, 0, cb_size);
  memcpy(ub.cpu, &cb, sizeof(cb));
  gpu().bind_descriptor_sets();
  DkCmdBuf cmd = gpu().commands();

  const DkResHandle src_handle = gpu().descriptor(source->image->view(), linear);
  const DkResHandle dst_handle = gpu().descriptor(s_mako.scale_out->image->view(), point, true);

  gpu().barrier(DkBarrier_Primitives, DkInvalidateFlags_Image);
  dkCmdBufBindTextures(cmd, DkStage_Compute, 0, &src_handle, 1);
  dkCmdBufBindImages(cmd, DkStage_Compute, 0, &dst_handle, 1);
  dkCmdBufBindUniformBuffer(cmd, DkStage_Compute, 0, ub.gpu, cb_size);
  const DkShader *sh_ptr = &s_mako.scale_shader->shader;
  dkCmdBufBindShaders(cmd, DkStageFlag_Compute, &sh_ptr, 1);
  dkCmdBufDispatchCompute(cmd, (dst_w + 7u) / 8u, (dst_h + 7u) / 8u, 1);
  gpu().barrier(DkBarrier_Primitives, DkInvalidateFlags_Image);

  gpu().image_written(s_mako.scale_out->image.get());
  s_mako.scale_out->abi.state = 0;
  invalidate_native_state();
  return s_mako.scale_out;
}

void mako_shutdown() {
  for (NativeTexture **tex : {&s_mako.scale_out, &s_mako.smaa_edges_tex,
                              &s_mako.smaa_weights_tex, &s_mako.smaa_out,
                              &s_mako.smaa_area, &s_mako.smaa_search}) {
    if (*tex) {
      destroy_texture(*tex);
      *tex = nullptr;
    }
  }
  s_mako.scale_shader.reset();
  s_mako.smaa_edges.reset();
  s_mako.smaa_weights.reset();
  s_mako.smaa_blend.reset();
  s_mako.scale_failed = false;
  s_mako.smaa_failed = false;
}

} // namespace nxdk
