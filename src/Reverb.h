#pragma once

#include "LinearRamp.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <vector>

namespace diffusion
{
class Reverb
{
public:
  enum class Type { Diffuse, Room, Hall, Shimmer };

  static constexpr double kMinDecaySeconds = 0.3;
  static constexpr double kMaxDecaySeconds = 8.0;
  static constexpr double kMaxDampingPercent = 100.0;

  static double TailSeconds(double decaySeconds, Type type) noexcept
  {
    const double decay = Decay(decaySeconds);
    switch (type)
    {
      case Type::Room: return 0.04 + 2.0 * decay;
      case Type::Hall: return 0.15 + 2.0 * decay;
      case Type::Shimmer: return 0.25 + 4.0 * decay;
      case Type::Diffuse:
      default: return 0.08 + 2.0 * decay;
    }
  }

  void Reset(double sampleRate, double decaySeconds, double dampingPercent, Type type = Type::Diffuse)
  {
    mReady = false;
    mSampleRate = std::isfinite(sampleRate) && sampleRate >= 1000.0 && sampleRate <= 768000.0
                      ? sampleRate : 48000.0;
    mRampFrames = std::max(1, static_cast<int>(std::round(0.030 * mSampleRate)));
    mTypeRampFrames = std::max(1, static_cast<int>(std::round(0.020 * mSampleRate)));
    mHighpassPole = std::exp(-2.0 * std::numbers::pi * 20.0 / mSampleRate);
    mShimmerRelease = std::exp(-1.0 / (0.045 * mSampleRate));
    mShimmerSmoothing = std::exp(-1.0 / (0.006 * mSampleRate));

    std::size_t longestReflection = 1;
    for (const auto& space : kSpaces)
      for (const auto& channel : space.reflections)
        for (const auto& tap : channel)
          longestReflection = std::max(longestReflection, Frames(tap.seconds));

    for (std::size_t channel = 0; channel < mDiffusers.size(); ++channel)
    {
      for (std::size_t stage = 0; stage < mDiffusers[channel].size(); ++stage)
      {
        std::size_t frames = 1;
        for (const auto& space : kSpaces)
          frames = std::max(frames, Frames(space.diffuserSeconds[channel][stage]));
        mDiffusers[channel][stage].Prepare(frames);
      }

      mEarly[channel].Prepare(longestReflection);
      mEarly[channel].SetLength(longestReflection);
      const auto& taps = kShimmerTapSeconds[channel];
      mShimmer[channel].Prepare(mSampleRate, Frames(kGrainSeconds[channel]),
                                {Frames(taps[0]), Frames(taps[1]), Frames(taps[2])});
    }

    for (std::size_t line = 0; line < mLate.size(); ++line)
    {
      std::size_t frames = 1;
      for (const auto& space : kSpaces)
        frames = std::max(frames, Frames(space.lateSeconds[line]));
      mLate[line].Prepare(frames);
    }

    mDecay = Decay(decaySeconds);
    mDamping = Damping(dampingPercent);
    mRequestedType = ValidType(type);
    SetType(mRequestedType);
    mTypeLevel.Reset(1.0);
    mReady = true;
  }

  void SetParameters(double decaySeconds, double dampingPercent) noexcept
  {
    SetParameters(decaySeconds, dampingPercent, mRequestedType);
  }

  void SetParameters(double decaySeconds, double dampingPercent, Type type) noexcept
  {
    if (!mReady)
      return;

    mRequestedType = ValidType(type);
    mTypeLevel.SetTarget(mRequestedType == mType ? 1.0 : 0.0, mTypeRampFrames);
    const double decay = Decay(decaySeconds);
    const double damping = Damping(dampingPercent);
    if (decay == mDecay && damping == mDamping)
      return;

    mDecay = decay;
    mDamping = damping;
    mTarget = CoefficientsFor(decay, damping);
    for (std::size_t line = 0; line < mLate.size(); ++line)
      mStep.feedback[line] = (mTarget.feedback[line] - mCurrent.feedback[line]) / mRampFrames;
    mStep.tapWeight = (mTarget.tapWeight - mCurrent.tapWeight) / mRampFrames;
    mStep.stateWeight = (mTarget.stateWeight - mCurrent.stateWeight) / mRampFrames;
    mStep.drive = (mTarget.drive - mCurrent.drive) / mRampFrames;
    mRampRemaining = mRampFrames;
  }

