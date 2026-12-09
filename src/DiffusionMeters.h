#pragma once

#include "DiffusionEditor.h"
#include "DiffusionTheme.h"
#include "IControl.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>

namespace diffusion
{
namespace detail
{
class DelayStereoImage final : public iplug::igraphics::IControl
{
public:
  DelayStereoImage(const iplug::igraphics::IRECT& bounds, const DelayStereoMeter& meter)
    : IControl(bounds), mMeter(meter)
  {
    SetIgnoreMouse(true);
  }

  void OnInit() override
  {
    SetAnimation([](IControl* control) { static_cast<DelayStereoImage*>(control)->Refresh(); });
  }

  bool IsDirty() override { return mDirty; }

  void Draw(iplug::igraphics::IGraphics& graphics) override
  {
    const auto& bounds = GetRECT();
    const auto channel = bounds.GetReducedFromTop(13.f).GetFromTop(10.f);
    const float left = channel.L + 4.f;
    const float right = channel.R - 4.f;
    const float y = channel.MH();
    graphics.FillRoundRect(theme::kRecessed, channel, 2.f);

    constexpr std::array labels{"L", "C", "R"};
    const auto label = theme::Text(theme::kMeterLabelSize, theme::kSubdued, iplug::igraphics::EAlign::Center);
    for (int tick = 0; tick < static_cast<int>(labels.size()); ++tick)
    {
      const float x = std::lerp(left, right, tick * 0.5f);
      graphics.DrawText(label, labels[tick], {x - 5.f, bounds.T, x + 5.f, bounds.T + 12.f});
      graphics.DrawVerticalLine(theme::kDisabled, x, y - 2.f, y + 2.f);
    }

    if (mPosition.center >= 0)
    {
      const auto xAt = [&](int position) { return std::lerp(left, right, position / static_cast<float>(kSteps)); };
      const float center = xAt(mPosition.center);
      if (mPosition.spread > 0)
        graphics.DrawLine(theme::kDelay, xAt(mPosition.center - mPosition.spread), y,
                          xAt(mPosition.center + mPosition.spread), y, nullptr, 2.f);
      graphics.FillCircle(theme::kDelay, center, y, 2.25f);
    }
  }

private:
  using Clock = std::chrono::steady_clock;
  static constexpr int kSteps = 128;

  struct Position
  {
    int center = -1;
    int spread = 0;
    bool operator==(const Position&) const = default;
  };

  Position Measure() const
  {
    const float left = mMeter.leftPeak.load(std::memory_order_relaxed);
    const float right = mMeter.rightPeak.load(std::memory_order_relaxed);
    const float peaks = left + right;
    if (!(peaks > 1.e-5f) || !std::isfinite(peaks))
      return {};

    const float mid = mMeter.midRms.load(std::memory_order_relaxed);
    const float side = mMeter.sideRms.load(std::memory_order_relaxed);
    const float midEnergy = mid * mid;
    const float sideEnergy = side * side;
    const float energy = midEnergy + sideEnergy;
    const float center = std::clamp(right / peaks, 0.f, 1.f);
    // At a hard-panned position there is no width to draw outside the channel.
    const float spread = energy > 0.f && std::isfinite(energy) ? std::min({sideEnergy / energy, center, 1.f - center}) : 0.f;
    return {static_cast<int>(std::lround(center * kSteps)), static_cast<int>(std::lround(spread * kSteps))};
  }

  void Refresh()
  {
    const auto now = Clock::now();
    if (now < mNextRefresh)
      return;
    mNextRefresh = now + std::chrono::milliseconds(33);

    const Position next = Measure();
    if (next != mPosition)
    {
      mPosition = next;
      SetDirty(false);
    }
  }

  const DelayStereoMeter& mMeter;
  Clock::time_point mNextRefresh{};
  Position mPosition;
};

class PeakMeters final : public iplug::igraphics::IControl
{
public:
  PeakMeters(const iplug::igraphics::IRECT& bounds, const std::atomic<float>& input,
             const std::atomic<float>& output)
    : IControl(bounds), mInput(input), mOutput(output)
  {
    SetIgnoreMouse(true);
  }

  void OnInit() override
  {
    SetAnimation([](IControl* control) { static_cast<PeakMeters*>(control)->Refresh(); });
  }

  bool IsDirty() override { return mDirty; }

  void Draw(iplug::igraphics::IGraphics& graphics) override
  {
    const IRECT& bounds = GetRECT();
    DrawScale(graphics, bounds.GetFromTop(kScaleHeight));
    const IRECT rows = bounds.GetReducedFromTop(kScaleHeight).GetReducedFromBottom(4.f);
    DrawRow(graphics, rows.GetFromTop(rows.H() * 0.5f), "Input", mInputLevel);
    DrawRow(graphics, rows.GetFromBottom(rows.H() * 0.5f), "Output", mOutputLevel);
  }

private:
  using Clock = std::chrono::steady_clock;
  using EAlign = iplug::igraphics::EAlign;
  using IColor = iplug::igraphics::IColor;
  using IGraphics = iplug::igraphics::IGraphics;
  using IRECT = iplug::igraphics::IRECT;

