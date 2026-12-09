#pragma once

namespace diffusion
{
// Append new IDs to preserve existing VST3 automation and session state.
enum Parameter : int
{
  kTime,
  kFeedback,
  kMix,
  kDecay,
  kDamping,
  kReverbMix,
  kRouting,
  kDelayEnabled,
  kReverbEnabled,
  kParallelBalance,
  kGlobalMix,
  kOutputTrim,
  kGlobalBypass,
  kDelayTimeMode,
  kDelayDivision,
  kDelayTransition,
  kPingPong,
  kReverbType,
  kDelayWidth,
  kNumParams
};
} // namespace diffusion
