#pragma once

#include "DelayLine.h"
#include "LinearRamp.h"
#include "Reverb.h"

#include <algorithm>
#include <cmath>

namespace diffusion
{
class EffectProcessor
{
public:
  using Stereo = DelayLine::Stereo;

  enum class Route { DelayToReverb, ReverbToDelay, Parallel };

  static constexpr double kMinOutputDb = -24.0;
  static constexpr double kMaxOutputDb = 12.0;

  struct Parameters
  {
    DelayLine::Parameters delay{250.0, 0.0, 100.0};
    double decaySeconds = 2.4;
    double dampingPercent = 45.0;
    double reverbAmountPercent = 0.0;
    bool delayEnabled = true;
    bool reverbEnabled = true;
    Route route = Route::DelayToReverb;
    double balancePercent = 50.0;
    double mixPercent = 50.0;
    double outputDb = 0.0;
    bool bypass = false;
    bool legacyBlend = false;
    Reverb::Type reverbType = Reverb::Type::Diffuse;
  };

  void Reset(double sampleRate, const Parameters& parameters)
  {
    mReady = false;
    if (!std::isfinite(sampleRate) || sampleRate < 1000.0 || sampleRate > 768000.0)
      sampleRate = 48000.0;
    mDelay.Reset(sampleRate, parameters.delay);
    mReverb.Reset(sampleRate, parameters.decaySeconds, parameters.dampingPercent, parameters.reverbType);
    mRampFrames = std::max(1, static_cast<int>(std::round(0.025 * sampleRate)));
    mDelayGate.Reset(parameters.delayEnabled);
    mReverbGate.Reset(parameters.reverbEnabled);
    mReverbAmount.Reset(Unit(parameters.reverbAmountPercent, 0.0));
    mBalance.Reset(Unit(parameters.balancePercent, 0.5));
    mMix.Reset(Unit(parameters.mixPercent, 0.5));
    mOutputGain.Reset(OutputGain(parameters.outputDb));
    mBypass.Reset(parameters.bypass ? 1.0 : 0.0);
    mRoute = mRequestedRoute = ValidRoute(parameters.route);
    mLegacyBlend = mRequestedLegacyBlend = LegacyBlend(parameters, mRoute);
    mLegacyParallel.Reset(mRoute == Route::Parallel ? 1.0 : 0.0);
    mRouteGain.Reset(1.0);
    mReady = true;
  }

  void SetParameters(const Parameters& parameters) noexcept
  {
    if (!mReady)
      return;

    mDelay.SetParameters(parameters.delay);
    mReverb.SetParameters(parameters.decaySeconds, parameters.dampingPercent, parameters.reverbType);
    mDelayGate.SetEnabled(parameters.delayEnabled, mRampFrames);
    mReverbGate.SetEnabled(parameters.reverbEnabled, mRampFrames);
    mReverbAmount.SetTarget(Unit(parameters.reverbAmountPercent, 0.0), mRampFrames);
    mBalance.SetTarget(Unit(parameters.balancePercent, 0.5), mRampFrames);
    mMix.SetTarget(Unit(parameters.mixPercent, 0.5), mRampFrames);
    mOutputGain.SetTarget(OutputGain(parameters.outputDb), mRampFrames);
    mBypass.SetTarget(parameters.bypass ? 1.0 : 0.0, mRampFrames);
    mRequestedRoute = ValidRoute(parameters.route);
    mRequestedLegacyBlend = LegacyBlend(parameters, mRequestedRoute);
    if (mLegacyBlend && mRequestedLegacyBlend)
      mLegacyParallel.SetTarget(mRequestedRoute == Route::Parallel ? 1.0 : 0.0, mRampFrames);
    mRouteGain.SetTarget(RouteChanging() ? 0.0 : 1.0, mRampFrames);
  }