  void Invalidate() noexcept
  {
    for (auto& channel : mDiffusers)
      for (auto& stage : channel)
        stage.Invalidate();
    for (auto& line : mLate)
      line.Invalidate();
    for (auto& channel : mEarly)
      channel.Invalidate();
    for (auto& channel : mShimmer)
      channel.Invalidate();
    mShimmerInputPeak = 0.0;
    mShimmerGain = 1.0;
    mInputState = {};
    mDampedState.fill(0.0);
  }

  std::array<double, 2> ProcessFrame(double left, double right) noexcept
  {
    if (!mReady)
      return {};

    const double typeLevel = mTypeLevel.Advance();
    if (typeLevel == 0.0 && mRequestedType != mType)
    {
      SetType(mRequestedType);
      mTypeLevel.SetTarget(1.0, mTypeRampFrames);
    }

    AdvanceCoefficients();
    const std::array highpassed{Highpass(0, left), Highpass(1, right)};
    const std::array input{mCurrent.drive * Diffuse(0, highpassed[0]),
                           mCurrent.drive * Diffuse(1, highpassed[1])};
    std::array<double, kLineCount> feedback{};
    std::array<double, 2> wet{};

    for (std::size_t line = 0; line < mLate.size(); ++line)
    {
      const double tap = mLate[line].Read();
      wet[0] += kLeftOutputSign[line] * tap;
      wet[1] += kRightOutputSign[line] * tap;

      // This normalized one-pole filter cannot gain energy when damping changes.
      const double combined = mCurrent.tapWeight * tap + mCurrent.stateWeight * mDampedState[line];
      mDampedState[line] = Quiet(mCurrent.stateWeight * combined);
      feedback[line] = mCurrent.feedback[line] * mCurrent.tapWeight * combined;
    }

    MixFeedback(feedback);
    for (std::size_t line = 0; line < mLate.size(); ++line)
    {
      const double injected = kInputSign[line] * input[line % input.size()];
      mLate[line].Push(Quiet(injected + kMatrixScale * feedback[line]));
    }

    wet = {kMatrixScale * wet[0], kMatrixScale * wet[1]};
    if (mType == Type::Shimmer)
      AddShimmer(highpassed, wet);
    else if (mType == Type::Room || mType == Type::Hall)
      AddReflections(highpassed, wet);
    return {typeLevel * wet[0], typeLevel * wet[1]};
  }

private:
  static constexpr std::size_t kLineCount = 8;
  static constexpr double kMatrixScale = 0.3535533905932738; // 1 / sqrt(8)
  static constexpr std::array kGrainSeconds{0.053, 0.072};
  static constexpr std::array kShimmerTapSeconds{
    std::array{0.119, 0.157, 0.191}, std::array{0.131, 0.173, 0.207}
  };
  static constexpr std::array kInputSign{1.0, 1.0, -1.0, 1.0, 1.0, -1.0, 1.0, 1.0};
  static constexpr std::array kLeftOutputSign{1.0, 1.0, 1.0, 1.0, -1.0, -1.0, -1.0, -1.0};
  static constexpr std::array kRightOutputSign{1.0, -1.0, -1.0, 1.0, -1.0, 1.0, 1.0, -1.0};

  struct Reflection
  {
    double seconds;
    double same;
    double opposite;
  };

  using Reflections = std::array<Reflection, 4>;

  struct Space
  {
    std::array<std::array<double, 3>, 2> diffuserSeconds;
    std::array<double, kLineCount> lateSeconds;
    double diffusion;
    std::array<Reflections, 2> reflections{};
  };

