#pragma once

#include "DiffusionEditor.h"
#include "EffectProcessor.h"
#include "IPlug_include_in_plug_hdr.h"

#include <atomic>

class Diffusion final : public iplug::Plugin
{
public:
  explicit Diffusion(const iplug::InstanceInfo& info);

  void OnReset() override;
  Steinberg::tresult PLUGIN_API process(Steinberg::Vst::ProcessData& data) override;
  void ProcessBlock(iplug::sample** inputs, iplug::sample** outputs, int frameCount) override;
  Steinberg::uint32 PLUGIN_API getTailSamples() override;
  Steinberg::tresult PLUGIN_API setState(Steinberg::IBStream* stream) override;
  bool SerializeState(iplug::IByteChunk& chunk) const override;
  int UnserializeState(const iplug::IByteChunk& chunk, int startPos) override;

private:
  diffusion::EffectProcessor::Parameters GetParameters() const;

  diffusion::EffectProcessor mProcessor;
  std::atomic<bool> mLegacyBlend{false};
  std::atomic<double> mSampleRate{48000.0};
  std::atomic<double> mTempoBpm{diffusion::DelayLine::kDefaultTempoBpm};
  std::atomic<float> mInputPeak{0.f};
  std::atomic<float> mOutputPeak{0.f};
  diffusion::DelayStereoMeter mDelayStereo;
};
