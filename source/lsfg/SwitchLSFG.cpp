// SPDX-License-Identifier: GPL-3.0-or-later

#include "SwitchLSFG.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <switch.h>

extern "C" {
#include "../config.h"
#include "../prefs.h"
}

struct LsfgSchedulerC {
  SwitchLSFGScheduler inner;
};

namespace {

std::atomic<bool> s_configured{false};
std::atomic<bool> s_prepared{false};
std::atomic<bool> s_installed{false};
std::atomic<bool> s_available{false};
std::atomic<bool> s_preparing{false};
std::atomic<bool> s_deko3d{false};
// -1: session default (off), 0/1: quick menu choice.
std::atomic<int> s_session_override{-1};
std::atomic<bool> s_high_rate_passthrough{false};
std::atomic<bool> s_reset_session{false};
std::atomic<bool> s_in_game{true};
// Bit 0 is fast-forward; upper bits count transitions.
std::atomic<uint32_t> s_speed_control_state{0};

#ifdef __SWITCH2__
constexpr float kDefaultFlowScale = 0.5f;
#else
constexpr float kDefaultFlowScale = 0.25f;
#endif
std::atomic<float> s_flow_scale{kDefaultFlowScale};
std::atomic<bool> s_performance{true};
std::atomic<uint8_t> s_mode{static_cast<uint8_t>(SwitchLSFGMode::Adaptive)};
std::atomic<uint32_t> s_multiplier{2};
std::atomic<uint32_t> s_target_fps{0};
std::atomic<bool> s_fp16{false};

// Open MAKO post-processing (independent of Lossless.dll / LSFGEnabled).
std::atomic<bool> s_mako_scaler{false};
std::atomic<uint32_t> s_mako_sharpness{50};
std::atomic<bool> s_mako_smaa{false};

float NormalizeFlowScale(float configured) {
#ifdef __SWITCH2__
  if (configured >= 1.0f) return 1.0f;
#endif
  return configured >= 0.5f ? 0.5f : 0.25f;
}

SwitchLSFGMode ParseMode(const char *mode_str) {
  if (mode_str && std::strcmp(mode_str, "fixed") == 0)
    return SwitchLSFGMode::Fixed;
  return SwitchLSFGMode::Adaptive;
}

bool FileReadable(const char *path) {
  if (!path || !*path) return false;
  std::FILE *file = std::fopen(path, "rb");
  if (!file) return false;
  std::fclose(file);
  return true;
}

bool IsEnabledInternal() {
  return s_prepared.load(std::memory_order_acquire) &&
         s_session_override.load(std::memory_order_acquire) == 1;
}

} // namespace

const char *SwitchLSFG_DllPath(void) {
  return !FileReadable(LSFG_SHARED_DLL_PATH) && FileReadable(LSFG_DLL_PATH)
             ? LSFG_DLL_PATH
             : LSFG_SHARED_DLL_PATH;
}

const char *SwitchLSFG_VkPipelineCachePath(void) {
#ifdef __SWITCH2__
  return CACHE_DIR "/lsfg-vk-pipeline-cache-switch2.bin";
#else
  return CACHE_DIR "/lsfg-vk-pipeline-cache.bin";
#endif
}

const char *SwitchLSFG_DekoCacheRoot(void) {
#ifdef __SWITCH2__
  return DATA_ROOT "/lsfg/drako3d";
#else
  return DATA_ROOT "/lsfg/deko3d";
#endif
}

void SwitchLSFG_ReloadRuntimeSettings(void) {
  // Open MAKO post-processing (always live, independent of Lossless.dll).
  s_mako_scaler.store(prefs_get_bool("Wrapper/MakoScaler", false),
                      std::memory_order_release);
  const int sharpness = prefs_get_int("Wrapper/MakoScalerSharpness", 50);
  s_mako_sharpness.store(static_cast<uint32_t>(std::clamp(sharpness, 0, 100)),
                         std::memory_order_release);
  s_mako_smaa.store(prefs_get_bool("Wrapper/MakoSMAA", false),
                    std::memory_order_release);

  s_flow_scale.store(
      NormalizeFlowScale(prefs_get_float("Wrapper/LSFGFlowScale", kDefaultFlowScale)),
      std::memory_order_release);
  s_performance.store(prefs_get_bool("Wrapper/LSFGPerformance", true),
                      std::memory_order_release);
  const SwitchLSFGMode mode =
      ParseMode(prefs_get_string("Wrapper/LSFGMode", "adaptive"));
  s_mode.store(static_cast<uint8_t>(mode), std::memory_order_release);

  const int mult = prefs_get_int("Wrapper/LSFGMultiplier", 2);
  s_multiplier.store(static_cast<uint32_t>(std::clamp(mult, 2, 4)),
                     std::memory_order_release);

  const int target = prefs_get_int("Wrapper/LSFGTargetFps", 0);
#ifdef __SWITCH2__
  const uint32_t clamped_target =
      target <= 0 ? 0u : static_cast<uint32_t>(std::clamp(target, 40, 120));
  s_fp16.store(prefs_get_bool("Wrapper/LSFGFp16", false),
               std::memory_order_release);
#else
  const uint32_t clamped_target =
      target <= 0 ? 0u : static_cast<uint32_t>(std::clamp(target, 40, 60));
  // Switch 1 (Maxwell SM 53): neither Deko3D (uam) nor NVK/NAK supports FP16.
  s_fp16.store(false, std::memory_order_release);
#endif
  s_target_fps.store(clamped_target, std::memory_order_release);
}