  static constexpr std::array kSpaces{
    Space{{{{0.0031, 0.0077, 0.0116}, {0.0047, 0.0089, 0.0131}}},
          {0.0296, 0.0367, 0.0421, 0.0489, 0.0557, 0.0623, 0.0691, 0.0757}, 0.61},
    Space{{{{0.0023, 0.0041, 0.0068}, {0.0017, 0.0049, 0.0073}}},
          {0.0109, 0.0136, 0.0173, 0.0201, 0.0233, 0.0269, 0.0307, 0.0349}, 0.54,
          {Reflections{{{0.0069, 0.16, 0.04}, {0.0113, -0.07, 0.11},
                        {0.0157, 0.08, -0.05}, {0.0203, 0.05, 0.06}}},
           Reflections{{{0.0083, 0.15, 0.05}, {0.0131, -0.06, 0.10},
                        {0.0167, 0.07, -0.05}, {0.0229, 0.04, 0.05}}}}},
    Space{{{{0.0061, 0.0107, 0.0167}, {0.0073, 0.0121, 0.0193}}},
          {0.0443, 0.0539, 0.0637, 0.0727, 0.0839, 0.0937, 0.1051, 0.1171}, 0.69,
          {Reflections{{{0.0217, 0.10, 0.03}, {0.0311, -0.05, 0.06},
                        {0.0431, 0.04, -0.03}, {0.0487, 0.03, 0.03}}},
           Reflections{{{0.0247, 0.09, 0.02}, {0.0341, -0.04, 0.05},
                        {0.0469, 0.05, -0.02}, {0.0529, 0.02, 0.03}}}}},
    Space{{{{0.0059, 0.0097, 0.0153}, {0.0067, 0.0119, 0.0169}}},
          {0.0377, 0.0451, 0.0527, 0.0613, 0.0709, 0.0793, 0.0911, 0.1033}, 0.68}
  };

  struct Delay
  {
    std::vector<double> samples;
    std::size_t length = 0;
    std::size_t position = 0;
    std::size_t valid = 0;

    void Prepare(std::size_t frames) { samples.resize(frames); }

    void SetLength(std::size_t frames) noexcept
    {
      length = frames;
      position = 0;
      valid = 0;
    }

    void Invalidate() noexcept { valid = 0; }

    double Read() const noexcept { return valid == length ? samples[position] : 0.0; }

    double Read(std::size_t frames) const noexcept
    {
      if (valid < frames)
        return 0.0;
      const auto index = position >= frames ? position - frames : position + length - frames;
      return samples[index];
    }

    void Push(double value) noexcept
    {
      samples[position] = value;
      if (++position == length)
        position = 0;
      if (valid < length)
        ++valid;
    }
  };

  struct HighpassState
  {
    double previousInput = 0.0;
    double previousOutput = 0.0;
  };

  // Two overlapping grains read the loop at twice the input speed. Their
  // complementary Hann weights soften the splice without lookahead.
  struct OctaveUp
  {
    void Prepare(double sampleRate, std::size_t grainFrames)
    {
      // An odd half-length alternates the input parity of adjacent grains.
      // Repeated reads of each input sample then have weights that sum to one.
      const std::size_t frames = grainFrames / 4 * 4 + 2;
      history.Prepare(frames);
      history.SetLength(frames);
      window.resize(frames);
      for (std::size_t i = 0; i < frames / 2; ++i)
      {
        window[i] = 0.5 - 0.5 * std::cos(2.0 * std::numbers::pi * i / frames);
        window[i + frames / 2] = 1.0 - window[i];
      }
      highpassPole = std::exp(-2.0 * std::numbers::pi * 70.0 / sampleRate);
      lowpassPole = std::exp(-2.0 * std::numbers::pi * std::min(5200.0, 0.11 * sampleRate) / sampleRate);
    }

    void Invalidate() noexcept
    {
      history.Invalidate();
      phase = 0;
      highpass = {};
      lowpass.fill(0.0);
    }

    double Process(double input) noexcept
    {
      const double filtered = Quiet(input - highpass.previousInput + highpassPole * highpass.previousOutput);
      highpass = {input, filtered};
      double bandLimited = filtered;
      for (auto& state : lowpass)
        bandLimited = state = Quiet(std::lerp(bandLimited, state, lowpassPole));

      const auto frames = window.size();
      const auto half = frames / 2;
      const auto opposite = phase < half ? phase + half : phase - half;
      const double shifted = window[phase] * history.Read(frames - phase) +
                             window[opposite] * history.Read(frames - opposite);
      history.Push(bandLimited);
      if (++phase == frames)
        phase = 0;
      return shifted;
    }

    Delay history;
    std::vector<double> window;
    std::size_t phase = 0;
    HighpassState highpass;
    double highpassPole = 0.0;
    double lowpassPole = 0.0;
    std::array<double, 4> lowpass{};
  };

  struct ShimmerTail
  {
    void Prepare(double sampleRate, std::size_t grainFrames, const std::array<std::size_t, 3>& taps)
    {
      pitch.Prepare(sampleRate, grainFrames);
      tapFrames = taps;
      delay.Prepare(taps.back());
      delay.SetLength(taps.back());
    }

