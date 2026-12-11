#include "Diffusion.h"
#include "DiffusionEditor.h"
#include "Parameters.h"
#include "IPlug_include_in_plug_src.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace {
using namespace diffusion;
using Processor = EffectProcessor;
using Route = Processor::Route;

constexpr std::uint32_t kStateTag = 0x58464644; // DFFX
constexpr std::uint32_t kStateVersion = 2;
constexpr int kStateHeaderSize = 3 * sizeof(std::uint32_t);
constexpr int kBypassSize = sizeof(std::int32_t);
constexpr int kV1ParamCount = kDelayTimeMode;
constexpr int kV1StateSize = kStateHeaderSize + kV1ParamCount * sizeof(double);
constexpr int kStateSize = kStateHeaderSize + kNumParams * sizeof(double);
constexpr double kLegacyGlobalMix = 100.0;
constexpr double kDefaultBalance = 50.0;
constexpr int kSampleCodeScale = 32767;
static_assert(PLUG_WIDTH * kEditorLayoutHeight == PLUG_HEIGHT * kEditorLayoutWidth);
constexpr float kEditorScale = static_cast<float>(PLUG_WIDTH) / kEditorLayoutWidth;

bool IsStateSize(int remaining, int parameterBytes)
{
  return remaining == parameterBytes || remaining == parameterBytes + kBypassSize;
}

void UpdatePeak(std::atomic<float>& meter, double blockPeak, double falloff)
{
  const double peak = std::max(blockPeak, meter.load(std::memory_order_relaxed) * falloff);
  meter.store(peak > 1.0e-8 ? static_cast<float>(peak) : 0.f, std::memory_order_relaxed);
}
}

void DelayStereoMeter::Reset(double sampleRate) noexcept
{
  mFramesPerPoint = std::max(1, static_cast<int>(std::lround(sampleRate / 1600.0)));
  mFrames = 0;
  mStrength = 0.0;
  ++mWritten;
  mReset.store(mWritten, std::memory_order_release);
  mPublished.store(mWritten, std::memory_order_release);
}

void DelayStereoMeter::Push(double left, double right) noexcept
{
  const double strength = std::max(std::abs(left), std::abs(right));
  if (strength > mStrength && std::isfinite(left) && std::isfinite(right))
  {
    mStrength = strength;
    mLeft = left;
    mRight = right;
  }

  if (++mFrames < mFramesPerPoint)
    return;
  mFrames = 0;
  // Keep the strongest sample in each short time window so sparse echoes are visible.
  if (mStrength > 2.0 / kSampleCodeScale)
  {
    const double limit = std::max(1.0, mStrength);
    const auto encode = [limit](double sample) {
      return static_cast<std::uint64_t>(std::lround(sample / limit * kSampleCodeScale) + kSampleCodeScale);
    };
    ++mWritten;
    // The slot and its sequence fit in one atomic word, so the GUI can detect any overwritten slot.
    const auto record = (static_cast<std::uint64_t>(static_cast<std::uint32_t>(mWritten)) << 32) |
                        (encode(mRight) << 16) | encode(mLeft);
    mRecords[mWritten % kCapacity].store(record, std::memory_order_relaxed);
    mPublished.store(mWritten, std::memory_order_release);
  }
  mStrength = 0.0;
}

bool DelayStereoMeter::Read(std::uint64_t sequence, Point& point) const noexcept
{
  const auto record = mRecords[sequence % kCapacity].load(std::memory_order_relaxed);
  if (static_cast<std::uint32_t>(record >> 32) != static_cast<std::uint32_t>(sequence))
    return false;

  const int left = static_cast<int>(record & 0xFFFFU) - kSampleCodeScale;
  const int right = static_cast<int>((record >> 16) & 0xFFFFU) - kSampleCodeScale;
  point = {static_cast<float>(right - left) / kSampleCodeScale,
           static_cast<float>(left + right) / kSampleCodeScale};
  return true;
}

