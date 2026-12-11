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
    const auto field = GetRECT().GetCentredInside(std::min(GetRECT().W(), GetRECT().H()));
    graphics.FillRoundRect(theme::kRecessed, field, 2.f);
    const auto plot = field.GetPadded(-4.f);
    graphics.DrawVerticalLine(theme::kDivider, plot.MW(), plot.T, plot.B);
    graphics.DrawHorizontalLine(theme::kDivider, plot.MH(), plot.L, plot.R);

    float peak = 0.0625f;
    for (const auto& dot : mTrail)
      if (dot.hasPoint())
        peak = std::max({peak, std::abs(dot.point.side), std::abs(dot.point.mid)});

    const float scale = plot.W() * 0.5f / peak;
    for (const auto& dot : mTrail)
    {
      if (!dot.hasPoint())
        continue;
      const auto fadeAge = std::max(Clock::duration::zero(), mDrawTime - dot.time - kHold);
      const float opacity = 1.f - Seconds(fadeAge).count() / Seconds(kFade).count();
      auto color = theme::kDelay;
      color.A = static_cast<int>(255.f * std::clamp(opacity, 0.f, 1.f));
      graphics.FillCircle(color, plot.MW() + dot.point.side * scale, plot.MH() - dot.point.mid * scale, 1.5f);
    }
  }

private:
  using Clock = std::chrono::steady_clock;
  using Seconds = std::chrono::duration<float>;
  static constexpr auto kHold = std::chrono::milliseconds(330);
  static constexpr auto kFade = std::chrono::milliseconds(330);

  struct Dot
  {
    DelayStereoMeter::Point point{};
    Clock::time_point time{};
    bool hasPoint() const { return time != Clock::time_point{}; }
  };

  void Refresh()
  {
    const auto now = Clock::now();
    if (now < mNextRefresh)
      return;
    mNextRefresh = now + std::chrono::milliseconds(33);
    mDrawTime = now;

    bool repaint = false;
    const auto latest = mMeter.Latest();
    const auto reset = mMeter.ResetSequence();
    if (reset != mSeenReset)
    {
      mTrail.fill({});
      mSeenReset = mReadSequence = reset;
      repaint = true;
    }

    constexpr auto capacity = DelayStereoMeter::kCapacity;
    const auto firstRecent = latest >= capacity ? latest - capacity + 1 : 1;
    for (auto sequence = std::max(mReadSequence + 1, firstRecent); sequence <= latest; ++sequence)
    {
      DelayStereoMeter::Point point;
      if (mMeter.Read(sequence, point))
      {
        mTrail[sequence % capacity] = {point, now};
        repaint = true;
      }
    }
    mReadSequence = std::max(mReadSequence, latest);

    for (auto& dot : mTrail)
    {
      if (dot.hasPoint() && now - dot.time > kHold)
      {
        if (now - dot.time >= kHold + kFade)
          dot = {};
        repaint = true;
      }
    }
    if (repaint)
      SetDirty(false);
  }

  const DelayStereoMeter& mMeter;
  std::array<Dot, DelayStereoMeter::kCapacity> mTrail{};
  std::uint64_t mSeenReset = 0;
  std::uint64_t mReadSequence = 0;
  Clock::time_point mDrawTime{};
  Clock::time_point mNextRefresh{};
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
    float db = -160.f;
    int tenthsDb = kSilence;
    bool clipping = false;
    bool operator==(const Level&) const = default;
  };

  static Level Measure(float peak)
  {
    if (!std::isfinite(peak) || peak <= 0.f)
      return {};
    const float db = 20.f * std::log10(peak);
    const int tenths = static_cast<int>(std::lround(10.f * db));
    return {db, std::max(kSilence + 1, tenths), peak >= 1.f};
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
    graphics.DrawText(theme::Text(theme::kSubdued), "dBFS", labels.GetFromLeft(kLabelWidth));

    struct Tick { float db; const char* text; };
    constexpr std::array<Tick, 5> ticks{{
      {-60.f, "\xE2\x88\x92" "60"}, {-36.f, "\xE2\x88\x92" "36"},
      {-18.f, "\xE2\x88\x92" "18"}, {-6.f, "\xE2\x88\x92" "6"}, {0.f, "0"}
    }};

    const auto label = theme::Text(theme::kSubdued, EAlign::Center);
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
    graphics.DrawText(theme::Text(theme::kSecondary), label, row.GetFromLeft(kLabelWidth));
    graphics.FillRoundRect(theme::kRecessed, track, 1.f);

    const float fill = LevelX(track, level.db);
    const float normal = LevelX(track, kNormalDb);
    const float high = LevelX(track, kHighDb);
    FillBand(graphics, track, fill, track.L, normal, theme::kMeterLow);
    FillBand(graphics, track, fill, normal, high, theme::kMeterNormal);
    FillBand(graphics, track, fill, high, track.R, theme::kMeterHigh);
    if (level.clipping)
      graphics.FillRect(theme::kMeterClip, track.GetFromRight(3.f));

    char value[24] = "Silent";
    if (level.tenthsDb != kSilence)
    {
      const char* sign = level.tenthsDb < 0 ? "\xE2\x88\x92" : (level.tenthsDb > 0 ? "+" : "");
      std::snprintf(value, sizeof(value), "%s%.1f", sign, std::abs(level.tenthsDb) / 10.0);
    }
    const IColor& color = level.clipping ? theme::kMeterClip : level.tenthsDb == kSilence ? theme::kSubdued : theme::kText;
    graphics.DrawText(theme::Text(color, EAlign::Far), value, row.GetFromRight(kValueWidth));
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