    void Invalidate() noexcept
    {
      pitch.Invalidate();
      delay.Invalidate();
    }

    double Process(double lateReverb) noexcept
    {
      const double spread = 0.50 * delay.Read(tapFrames[0]) - 0.27 * delay.Read(tapFrames[1]) +
                            0.23 * delay.Read(tapFrames[2]);
      // The short taps and low recirculation keep the octave diffuse and bounded.
      const double source = std::clamp(lateReverb + 0.10 * spread, -8.0, 8.0);
      delay.Push(pitch.Process(source));
      return spread;
    }

    OctaveUp pitch;
    Delay delay;
    std::array<std::size_t, 3> tapFrames{};
  };

  struct Coefficients
  {
    std::array<double, kLineCount> feedback{};
    double tapWeight = 0.0;
    double stateWeight = 0.0;
    double drive = 0.0;
  };

  static double Decay(double seconds) noexcept
  {
    return std::isfinite(seconds) ? std::clamp(seconds, kMinDecaySeconds, kMaxDecaySeconds) : 2.4;
  }

  static double Damping(double percent) noexcept
  {
    return std::isfinite(percent) ? std::clamp(percent, 0.0, kMaxDampingPercent) : 45.0;
  }

  static double Quiet(double sample) noexcept
  {
    return std::isfinite(sample) && std::abs(sample) >= 1.0e-24 ? sample : 0.0;
  }

  static Type ValidType(Type type) noexcept
  {
    return type == Type::Room || type == Type::Hall || type == Type::Shimmer ? type : Type::Diffuse;
  }

  std::size_t Frames(double seconds) const noexcept
  {
    return std::max<std::size_t>(1, static_cast<std::size_t>(std::round(seconds * mSampleRate)));
  }

  Coefficients CoefficientsFor(double decay, double dampingPercent) const noexcept
  {
    Coefficients result;
    double feedbackEnergy = 0.0;
    for (std::size_t line = 0; line < mLate.size(); ++line)
    {
      // Each line falls by 60 dB after one decay time at zero damping.
      const double delaySeconds = static_cast<double>(mLate[line].length) / mSampleRate;
      const double gain = std::pow(0.001, delaySeconds / decay);
      result.feedback[line] = gain;
      feedbackEnergy += gain * gain;
    }

    const double damping = dampingPercent / kMaxDampingPercent;
    const double brightest = std::min(18000.0, mSampleRate * 0.49);
    const double darkest = std::min(700.0, brightest);
    const double cutoff = brightest * std::pow(darkest / brightest, damping);
    const double poleScale = -2.0 * std::numbers::pi / mSampleRate;
    const double pole = std::max(0.0, std::exp(poleScale * cutoff) -
                                         (1.0 - damping) * std::exp(poleScale * brightest));
    result.tapWeight = std::sqrt(1.0 - pole);
    result.stateWeight = std::sqrt(pole);

    // Keep the wet level steadier as longer decays accumulate more energy.
    result.drive = 0.65 * std::sqrt(1.0 - feedbackEnergy / static_cast<double>(mLate.size()));
    return result;
  }

  void AdvanceCoefficients() noexcept
  {
    if (mRampRemaining == 0)
      return;
    if (--mRampRemaining == 0)
    {
      mCurrent = mTarget;
      return;
    }

    for (std::size_t line = 0; line < mLate.size(); ++line)
      mCurrent.feedback[line] += mStep.feedback[line];
    mCurrent.tapWeight += mStep.tapWeight;
    mCurrent.stateWeight += mStep.stateWeight;
    mCurrent.drive += mStep.drive;
  }

  void SetType(Type type) noexcept
  {
    mType = type;
    const auto& space = kSpaces[static_cast<std::size_t>(type)];
    mDiffuserGain = space.diffusion;
    for (std::size_t channel = 0; channel < mDiffusers.size(); ++channel)
    {
      for (std::size_t stage = 0; stage < mDiffusers[channel].size(); ++stage)
        mDiffusers[channel][stage].SetLength(Frames(space.diffuserSeconds[channel][stage]));
      for (std::size_t tap = 0; tap < mReflectionFrames[channel].size(); ++tap)
        mReflectionFrames[channel][tap] = Frames(space.reflections[channel][tap].seconds);
    }
    for (std::size_t line = 0; line < mLate.size(); ++line)
      mLate[line].SetLength(Frames(space.lateSeconds[line]));

    Invalidate();
    mCurrent = mTarget = CoefficientsFor(mDecay, mDamping);
    mRampRemaining = 0;
  }