  Stereo ProcessFrame(const Stereo& input, bool mono, Stereo* delayReturn = nullptr) noexcept
  {
    const Stereo dry{Finite(input[0]), Finite(input[1])};
    if (!mReady)
      return dry;

    const double routeGain = mRouteGain.Advance();
    // At zero gain we can switch graph order without overlapping serial routes.
    if (routeGain == 0.0 && RouteChanging())
    {
      mDelay.Invalidate();
      mReverb.Invalidate();
      mRoute = mRequestedRoute;
      mLegacyBlend = mRequestedLegacyBlend;
      mLegacyParallel.Reset(mRoute == Route::Parallel ? 1.0 : 0.0);
      mRouteGain.SetTarget(1.0, mRampFrames);
    }

    const double delayGate = mDelayGate.Advance(mDelay, mRampFrames);
    const double reverbGate = mReverbGate.Advance(mReverb, mRampFrames);
    const double reverbAmount = reverbGate * mReverbAmount.Advance();
    const double balance = mBalance.Advance();
    const RoutingGains gains{routeGain, delayGate, reverbGate, reverbAmount, balance, delayReturn};
    const Stereo wet = mLegacyBlend ? LegacyRoute(dry, mono, gains) : WetRoute(dry, mono, gains);

    const double mix = mMix.Advance();
    const double outputGain = mOutputGain.Advance();
    const double bypass = mBypass.Advance();
    const Stereo mixed = Blend(dry, Scale(wet, routeGain), mix);
    const Stereo trimmed{Finite(mixed[0] * outputGain), Finite(mixed[1] * outputGain)};
    return Blend(trimmed, dry, bypass);
  }

private:
  struct RoutingGains
  {
    double route;
    double delayGate;
    double reverbGate;
    double reverbAmount;
    double balance;
    Stereo* delayReturn;
  };

  struct ModuleGate
  {
    void Reset(bool enabled) noexcept
    {
      wanted = enabled;
      gain.Reset(enabled ? 1.0 : 0.0);
    }

    void SetEnabled(bool enabled, int frames) noexcept
    {
      wanted = enabled;
      if (!enabled)
        gain.SetTarget(0.0, frames);
      else if (gain.Target() != 0.0 || gain.Value() == 0.0)
        gain.SetTarget(1.0, frames);
    }

    template <typename Engine>
    double Advance(Engine& engine, int frames) noexcept
    {
      const double previous = gain.Value();
      const double current = gain.Advance();
      if (current == 0.0 && previous != 0.0)
      {
        engine.Invalidate();
        // A quick re-enable still discards the old history before fading back in.
        if (wanted)
          gain.SetTarget(1.0, frames);
      }
      return current;
    }

    LinearRamp gain;
    bool wanted = true;
  };

  static double Finite(double value) noexcept { return std::isfinite(value) ? value : 0.0; }

  static double Unit(double percent, double fallback) noexcept
  {
    return std::isfinite(percent) ? std::clamp(percent, 0.0, 100.0) / 100.0 : fallback;
  }

  static double OutputGain(double db) noexcept
  {
    return std::pow(10.0, std::clamp(Finite(db), kMinOutputDb, kMaxOutputDb) / 20.0);
  }

  static Stereo Scale(const Stereo& signal, double gain) noexcept
  {
    if (gain == 0.0)
      return {};
    return {gain * signal[0], gain * signal[1]};
  }

  static Stereo Blend(const Stereo& from, const Stereo& to, double amount) noexcept
  {
    if (amount == 0.0)
      return from;
    if (amount == 1.0)
      return to;
    return {std::lerp(from[0], to[0], amount), std::lerp(from[1], to[1], amount)};
  }

  static Route ValidRoute(Route route) noexcept
  {
    return route == Route::ReverbToDelay || route == Route::Parallel ? route : Route::DelayToReverb;
  }

  static bool LegacyBlend(const Parameters& parameters, Route route) noexcept
  {
    return parameters.legacyBlend && route != Route::ReverbToDelay;
  }

  bool RouteChanging() const noexcept
  {
    return mLegacyBlend != mRequestedLegacyBlend || (!mLegacyBlend && mRoute != mRequestedRoute);
  }

