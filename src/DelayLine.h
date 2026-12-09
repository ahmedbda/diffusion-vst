#pragma once

#include "LinearRamp.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <numeric>
#include <vector>

namespace diffusion
{
class DelayLine
{
public:
  static constexpr double kMinDelayMs = 10.0;
  static constexpr double kMaxDelayMs = 1000.0;
  static constexpr double kMinTempoBpm = 30.0;
  static constexpr double kMaxTempoBpm = 360.0;
  static constexpr double kDefaultTempoBpm = 120.0;
  static constexpr double kMaxSyncedDelayMs = 4.0 * 60000.0 / kMinTempoBpm;
  static constexpr double kMaxFeedbackPercent = 90.0;
  static constexpr double kMaxMixPercent = 100.0;
  static constexpr double kMaxWidthPercent = 100.0;

  enum class TimeMode { Milliseconds, Sync };
  enum class Division
  {
    Whole, Half, Quarter, Eighth, Sixteenth, ThirtySecond,
    DottedHalf, DottedQuarter, DottedEighth, DottedSixteenth, DottedThirtySecond,
    TripletHalf, TripletQuarter, TripletEighth, TripletSixteenth, TripletThirtySecond,
    Count
  };
  enum class Transition { Repitch, Fade, Jump };

  static constexpr std::array<const char*, static_cast<std::size_t>(Division::Count)> kTempoDivisionLabels{
    "1/1", "1/2", "1/4", "1/8", "1/16", "1/32",
    "1/2 D", "1/4 D", "1/8 D", "1/16 D", "1/32 D",
    "1/2 T", "1/4 T", "1/8 T", "1/16 T", "1/32 T"
  };

  struct Parameters
  {
    double timeMs = 350.0;
    double feedbackPercent = 35.0;
    double mixPercent = 35.0;
    TimeMode timeMode = TimeMode::Milliseconds;
    Division division = Division::Quarter;
    Transition transition = Transition::Fade;
    bool pingPong = false;
    double tempoBpm = kDefaultTempoBpm;
    double widthPercent = kMaxWidthPercent;
  };

  // BPM measures quarter notes. Dotted notes are 3/2 of the straight length;
  // triplets are 2/3. Nonpositive or nonfinite BPM means no valid tempo.
  static double TempoBpm(double bpm) noexcept
  {
    return std::isfinite(bpm) && bpm > 0.0 ? std::clamp(bpm, kMinTempoBpm, kMaxTempoBpm)
                                          : kDefaultTempoBpm;
  }

  static double TimeMilliseconds(const Parameters& parameters) noexcept
  {
    if (parameters.timeMode == TimeMode::Sync)
    {
      static constexpr std::array<double, kTempoDivisionLabels.size()> quarterNotes{
        4.0, 2.0, 1.0, 0.5, 0.25, 0.125,
        3.0, 1.5, 0.75, 0.375, 0.1875,
        4.0 / 3.0, 2.0 / 3.0, 1.0 / 3.0, 1.0 / 6.0, 1.0 / 12.0
      };
      auto division = static_cast<std::size_t>(parameters.division);
      if (division >= quarterNotes.size())
        division = static_cast<std::size_t>(Division::Quarter);
      return 60000.0 / TempoBpm(parameters.tempoBpm) * quarterNotes[division];
    }

    const double time = std::isfinite(parameters.timeMs) ? parameters.timeMs : Parameters{}.timeMs;
    return std::clamp(time, kMinDelayMs, kMaxDelayMs);
  }

  using Stereo = std::array<double, 2>;

  struct Frame
  {
    Stereo wet;
    double mix;
  };

  void Reset(double sampleRate, const Parameters& parameters)
  {
    if (!std::isfinite(sampleRate) || sampleRate < 1.0 || sampleRate > 768000.0)
      sampleRate = 48000.0;

    const double samplesPerMs = sampleRate / 1000.0;
    const double maximumDelay = TimeAtRate(kMaxSyncedDelayMs, samplesPerMs);
    mBuffer.assign(static_cast<std::size_t>(std::ceil(maximumDelay)) + 1, {});

    mWriteIndex = 0;
    mValidFrames = 0;
    mSamplesPerMs = samplesPerMs;
    mRampFrames = std::max(1, static_cast<int>(std::round(0.020 * sampleRate)));
    mRepitchFrames = std::max(1, static_cast<int>(std::round(0.080 * sampleRate)));
    mDelaySamples = DelaySamples(parameters);
    mNextDelaySamples = mDelaySamples;
    mTargetDelay = mDelaySamples;
    mTapFadeRemaining = 0;
    mTransition = mRequestedTransition = ValidTransition(parameters.transition);
    mRepitchTap.Reset(mDelaySamples);
    mPingPong.Reset(parameters.pingPong ? 1.0 : 0.0);
    mFeedback.Reset(Feedback(parameters.feedbackPercent));
    mMix.Reset(Mix(parameters.mixPercent));
    mWidth.Reset(Width(parameters.widthPercent));
  }