void SwitchLSFG_Configure(bool deko3d) {
  SwitchLSFG_ReloadRuntimeSettings();

  const bool requested = prefs_get_bool("Wrapper/LSFGEnabled", false);
  const bool installed = FileReadable(SwitchLSFG_DllPath());
  const bool prepared = requested && installed;

  s_installed.store(installed, std::memory_order_release);
  s_deko3d.store(deko3d, std::memory_order_release);
  s_prepared.store(prepared, std::memory_order_release);
  s_session_override.store(-1, std::memory_order_release);
  // Deko3D/Drako3D prepares shaders in the background; Vulkan confirms once swapchain is attached.
  s_available.store(deko3d && prepared, std::memory_order_release);
  s_preparing.store(false, std::memory_order_release);
  s_high_rate_passthrough.store(false, std::memory_order_release);
  s_reset_session.store(false, std::memory_order_release);
  s_in_game.store(true, std::memory_order_release);
  s_speed_control_state.store(0, std::memory_order_release);
  s_configured.store(true, std::memory_order_release);
}

bool SwitchLSFG_IsConfigured(void) {
  return s_configured.load(std::memory_order_acquire);
}

void SwitchLSFG_SetGameState(bool in_game, bool fast_forward) {
  s_in_game.store(in_game, std::memory_order_release);
  uint32_t state = s_speed_control_state.load(std::memory_order_relaxed);
  while (((state & 1u) != 0u) != fast_forward) {
    const uint32_t next = ((state + 2u) & ~1u) | (fast_forward ? 1u : 0u);
    if (s_speed_control_state.compare_exchange_weak(
            state, next, std::memory_order_release, std::memory_order_relaxed))
      break;
  }
}

void SwitchLSFG_SetStatus(bool available, bool high_rate, bool preparing) {
  const bool ok = available && s_prepared.load(std::memory_order_acquire);
  s_available.store(ok, std::memory_order_release);
  s_high_rate_passthrough.store(ok && high_rate, std::memory_order_release);
  s_preparing.store(ok && preparing, std::memory_order_release);
  if (!available && s_session_override.load(std::memory_order_acquire) == 1)
    s_session_override.store(0, std::memory_order_release);
}

bool SwitchLSFG_IsPrepared(void) { return s_prepared.load(std::memory_order_acquire); }
bool SwitchLSFG_IsInstalled(void) { return s_installed.load(std::memory_order_acquire); }
bool SwitchLSFG_IsAvailable(void) { return s_available.load(std::memory_order_acquire); }
bool SwitchLSFG_IsPreparing(void) { return s_preparing.load(std::memory_order_acquire); }
bool SwitchLSFG_IsEnabled(void) { return IsEnabledInternal(); }
bool SwitchLSFG_IsHighRatePassthrough(void) {
  return IsEnabledInternal() && s_high_rate_passthrough.load(std::memory_order_acquire);
}
bool SwitchLSFG_WantsFp16(void) {
#ifdef __SWITCH2__
  return s_prepared.load(std::memory_order_acquire) &&
         s_fp16.load(std::memory_order_acquire);
#else
  return false;
#endif
}

int SwitchLSFG_GetMode(void) { return static_cast<int>(s_mode.load(std::memory_order_acquire)); }
uint32_t SwitchLSFG_GetMultiplier(void) { return s_multiplier.load(std::memory_order_acquire); }
uint32_t SwitchLSFG_GetTargetFps(void) { return s_target_fps.load(std::memory_order_acquire); }
float SwitchLSFG_GetFlowScale(void) { return s_flow_scale.load(std::memory_order_acquire); }
bool SwitchLSFG_GetPerformance(void) { return s_performance.load(std::memory_order_acquire); }
bool SwitchLSFG_GetMakoScaler(void) { return s_mako_scaler.load(std::memory_order_acquire); }
uint32_t SwitchLSFG_GetMakoSharpness(void) { return s_mako_sharpness.load(std::memory_order_acquire); }
bool SwitchLSFG_GetMakoSMAA(void) { return s_mako_smaa.load(std::memory_order_acquire); }

uint32_t SwitchLSFG_DisplayRefreshHz(void) {
#ifdef __SWITCH2__
  return appletGetOperationMode() == AppletOperationMode_Handheld ? 120u : 60u;
#else
  return 60u;
#endif
}