  DelayLine::Frame DelayFrame(const Stereo& input, const RoutingGains& gains, bool mono) noexcept
  {
    // Ramp freshly captured audio too, so no abrupt edge emerges one delay later.
    auto frame = mDelay.ProcessFrame(Scale(input, gains.delayGate * gains.route), mono);
    frame.mix *= gains.delayGate;
    if (gains.delayReturn)
      *gains.delayReturn = Scale(frame.wet, frame.mix * gains.route);
    return frame;
  }

  Stereo ReverbFrame(const Stereo& input, const RoutingGains& gains, bool mono) noexcept
  {
    const Stereo source = Scale(input, gains.reverbGate * gains.route);
    const Stereo wet = mReverb.ProcessFrame(source[0], source[1]);
    if (!mono)
      return wet;
    const double folded = 0.5 * (wet[0] + wet[1]);
    return {folded, folded};
  }

  static Stereo WetSum(const Stereo& echo, double echoGain, const Stereo& space, double spaceGain) noexcept
  {
    const Stereo delay = Scale(echo, echoGain);
    const Stereo reverb = Scale(space, spaceGain);
    return {delay[0] + reverb[0], delay[1] + reverb[1]};
  }

  Stereo WetRoute(const Stereo& dry, bool mono, const RoutingGains& gains) noexcept
  {
    const double r = gains.reverbAmount;
    switch (mRoute)
    {
      case Route::ReverbToDelay:
      {
        const Stereo space = ReverbFrame(dry, gains, mono);
        const auto [echo, d] = DelayFrame(Blend(dry, space, r), gains, mono);
        return WetSum(echo, d, space, r * (1.0 - d));
      }
      case Route::Parallel:
      {
        const auto [echo, d] = DelayFrame(dry, gains, mono);
        const Stereo space = ReverbFrame(dry, gains, mono);
        return WetSum(echo, (1.0 - gains.balance) * d, space, gains.balance * r);
      }
      case Route::DelayToReverb:
      default:
      {
        const auto [echo, d] = DelayFrame(dry, gains, mono);
        const Stereo space = ReverbFrame(Blend(dry, echo, d), gains, mono);
        return WetSum(echo, d * (1.0 - r), space, r);
      }
    }
  }

  Stereo LegacyRoute(const Stereo& dry, bool mono, const RoutingGains& gains) noexcept
  {
    const auto [echo, d] = DelayFrame(dry, gains, mono);
    const Stereo delayOut = Blend(dry, echo, d);
    const double parallel = mLegacyParallel.Advance();
    const Stereo space = ReverbFrame(Blend(delayOut, dry, parallel), gains, mono);
    const double r = gains.reverbAmount;
    if (r == 0.0)
      return delayOut;

    // Preserve the saved 0.2 blend, which had dry gain inside the old router.
    const double dryWeight = (1.0 - d) * (1.0 - r);
    const double delayWeight = d * (1.0 - r * (1.0 - 0.5 * parallel));
    const double reverbWeight = r * (1.0 - 0.5 * parallel * d);
    return {dryWeight * dry[0] + delayWeight * echo[0] + reverbWeight * space[0],
            dryWeight * dry[1] + delayWeight * echo[1] + reverbWeight * space[1]};
  }

  DelayLine mDelay;
  Reverb mReverb;
  ModuleGate mDelayGate;
  ModuleGate mReverbGate;
  LinearRamp mReverbAmount;
  LinearRamp mBalance;
  LinearRamp mMix;
  LinearRamp mOutputGain;
  LinearRamp mBypass;
  LinearRamp mRouteGain;
  LinearRamp mLegacyParallel;
  int mRampFrames = 1;
  Route mRoute = Route::DelayToReverb;
  Route mRequestedRoute = Route::DelayToReverb;
  bool mLegacyBlend = false;
  bool mRequestedLegacyBlend = false;
  bool mReady = false;
};
} // namespace diffusion