Diffusion::Diffusion(const iplug::InstanceInfo& info)
  : iplug::Plugin(info, iplug::MakeConfig(kNumParams, 1))
{
  processContextRequirements.needTempo();
  GetParam(kTime)->InitDouble("Time", 250.0, DelayLine::kMinDelayMs, DelayLine::kMaxDelayMs, 1.0, "ms");
  GetParam(kFeedback)->InitDouble("Feedback", 0.0, 0.0, DelayLine::kMaxFeedbackPercent, 1.0, "%");
  GetParam(kMix)->InitDouble("Mix", 100.0, 0.0, 100.0, 1.0, "%");
  GetParam(kDecay)->InitDouble("Decay", 2.4, Reverb::kMinDecaySeconds, Reverb::kMaxDecaySeconds, 0.1, "s");
  GetParam(kDamping)->InitDouble("Damping", 45.0, 0.0, Reverb::kMaxDampingPercent, 1.0, "%");
  GetParam(kReverbMix)->InitDouble("Reverb Mix", 30.0, 0.0, 100.0, 1.0, "%");
  // Preserve the normalized endpoints recorded by 0.2.0 automation.
  GetParam(kRouting)->InitEnum("Routing", 0, {"Delay > Reverb", "Reverb > Delay", "Parallel"});
  GetParam(kDelayEnabled)->InitBool("Delay On", true);
  GetParam(kReverbEnabled)->InitBool("Reverb On", false);
  GetParam(kParallelBalance)->InitDouble("Parallel Balance", kDefaultBalance, 0.0, 100.0, 1.0, "%");
  GetParam(kGlobalMix)->InitDouble("Global Mix", 50.0, 0.0, 100.0, 1.0, "%");
  GetParam(kOutputTrim)->InitDouble("Output", 0.0, Processor::kMinOutputDb, Processor::kMaxOutputDb, 0.1, "dB");
  GetParam(kGlobalBypass)->InitBool("Global Bypass", false);
  GetParam(kDelayTimeMode)->InitEnum("Delay Time Mode", static_cast<int>(DelayLine::TimeMode::Milliseconds),
                                   {"Milliseconds", "Sync"});
  auto* division = GetParam(kDelayDivision);
  division->InitEnum("Delay Division", static_cast<int>(DelayLine::Division::Quarter),
                     static_cast<int>(DelayLine::kTempoDivisionLabels.size()));
  for (int note = 0; note < static_cast<int>(DelayLine::kTempoDivisionLabels.size()); ++note)
    division->SetDisplayText(note, DelayLine::kTempoDivisionLabels[note]);
  GetParam(kDelayTransition)->InitEnum("Delay Transition", static_cast<int>(DelayLine::Transition::Fade),
                                     {"Repitch", "Fade", "Jump"});
  GetParam(kPingPong)->InitBool("Ping-Pong", false);
  GetParam(kReverbType)->InitEnum("Reverb Type", static_cast<int>(Reverb::Type::Diffuse),
                                {"Diffuse", "Room", "Hall", "Shimmer"});
  GetParam(kDelayWidth)->InitDouble("Delay Width", 100.0, 0.0, 100.0, 1.0, "%");
  MakeDefaultPreset("Default");

  mMakeGraphicsFunc = [this] {
    using namespace iplug::igraphics;
    return MakeGraphics(*this, kEditorLayoutWidth, kEditorLayoutHeight, PLUG_FPS, kEditorScale);
  };
  mLayoutFunc = [this](iplug::igraphics::IGraphics* graphics) {
    diffusion::LayoutEditor(graphics, mInputPeak, mOutputPeak, mDelayStereo);
  };
}

void Diffusion::OnReset()
{
  const double hostRate = GetSampleRate();
  const double sampleRate = hostRate >= 1000.0 && hostRate <= 768000.0 ? hostRate : 48000.0;
  mSampleRate.store(sampleRate, std::memory_order_relaxed);
  mProcessor.Reset(sampleRate, GetParameters());
  mInputPeak.store(0.f, std::memory_order_relaxed);
  mOutputPeak.store(0.f, std::memory_order_relaxed);
  mDelayStereo.Reset(sampleRate);
}

Steinberg::tresult PLUGIN_API Diffusion::process(Steinberg::Vst::ProcessData& data)
{
  // The pinned iPlug2 copies the tempo field even when the host marks it invalid.
  const auto* context = data.processContext;
  if (context && (context->state & Steinberg::Vst::ProcessContext::kTempoValid) &&
      std::isfinite(context->tempo) && context->tempo > 0.0)
    mTempoBpm.store(DelayLine::TempoBpm(context->tempo), std::memory_order_relaxed);
  return iplug::Plugin::process(data);
}