void SwitchLSFG_RequestEnabled(bool enabled) {
  if (enabled && !s_available.load(std::memory_order_acquire))
    return;
  s_session_override.store(enabled ? 1 : 0, std::memory_order_release);
  s_reset_session.store(true, std::memory_order_release);
}

void SwitchLSFG_ResetSession(void) {
  s_reset_session.store(true, std::memory_order_release);
}

SwitchLSFGState SwitchLSFG_PollState() {
  SwitchLSFGState state;
  state.enabled = IsEnabledInternal();
  state.speed_control_state = s_speed_control_state.load(std::memory_order_acquire);
  state.active = state.enabled &&
                 s_in_game.load(std::memory_order_acquire) &&
                 !(state.speed_control_state & 1u);
  state.reset_session = s_reset_session.exchange(false, std::memory_order_acq_rel);
  state.flow_scale = s_flow_scale.load(std::memory_order_acquire);
  state.performance = s_performance.load(std::memory_order_acquire);
  state.mode = static_cast<SwitchLSFGMode>(s_mode.load(std::memory_order_acquire));
  state.multiplier = s_multiplier.load(std::memory_order_acquire);
  state.target_fps = s_target_fps.load(std::memory_order_acquire);
#ifdef __SWITCH2__
  state.fp16 = s_fp16.load(std::memory_order_acquire);
#else
  state.fp16 = false;
#endif
  return state;
}

SwitchMakoPostConfig SwitchLSFG_GetMakoPostConfig() {
  SwitchMakoPostConfig cfg;
  cfg.scaler_enabled = s_mako_scaler.load(std::memory_order_acquire);
  cfg.scaler_sharpness = s_mako_sharpness.load(std::memory_order_acquire);
  cfg.smaa_enabled = s_mako_smaa.load(std::memory_order_acquire);
  return cfg;
}

void SwitchLSFG_PollStateC(LsfgStateC *out) {
  if (!out) return;
  const SwitchLSFGState s = SwitchLSFG_PollState();
  out->enabled = s.enabled;
  out->active = s.active;
  out->reset_session = s.reset_session;
  out->speed_control_state = s.speed_control_state;
  out->flow_scale = s.flow_scale;
  out->performance = s.performance;
  out->mode = static_cast<int>(s.mode);
  out->multiplier = s.multiplier;
  out->target_fps = s.target_fps;
  out->fp16 = s.fp16;
}

LsfgSchedulerC *SwitchLSFG_SchedulerCreate(void) {
  return new (std::nothrow) LsfgSchedulerC();
}

void SwitchLSFG_SchedulerDestroy(LsfgSchedulerC *sched) {
  delete sched;
}

void SwitchLSFG_SchedulerReset(LsfgSchedulerC *sched) {
  if (sched) sched->inner.Reset();
}

void SwitchLSFG_SchedulerConfigure(LsfgSchedulerC *sched, int mode,
                                   uint32_t multiplier, uint32_t target_fps,
                                   uint32_t display_refresh_hz) {
  if (!sched) return;
  SwitchLSFGSchedulerConfig cfg;
  cfg.mode = mode == LSFG_MODE_FIXED ? SwitchLSFGMode::Fixed : SwitchLSFGMode::Adaptive;
  cfg.multiplier = multiplier;
  cfg.targetFps = target_fps;
  cfg.displayRefreshHz = display_refresh_hz;
  sched->inner.Configure(cfg);
}

void SwitchLSFG_SchedulerEvaluate(LsfgSchedulerC *sched, double now_sec,
                                  bool active, bool new_real_frame,
                                  uint32_t speed_control_state,
                                  bool reset_session, LsfgFramePlanC *out) {
  if (!out) return;
  std::memset(out, 0, sizeof(*out));
  if (!sched) return;
  const SwitchLSFGFramePlan plan = sched->inner.Evaluate(
      now_sec, active, new_real_frame, speed_control_state, reset_session);
  out->count = plan.count;
  for (uint32_t i = 0; i < 3u; ++i)
    out->timestamps[i] = plan.timestamps[i];
  out->reset_history = plan.resetHistory;
  out->high_rate_passthrough = plan.highRatePassthrough;
  out->update_history = plan.updateHistory;
  out->effective_target_hz = plan.effectiveTargetHz;
  out->smoothed_source_fps = plan.smoothedSourceFps;
  out->raw_interval_ms = plan.rawIntervalMs;
  out->reset_reason = plan.resetReason;
}

uint32_t SwitchLSFG_RequiredGeneratedCapacity(int mode, uint32_t multiplier,
                                              uint32_t display_refresh_hz) {
  SwitchLSFGSchedulerConfig cfg;
  cfg.mode = mode == LSFG_MODE_FIXED ? SwitchLSFGMode::Fixed : SwitchLSFGMode::Adaptive;
  cfg.multiplier = multiplier;
  cfg.displayRefreshHz = display_refresh_hz;
  return SwitchLSFGScheduler::RequiredGeneratedCapacity(cfg);
}