  void SetParameters(const Parameters& parameters) noexcept
  {
    mTargetDelay = DelaySamples(parameters);
    mRequestedTransition = ValidTransition(parameters.transition);
    mPingPong.SetTarget(parameters.pingPong ? 1.0 : 0.0, mRampFrames);
    mFeedback.SetTarget(Feedback(parameters.feedbackPercent), mRampFrames);
    mMix.SetTarget(Mix(parameters.mixPercent), mRampFrames);
    mWidth.SetTarget(Width(parameters.widthPercent), mRampFrames);
  }

  void Invalidate() noexcept { mValidFrames = 0; }

  Frame ProcessFrame(const Stereo& dry, bool mono = false) noexcept
  {
    if (mBuffer.empty())
      return {{}, 0.0};

    UpdateTime();
    const bool fading = mTapFadeRemaining > 0;
    const Tap from = GetTap(mDelaySamples);
    const Tap to = fading ? GetTap(mNextDelaySamples) : from;
    const double fade = fading ? 1.0 - static_cast<double>(mTapFadeRemaining) / mRampFrames : 0.0;
    const double feedback = mFeedback.Advance();
    auto& write = mBuffer[mWriteIndex];
    Frame result{{}, mMix.Advance()};

    for (std::size_t channel = 0; channel < dry.size(); ++channel)
    {
      const double previousTap = Read(from, channel);
      result.wet[channel] = fading ? std::lerp(previousTap, Read(to, channel), fade) : previousTap;
    }

    const double pingPong = mPingPong.Advance();
    Stereo injection = dry;
    Stereo feedbackTaps = result.wet;
    if (!mono && pingPong != 0.0)
    {
      // Start on the left even when the input is centered, then swap sides on each round trip.
      injection[0] = std::lerp(dry[0], std::midpoint(dry[0], dry[1]), pingPong);
      injection[1] = std::lerp(dry[1], 0.0, pingPong);
      feedbackTaps[0] = std::lerp(result.wet[0], result.wet[1], pingPong);
      feedbackTaps[1] = std::lerp(result.wet[1], result.wet[0], pingPong);
    }

    for (std::size_t channel = 0; channel < dry.size(); ++channel)
    {
      const double returnSignal = feedbackTaps[channel] * feedback;
      // Stop inaudible feedback tails before the arithmetic becomes subnormal.
      const double next = injection[channel] + (std::abs(returnSignal) < 1.0e-24 ? 0.0 : returnSignal);
      write[channel] = std::isfinite(next) ? next : 0.0;
    }

    // Narrow the audible echoes after writing the original taps into feedback.
    const double width = mWidth.Advance();
    if (!mono && width != 1.0)
    {
      const double center = std::midpoint(result.wet[0], result.wet[1]);
      result.wet[0] = std::lerp(center, result.wet[0], width);
      result.wet[1] = std::lerp(center, result.wet[1], width);
    }

    if (++mWriteIndex == mBuffer.size())
      mWriteIndex = 0;
    if (mValidFrames < mBuffer.size())
      ++mValidFrames;
    if (fading && --mTapFadeRemaining == 0)
      mDelaySamples = mNextDelaySamples;
    return result;
  }

  template <typename Sample>
  void Process(const Sample* const* inputs, Sample* const* outputs, int frameCount,
               int inputChannels, int outputChannels, const Parameters& parameters) noexcept
  {
    if (!outputs || outputChannels < 1 || frameCount < 1)
      return;

    const Sample* left = inputs && inputChannels > 0 ? inputs[0] : nullptr;
    const Sample* right = inputs && inputChannels > 1 ? inputs[1] : left;
    const std::array<Sample*, 2> destinations{outputs[0], outputChannels > 1 ? outputs[1] : nullptr};
    SetParameters(parameters);

    for (int frame = 0; frame < frameCount; ++frame)
    {
      // Fetch both inputs before writing either output, including for in-place processing.
      const Stereo dry{left ? static_cast<double>(left[frame]) : 0.0,
                       right ? static_cast<double>(right[frame]) : 0.0};
      const auto [wet, mix] = ProcessFrame(dry, outputChannels < 2);

      for (std::size_t channel = 0; channel < destinations.size(); ++channel)
      {
        if (destinations[channel])
        {
          const double result = mix == 0.0 ? dry[channel] : std::lerp(dry[channel], wet[channel], mix);
          destinations[channel][frame] = static_cast<Sample>(result);
        }
      }
    }

    for (int channel = 2; channel < outputChannels; ++channel)
      if (outputs[channel])
        std::fill_n(outputs[channel], frameCount, Sample{});
  }

private:
  struct Tap
  {
    std::size_t recent;
    std::size_t older;
    double fraction;
    bool recentValid;
    bool olderValid;
  };