void Diffusion::ProcessBlock(iplug::sample** inputs, iplug::sample** outputs, int frameCount)
{
  const int inputChannels = NInChansConnected();
  const int outputChannels = NOutChansConnected();
  const auto* left = inputChannels > 0 ? inputs[0] : nullptr;
  const auto* right = inputChannels > 1 ? inputs[1] : left;
  const bool stereo = outputChannels > 1;
  const auto parameters = GetParameters();
  if (!parameters.legacyBlend)
    mLegacyBlend.store(false, std::memory_order_relaxed);
  mProcessor.SetParameters(parameters);

  double inputPeak = 0.0;
  double outputPeak = 0.0;
  for (int frame = 0; frame < frameCount; ++frame)
  {
    const DelayLine::Stereo dry{left ? left[frame] : 0.0, right ? right[frame] : 0.0};
    DelayLine::Stereo delayReturn{};
    const auto result = mProcessor.ProcessFrame(dry, !stereo, &delayReturn);
    mDelayStereo.Push(delayReturn[0], delayReturn[1]);
    inputPeak = std::max({inputPeak, std::abs(dry[0]), std::abs(dry[1])});
    if (outputChannels > 0)
    {
      outputs[0][frame] = static_cast<iplug::sample>(result[0]);
      outputPeak = std::max(outputPeak, std::abs(result[0]));
    }
    if (stereo)
    {
      outputs[1][frame] = static_cast<iplug::sample>(result[1]);
      outputPeak = std::max(outputPeak, std::abs(result[1]));
    }
  }

  const double falloff = std::exp(-frameCount / (0.25 * mSampleRate.load(std::memory_order_relaxed)));
  UpdatePeak(mInputPeak, inputPeak, falloff);
  UpdatePeak(mOutputPeak, outputPeak, falloff);
}

Steinberg::uint32 PLUGIN_API Diffusion::getTailSamples()
{
  const auto parameters = GetParameters();
  if (parameters.bypass || parameters.mixPercent == 0.0)
    return 0;

  const bool parallel = parameters.route == Route::Parallel;
  const bool delayOn = parameters.delayEnabled && parameters.delay.mixPercent > 0.0 &&
                       (!parallel || parameters.balancePercent < 100.0);
  const bool reverbOn = parameters.reverbEnabled && parameters.reverbAmountPercent > 0.0 &&
                        (!parallel || parameters.balancePercent > 0.0);
  const double feedback = parameters.delay.feedbackPercent / 100.0;
  const double repeats = feedback > 0.0 ? 1.0 + std::floor(std::log(1.0e-5) / std::log(feedback)) : 1.0;
  const double delaySeconds = delayOn ? DelayLine::TimeMilliseconds(parameters.delay) * repeats / 1000.0 : 0.0;
  const double reverbSeconds = reverbOn ? Reverb::TailSeconds(parameters.decaySeconds, parameters.reverbType) : 0.0;
  const double seconds = parallel ? std::max(delaySeconds, reverbSeconds) : delaySeconds + reverbSeconds;
  return static_cast<Steinberg::uint32>(std::ceil(seconds * mSampleRate.load(std::memory_order_relaxed)));
}

Steinberg::tresult PLUGIN_API Diffusion::setState(Steinberg::IBStream* stream)
{
  if (!stream)
    return Steinberg::kInvalidArgument;

  // The pinned wrapper seeks to the deserialize offset even if validation fails.
  // Read one byte past the maximum supported size to reject oversized states.
  std::array<char, kStateSize + kBypassSize + 1> bytes{};
  int size = 0;
  while (size < static_cast<int>(bytes.size()))
  {
    const int available = static_cast<int>(bytes.size()) - size;
    Steinberg::int32 read = 0;
    stream->read(bytes.data() + size, available, &read);
    if (read < 0 || read > available)
      return Steinberg::kResultFalse;
    if (read == 0)
      break;
    size += read;
  }
  if (size <= kBypassSize || size == static_cast<int>(bytes.size()))
    return Steinberg::kResultFalse;

  const int payloadSize = size - kBypassSize;
  std::int32_t savedBypass = 0;
  std::memcpy(&savedBypass, bytes.data() + payloadSize, kBypassSize);
  if (savedBypass != 0 && savedBypass != 1)
    return Steinberg::kResultFalse;

  iplug::IByteChunk payload;
  if (payload.PutBytes(bytes.data(), payloadSize) != payloadSize || UnserializeState(payload, 0) != payloadSize)
    return Steinberg::kResultFalse;

  UpdateParams(this, savedBypass);
  OnRestoreState();
  return Steinberg::kResultOk;
}

bool Diffusion::SerializeState(iplug::IByteChunk& chunk) const
{
  const std::uint32_t flags = GetParameters().legacyBlend ? 1U : 0U;
  return chunk.Put(&kStateTag) > 0 && chunk.Put(&kStateVersion) > 0 &&
         chunk.Put(&flags) > 0 && SerializeParams(chunk);
}

