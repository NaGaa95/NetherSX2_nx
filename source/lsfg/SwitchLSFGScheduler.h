// SPDX-License-Identifier: GPL-3.0-or-later
//
// Shared Switch / Switch 2 frame-generation scheduler and pacing policy.
// Incorporates scheduling, cadence-snap, warmup, and fractional-timestamp
// planning concepts from MAKO (GPL-3.0-or-later), adapted for Nintendo Switch
// (Maxwell, 60 Hz) and Switch 2 (Ampere-class, 60/120 Hz) without Linux or
// display-server dependencies.

#pragma once

#include <array>
#include <cstdint>

enum class SwitchLSFGMode : uint8_t
{
	Fixed = 0,    // Configurable fixed 2x-4x with PAL 25/50 & NTSC 30/60 cadence handling
	Adaptive = 1, // Adaptive fractional/integer generation targeting display or chosen FPS
};

struct SwitchLSFGFramePlan
{
	static constexpr uint32_t kMaxGeneratedFrames = 3; // Up to 4x total output (3 generated + 1 real)

	uint32_t count = 0;
	std::array<float, kMaxGeneratedFrames> timestamps{};
	bool resetHistory = false;
	bool highRatePassthrough = false;
	bool updateHistory = false;
	uint32_t effectiveTargetHz = 60;
	float smoothedSourceFps = 0.0f;
	float rawIntervalMs = 0.0f;
	const char* resetReason = nullptr;
};

struct SwitchLSFGSchedulerConfig
{
	SwitchLSFGMode mode = SwitchLSFGMode::Adaptive;
	uint32_t multiplier = 2;    // Fixed multiplier (2..4) or Adaptive max multiplier cap (2..4)
	uint32_t targetFps = 0;     // Adaptive target FPS (0 = follow display refresh)
	uint32_t displayRefreshHz = 60;
};

// Pure state machine shared by Vulkan, Deko3D, and Drako3D backends.
// All timestamps are monotonic seconds (e.g. steady_clock / armTicksToNs).
class SwitchLSFGScheduler
{
public:
	static constexpr uint32_t kMinMultiplier = 2;
	static constexpr uint32_t kMaxMultiplier = 4;

	void Reset();
	void Configure(const SwitchLSFGSchedulerConfig& config);

	// Plans how many interpolated frames (0..3) and at what normalized timestamps in (0, 1)
	// should be synthesized before presenting the newly rendered real frame.
	//
	// - nowSec: monotonic timestamp in seconds
	// - active: LSFG is enabled, in-game, and not in fast-forward
	// - newRealFrame: the emulator rendered a new distinct frame this present
	// - speedControlState: monotonic counter toggled on fast-forward / speed changes
	// - resetSession: explicit session / scene reset requested
	[[nodiscard]] SwitchLSFGFramePlan Evaluate(
		double nowSec,
		bool active,
		bool newRealFrame,
		uint32_t speedControlState,
		bool resetSession);

	// Returns whether a nominal source rate (e.g. 25, 30, 50, 60 FPS) is eligible for
	// frame generation under the current mode, multiplier, target, and display refresh.
	[[nodiscard]] static bool SupportsSourceRate(
		float sourceFps,
		const SwitchLSFGSchedulerConfig& config);

	// Maximum generated frames (1..3) that the backend needs to allocate buffers for.
	[[nodiscard]] static uint32_t RequiredGeneratedCapacity(const SwitchLSFGSchedulerConfig& config);

	[[nodiscard]] uint32_t EffectiveTargetHz() const;
	[[nodiscard]] bool HighRateSource() const { return m_highRateSource; }
	[[nodiscard]] double SmoothedIntervalSec() const { return m_smoothedIntervalSec; }
	[[nodiscard]] double AveragePresentIntervalSec() const { return m_smoothedIntervalSec; }

private:
	SwitchLSFGFramePlan EvaluateFixed(double nowSec, bool active, bool newRealFrame, double rawIntervalSec, bool discontinuity);
	SwitchLSFGFramePlan EvaluateAdaptive(double nowSec, bool active, bool newRealFrame, double rawIntervalSec, bool discontinuity);

	void ResetTimingOnly();
	static uint32_t ClampMultiplier(uint32_t m);
	static uint32_t ClampRefreshHz(uint32_t hz);

	SwitchLSFGSchedulerConfig m_config{};

	bool m_wasActive = false;
	uint32_t m_lastSpeedState = 0;

	bool m_haveLastTimestamp = false;
	double m_lastRealSec = 0.0;
	double m_smoothedIntervalSec = 0.0;
	uint32_t m_validIntervals = 0;
	uint32_t m_historyFrames = 0;
	uint32_t m_consecutiveOutliers = 0;
	int8_t m_outlierDirection = 0; // -1 = faster than smoothed, +1 = slower than smoothed

	// Hysteresis state for native/high-rate passthrough
	bool m_highRateSource = false;
	uint32_t m_highRateVotes = 0;
	uint32_t m_lowRateVotes = 0;

	// Adaptive integer-cadence lock & fractional generated-frame credit accumulator
	uint32_t m_snappedMultiplier = 0;
	double m_phaseSec = 0.0;
	bool m_phaseInitialized = false;
};
