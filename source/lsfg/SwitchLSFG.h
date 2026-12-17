/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * Shared LSFG frame-generation and open MAKO post-processing runtime state for
 * NetherSX2_nx (Deko3D / Drako3D and Vulkan backends).
 *
 * Frame-generation shaders are extracted at runtime from the user-supplied
 * Lossless.dll (never bundled). Open MAKO Spatial Scaler (GPL-3.0-or-later)
 * and MAKO SMAA 1x HIGH (MIT) operate independently of Lossless.dll.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
#include "SwitchLSFGScheduler.h"
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef enum LsfgMode {
  LSFG_MODE_FIXED = 0,
  LSFG_MODE_ADAPTIVE = 1,
} LsfgMode;

typedef struct LsfgSchedulerC LsfgSchedulerC;

typedef struct LsfgFramePlanC {
  uint32_t count;
  float timestamps[3];
  bool reset_history;
  bool high_rate_passthrough;
  bool update_history;
  uint32_t effective_target_hz;
  float smoothed_source_fps;
  float raw_interval_ms;
  const char *reset_reason;
} LsfgFramePlanC;

typedef struct LsfgStateC {
  bool enabled;
  bool active;
  bool reset_session;
  uint32_t speed_control_state;
  float flow_scale;
  bool performance;
  int mode;
  uint32_t multiplier;
  uint32_t target_fps;
  bool fp16;
} LsfgStateC;

const char *SwitchLSFG_DllPath(void);
const char *SwitchLSFG_VkPipelineCachePath(void);
const char *SwitchLSFG_DekoCacheRoot(void);

/* Reads launcher settings from prefs and checks for Lossless.dll. */
void SwitchLSFG_Configure(bool deko3d);
bool SwitchLSFG_IsConfigured(void);

/* Re-reads runtime-changeable LSFG and MAKO post-processing settings from prefs. */
void SwitchLSFG_ReloadRuntimeSettings(void);

/* Updates game/menu and fast-forward state (called from the UI/main thread). */
void SwitchLSFG_SetGameState(bool in_game, bool fast_forward);

/* Updates backend availability, native-rate passthrough, and shader-prep status. */
void SwitchLSFG_SetStatus(bool available, bool high_rate, bool preparing);

bool SwitchLSFG_IsPrepared(void);
bool SwitchLSFG_IsInstalled(void);
bool SwitchLSFG_IsAvailable(void);
bool SwitchLSFG_IsPreparing(void);
bool SwitchLSFG_IsEnabled(void);
bool SwitchLSFG_IsHighRatePassthrough(void);
bool SwitchLSFG_WantsFp16(void);

int SwitchLSFG_GetMode(void);
uint32_t SwitchLSFG_GetMultiplier(void);
uint32_t SwitchLSFG_GetTargetFps(void);
float SwitchLSFG_GetFlowScale(void);
bool SwitchLSFG_GetPerformance(void);
bool SwitchLSFG_GetMakoScaler(void);
uint32_t SwitchLSFG_GetMakoSharpness(void);
bool SwitchLSFG_GetMakoSMAA(void);
uint32_t SwitchLSFG_DisplayRefreshHz(void);

void SwitchLSFG_RequestEnabled(bool enabled);
void SwitchLSFG_ResetSession(void);

/* C ABI helpers for the Vulkan present hook in source/hooks/vk.c. */
void SwitchLSFG_PollStateC(LsfgStateC *out);
LsfgSchedulerC *SwitchLSFG_SchedulerCreate(void);
void SwitchLSFG_SchedulerDestroy(LsfgSchedulerC *sched);
void SwitchLSFG_SchedulerReset(LsfgSchedulerC *sched);
void SwitchLSFG_SchedulerConfigure(LsfgSchedulerC *sched, int mode,
                                   uint32_t multiplier, uint32_t target_fps,
                                   uint32_t display_refresh_hz);
void SwitchLSFG_SchedulerEvaluate(LsfgSchedulerC *sched, double now_sec,
                                  bool active, bool new_real_frame,
                                  uint32_t speed_control_state,
                                  bool reset_session, LsfgFramePlanC *out);
uint32_t SwitchLSFG_RequiredGeneratedCapacity(int mode, uint32_t multiplier,
                                              uint32_t display_refresh_hz);

#ifdef __cplusplus
}

struct SwitchLSFGState {
  bool enabled = false;
  bool active = false;
  bool reset_session = false;
  uint32_t speed_control_state = 0;
  float flow_scale = 0.25f;
  bool performance = true;
  SwitchLSFGMode mode = SwitchLSFGMode::Adaptive;
  uint32_t multiplier = 2;
  uint32_t target_fps = 0;
  bool fp16 = false;
};

struct SwitchMakoPostConfig {
  bool scaler_enabled = false;
  uint32_t scaler_sharpness = 50;
  bool smaa_enabled = false;
};

SwitchLSFGState SwitchLSFG_PollState();
SwitchMakoPostConfig SwitchLSFG_GetMakoPostConfig();
#endif