int Diffusion::UnserializeState(const iplug::IByteChunk& chunk, int startPos)
{
  if (startPos < 0 || startPos > chunk.Size())
    return -1;

  const int remaining = chunk.Size() - startPos;
  int position = startPos;
  int count = 0;
  bool legacy = true;
  if (IsStateSize(remaining, kStateSize) || IsStateSize(remaining, kV1StateSize))
  {
    std::uint32_t tag = 0, version = 0, flags = 0;
    position = chunk.Get(&tag, position);
    position = chunk.Get(&version, position);
    position = chunk.Get(&flags, position);
    if (position < 0 || tag != kStateTag || flags > 1)
      return -1;
    if (version == kStateVersion && IsStateSize(remaining, kStateSize))
      count = kNumParams;
    else if (version == 1 && IsStateSize(remaining, kV1StateSize))
      count = kV1ParamCount;
    else
      return -1;
    legacy = flags != 0;
  }
  else if (IsStateSize(remaining, kDelayEnabled * sizeof(double)))
  {
    count = kDelayEnabled; // 0.2.0
  }
  else if (IsStateSize(remaining, kDecay * sizeof(double)))
  {
    count = kDecay; // 0.1.0
  }
  else
    return -1;

  std::array<double, kNumParams> values{};
  for (int id = 0; id < kNumParams; ++id)
  {
    const auto* param = GetParam(id);
    double value = param->GetDefault();
    if (id < count)
    {
      position = chunk.Get(&value, position);
      if (position < 0 || !std::isfinite(value))
        return -1;
    }
    values[id] = std::clamp(value, param->GetMin(), param->GetMax());
  }

  if (count < kV1ParamCount)
  {
    if (count == kDecay)
      values[kReverbMix] = 0.0;
    else if (values[kRouting] >= 0.5)
      values[kRouting] = static_cast<double>(Route::Parallel);
    values[kReverbEnabled] = 1.0;
    values[kGlobalMix] = kLegacyGlobalMix;
  }

  iplug::IByteChunk validated;
  if (validated.PutBytes(values.data(), kNumParams * sizeof(double)) <= 0 ||
      UnserializeParams(validated, 0) < 0)
    return -1;
  mLegacyBlend.store(legacy, std::memory_order_relaxed);
  // The host wrapper consumes its bypass flag immediately after this payload.
  return position;
}

Processor::Parameters Diffusion::GetParameters() const
{
  const auto value = [this](int id) {
    const auto* param = GetParam(id);
    const double current = param->Value();
    return std::isfinite(current) ? std::clamp(current, param->GetMin(), param->GetMax())
                                  : param->GetDefault();
  };

  Processor::Parameters parameters;
  parameters.delay = {value(kTime), value(kFeedback), value(kMix)};
  parameters.delay.timeMode = static_cast<DelayLine::TimeMode>(std::lround(value(kDelayTimeMode)));
  parameters.delay.division = static_cast<DelayLine::Division>(std::lround(value(kDelayDivision)));
  parameters.delay.transition = static_cast<DelayLine::Transition>(std::lround(value(kDelayTransition)));
  parameters.delay.pingPong = value(kPingPong) >= 0.5;
  parameters.delay.tempoBpm = mTempoBpm.load(std::memory_order_relaxed);
  parameters.delay.widthPercent = value(kDelayWidth);
  parameters.decaySeconds = value(kDecay);
  parameters.dampingPercent = value(kDamping);
  parameters.reverbAmountPercent = value(kReverbMix);
  parameters.reverbType = static_cast<Reverb::Type>(std::lround(value(kReverbType)));
  parameters.delayEnabled = value(kDelayEnabled) >= 0.5;
  parameters.reverbEnabled = value(kReverbEnabled) >= 0.5;
  const double route = value(kRouting);
  parameters.route = route >= 1.5 ? Route::Parallel : (route >= 0.5 ? Route::ReverbToDelay : Route::DelayToReverb);
  parameters.balancePercent = value(kParallelBalance);
  parameters.mixPercent = value(kGlobalMix);
  parameters.outputDb = value(kOutputTrim);
  parameters.bypass = value(kGlobalBypass) >= 0.5;
  parameters.legacyBlend = mLegacyBlend.load(std::memory_order_relaxed) &&
    parameters.delayEnabled && parameters.reverbEnabled && parameters.route != Route::ReverbToDelay &&
    parameters.balancePercent == kDefaultBalance && parameters.mixPercent == kLegacyGlobalMix;
  return parameters;
}