  static constexpr float kScaleHeight = 18.f;
  static constexpr float kLabelWidth = 42.f;
  static constexpr float kValueWidth = 44.f;
  static constexpr float kValueGap = 8.f;
  static constexpr int kSilence = -1600;
  static constexpr float kFloorDb = -60.f;
  static constexpr float kNormalDb = -30.f;
  static constexpr float kHighDb = -6.f;

  struct Level
  {
    int tenthsDb = kSilence;
    bool clipping = false;
    bool operator==(const Level&) const = default;
  };

  static Level Measure(float peak)
  {
    if (!std::isfinite(peak) || peak <= 0.f)
      return {};
    const int tenths = static_cast<int>(std::lround(200.f * std::log10(peak)));
    return {std::max(kSilence + 1, tenths), peak >= 1.f};
  }

  void Refresh()
  {
    const auto now = Clock::now();
    if (now < mNextRefresh)
      return;
    mNextRefresh = now + std::chrono::milliseconds(33);

    const Level input = Measure(mInput.load(std::memory_order_relaxed));
    const Level output = Measure(mOutput.load(std::memory_order_relaxed));
    if (input != mInputLevel || output != mOutputLevel)
    {
      mInputLevel = input;
      mOutputLevel = output;
      SetDirty(false);
    }
  }

  static IRECT Track(const IRECT& row)
  {
    return {row.L + kLabelWidth, row.MH() - 3.f, row.R - kValueWidth - kValueGap, row.MH() + 3.f};
  }

  static float LevelX(const IRECT& track, float db)
  {
    const float fraction = std::clamp((db - kFloorDb) / -kFloorDb, 0.f, 1.f);
    return track.L + track.W() * fraction;
  }

  static void DrawScale(IGraphics& graphics, const IRECT& row)
  {
    const IRECT track = Track(row);
    const IRECT labels = row.GetFromTop(13.f);
    graphics.DrawText(theme::Text(theme::kMeterLabelSize, theme::kSubdued), "dBFS", labels.GetFromLeft(kLabelWidth));

    struct Tick { float db; const char* text; };
    constexpr std::array<Tick, 5> ticks{{
      {-60.f, "\xE2\x88\x92" "60"}, {-36.f, "\xE2\x88\x92" "36"},
      {-18.f, "\xE2\x88\x92" "18"}, {-6.f, "\xE2\x88\x92" "6"}, {0.f, "0"}
    }};

    const auto label = theme::Text(theme::kMeterLabelSize, theme::kSubdued, EAlign::Center);
    for (const auto& tick : ticks)
    {
      const float x = LevelX(track, tick.db);
      graphics.DrawText(label, tick.text, {x - 12.f, labels.T, x + 12.f, labels.B});
      graphics.DrawVerticalLine(theme::kSubdued, x, labels.B + 1.f, row.B - 1.f);
    }
  }

  static void FillBand(IGraphics& graphics, const IRECT& track, float fill, float start, float end,
                       const IColor& color)
  {
    if (fill > start)
      graphics.FillRect(color, {start, track.T + 1.f, std::min(fill, end), track.B - 1.f});
  }

  static void DrawRow(IGraphics& graphics, const IRECT& row, const char* label, const Level& level)
  {
    const IRECT track = Track(row);
    graphics.DrawText(theme::Text(theme::kMeterLabelSize, theme::kSecondary), label, row.GetFromLeft(kLabelWidth));
    graphics.FillRect(theme::kRecessed, track);

    const float fill = LevelX(track, static_cast<float>(level.tenthsDb) * 0.1f);
    const float normal = LevelX(track, kNormalDb);
    const float high = LevelX(track, kHighDb);
    FillBand(graphics, track, fill, track.L, normal, theme::kMeterLow);
    FillBand(graphics, track, fill, normal, high, theme::kMeterNormal);
    FillBand(graphics, track, fill, high, track.R, theme::kMeterHigh);
    if (level.clipping)
      graphics.FillRect(theme::kMeterClip, track.GetFromRight(3.f));

    char value[24] = "\xE2\x88\x92\xE2\x88\x9E";
    if (level.tenthsDb != kSilence)
    {
      const char* sign = level.tenthsDb < 0 ? "\xE2\x88\x92" : (level.tenthsDb > 0 ? "+" : "");
      std::snprintf(value, sizeof(value), "%s%.1f", sign, std::abs(level.tenthsDb) / 10.0);
    }
    const IColor& color = level.clipping ? theme::kMeterClip : level.tenthsDb == kSilence ? theme::kSubdued : theme::kText;
    graphics.DrawText(theme::ValueText(11.f, color, EAlign::Far), value, row.GetFromRight(kValueWidth));
  }

  const std::atomic<float>& mInput;
  const std::atomic<float>& mOutput;
  Clock::time_point mNextRefresh{};
  Level mInputLevel;
  Level mOutputLevel;
};
} // namespace detail

inline void AddDelayStereoImage(iplug::igraphics::IGraphics& graphics, const iplug::igraphics::IRECT& bounds,
                                const DelayStereoMeter& meter)
{
  graphics.AttachControl(new detail::DelayStereoImage(bounds, meter));
}

inline void AddPeakMeters(iplug::igraphics::IGraphics& graphics, const iplug::igraphics::IRECT& bounds,
                          const std::atomic<float>& inputPeak, const std::atomic<float>& outputPeak)
{
  graphics.AttachControl(new detail::PeakMeters(bounds, inputPeak, outputPeak));
}
} // namespace diffusion