  double Highpass(std::size_t channel, double sample) noexcept
  {
    if (!std::isfinite(sample))
      sample = 0.0;
    auto& highpass = mInputState[channel];
    const double signal = Quiet(sample - highpass.previousInput + mHighpassPole * highpass.previousOutput);
    highpass = {sample, signal};
    return signal;
  }

  double Diffuse(std::size_t channel, double signal) noexcept
  {
    for (auto& delay : mDiffusers[channel])
    {
      const double filtered = delay.Read() - mDiffuserGain * signal;
      delay.Push(Quiet(signal + mDiffuserGain * filtered));
      signal = filtered;
    }
    return signal;
  }

  void AddReflections(const std::array<double, 2>& input, std::array<double, 2>& wet) noexcept
  {
    const auto& reflections = kSpaces[static_cast<std::size_t>(mType)].reflections;
    for (std::size_t channel = 0; channel < wet.size(); ++channel)
      for (std::size_t i = 0; i < reflections[channel].size(); ++i)
      {
        const auto frames = mReflectionFrames[channel][i];
        const auto& tap = reflections[channel][i];
        wet[channel] += tap.same * mEarly[channel].Read(frames) +
                        tap.opposite * mEarly[1 - channel].Read(frames);
      }
    for (std::size_t channel = 0; channel < input.size(); ++channel)
      mEarly[channel].Push(input[channel]);
  }

  void AddShimmer(const std::array<double, 2>& input, std::array<double, 2>& wet) noexcept
  {
    // Keep the ordinary reverb intact and tuck just the octave tail under active input.
    constexpr double detectorCeiling = 0.08; // Keep recovery consistent for louder notes.
    constexpr double activityFloor = 0.0008;
    constexpr double fullActivity = 0.018;
    constexpr double activeGain = 0.10;
    constexpr double tailGain = 0.55;
    const double inputPeak = std::min(detectorCeiling, std::max(std::abs(input[0]), std::abs(input[1])));
    mShimmerInputPeak = std::max(inputPeak, Quiet(mShimmerInputPeak * mShimmerRelease));
    const double activity = std::clamp((mShimmerInputPeak - activityFloor) / (fullActivity - activityFloor), 0.0, 1.0);
    const double target = std::lerp(1.0, activeGain, activity);
    mShimmerGain = std::lerp(target, mShimmerGain, mShimmerSmoothing);
    for (std::size_t channel = 0; channel < wet.size(); ++channel)
      wet[channel] += tailGain * mShimmerGain * mShimmer[channel].Process(wet[channel]);
  }

  static void MixFeedback(std::array<double, kLineCount>& feedback) noexcept
  {
    // Walsh-Hadamard butterflies, normalized by kMatrixScale when writing the lines.
    for (std::size_t stride = 1; stride < feedback.size(); stride *= 2)
      for (std::size_t block = 0; block < feedback.size(); block += 2 * stride)
        for (std::size_t i = block; i < block + stride; ++i)
        {
          const double a = feedback[i];
          const double b = feedback[i + stride];
          feedback[i] = a + b;
          feedback[i + stride] = a - b;
        }
  }

  std::array<std::array<Delay, 3>, 2> mDiffusers;
  std::array<Delay, kLineCount> mLate;
  std::array<Delay, 2> mEarly;
  std::array<ShimmerTail, 2> mShimmer;
  std::array<std::array<std::size_t, 4>, 2> mReflectionFrames{};
  std::array<HighpassState, 2> mInputState{};
  std::array<double, kLineCount> mDampedState{};
  Coefficients mCurrent;
  Coefficients mTarget;
  Coefficients mStep;
  double mSampleRate = 48000.0;
  double mHighpassPole = 0.0;
  double mShimmerRelease = 0.0;
  double mShimmerSmoothing = 0.0;
  double mShimmerInputPeak = 0.0;
  double mShimmerGain = 1.0;
  double mDiffuserGain = 0.61;
  double mDecay = 2.4;
  double mDamping = 45.0;
  int mRampFrames = 1;
  int mTypeRampFrames = 1;
  int mRampRemaining = 0;
  LinearRamp mTypeLevel;
  Type mType = Type::Diffuse;
  Type mRequestedType = Type::Diffuse;
  bool mReady = false;
};
} // namespace diffusion