  static double TimeAtRate(double timeMs, double samplesPerMs) noexcept
  {
    return std::max(1.0, timeMs * samplesPerMs);
  }

  double DelaySamples(const Parameters& parameters) const noexcept
  {
    return TimeAtRate(TimeMilliseconds(parameters), mSamplesPerMs);
  }

  static Transition ValidTransition(Transition transition) noexcept
  {
    return transition == Transition::Repitch || transition == Transition::Jump ? transition : Transition::Fade;
  }

  void UpdateTime() noexcept
  {
    if (mValidFrames == 0)
    {
      // The first host tempo often arrives after Reset. With no existing echo,
      // fading or gliding from the old setting can alter the very first hit.
      mDelaySamples = mNextDelaySamples = mTargetDelay;
      mTapFadeRemaining = 0;
      mTransition = mRequestedTransition;
      mRepitchTap.Reset(mDelaySamples);
      mPingPong.Reset(mPingPong.Target());
      mWidth.Reset(mWidth.Target());
      return;
    }

    // Let an active crossfade complete before choosing a new tap or transition.
    if (mTapFadeRemaining != 0)
      return;

    if (mRequestedTransition != mTransition)
    {
      mTransition = mRequestedTransition;
      if (mTransition == Transition::Repitch)
        mRepitchTap.Reset(mDelaySamples);
    }

    switch (mTransition)
    {
      case Transition::Repitch:
        mRepitchTap.SetTarget(mTargetDelay, mRepitchFrames);
        mDelaySamples = mRepitchTap.Advance();
        break;
      case Transition::Fade:
        if (mTargetDelay != mDelaySamples)
        {
          mNextDelaySamples = mTargetDelay;
          mTapFadeRemaining = mRampFrames;
        }
        break;
      case Transition::Jump:
        mDelaySamples = mTargetDelay;
        break;
    }
  }

  static double Feedback(double percent) noexcept
  {
    if (!std::isfinite(percent))
      percent = Parameters{}.feedbackPercent;
    return std::clamp(percent, 0.0, kMaxFeedbackPercent) / 100.0;
  }

  static double Mix(double percent) noexcept
  {
    if (!std::isfinite(percent))
      percent = Parameters{}.mixPercent;
    return std::clamp(percent, 0.0, kMaxMixPercent) / 100.0;
  }

  static double Width(double percent) noexcept
  {
    if (!std::isfinite(percent))
      percent = kMaxWidthPercent;
    return std::clamp(percent, 0.0, kMaxWidthPercent) / 100.0;
  }

  Tap GetTap(double delaySamples) const noexcept
  {
    const auto whole = static_cast<std::size_t>(delaySamples);
    const auto recent = mWriteIndex >= whole ? mWriteIndex - whole
                                             : mBuffer.size() - (whole - mWriteIndex);
    const auto older = recent == 0 ? mBuffer.size() - 1 : recent - 1;
    return {recent, older, delaySamples - static_cast<double>(whole),
            whole <= mValidFrames, whole < mValidFrames};
  }

  double Read(const Tap& tap, std::size_t channel) const noexcept
  {
    const double recent = tap.recentValid ? mBuffer[tap.recent][channel] : 0.0;
    const double older = tap.olderValid ? mBuffer[tap.older][channel] : 0.0;
    return std::lerp(recent, older, tap.fraction);
  }

  std::vector<Stereo> mBuffer;
  std::size_t mWriteIndex = 0;
  // Reads older than this age are silent, so invalidation never scans the ring.
  std::size_t mValidFrames = 0;
  double mSamplesPerMs = 48.0;
  double mDelaySamples = 1.0;
  double mNextDelaySamples = 1.0;
  double mTargetDelay = 1.0;
  int mRampFrames = 1;
  int mRepitchFrames = 1;
  int mTapFadeRemaining = 0;
  Transition mTransition = Transition::Fade;
  Transition mRequestedTransition = Transition::Fade;
  LinearRamp mRepitchTap;
  LinearRamp mPingPong;
  LinearRamp mFeedback;
  LinearRamp mMix;
  LinearRamp mWidth;
};
} // namespace diffusion
