#include "DiffusionEditor.h"

#include "DiffusionMeters.h"
#include "DiffusionTheme.h"
#include "IControls.h"
#include "IPopupMenuControl.h"
#include "Parameters.h"
#include "config.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <numbers>
#include <vector>

namespace diffusion
{
namespace
{
using namespace iplug::igraphics;
using namespace theme;

constexpr float kFaceRadius = 24.f;
constexpr float kSweepRadius = 26.5f;
constexpr float kArcStart = -135.f;
constexpr float kArcEnd = 135.f;
constexpr float kArcWidth = 2.f;
constexpr float kPointerHalfWidth = 3.3f;
constexpr float kSwitchRadius = 2.f;

const IRECT kProcessing{12.f, 42.f, 708.f, 198.f};
const IRECT kRoutingRow{12.f, 198.f, 708.f, 250.f};
const IRECT kConsoleRow{12.f, 250.f, 708.f, 324.f};

void RefreshActivity(IGraphics& graphics)
{
  const auto selected = [&](int parameter, double threshold = 0.5) {
    const auto* control = graphics.GetControlWithTag(parameter);
    return control && control->GetValue() >= threshold;
  };
  const auto disable = [&](int parameter, bool disabled) {
    auto* control = graphics.GetControlWithTag(parameter);
    if (control && control->IsDisabled() != disabled)
    {
      if (disabled && graphics.GetKeyboardFocus() == control)
        graphics.SetKeyboardFocus(nullptr);
      control->SetDisabled(disabled);
    }
  };
  const auto hide = [&](int parameter, bool hidden) {
    auto* control = graphics.GetControlWithTag(parameter);
    if (control && control->IsHidden() != hidden)
    {
      if (hidden && graphics.GetKeyboardFocus() == control)
        graphics.SetKeyboardFocus(nullptr);
      control->Hide(hidden);
    }
  };

  const bool delayOn = selected(kDelayEnabled);
  const bool reverbOn = selected(kReverbEnabled);
  const bool synced = selected(kDelayTimeMode);

  for (int parameter : {kTime, kDelayDivision, kFeedback, kMix, kDelayTimeMode, kDelayTransition, kPingPong, kDelayWidth})
    disable(parameter, !delayOn);
  for (int parameter : {kDecay, kDamping, kReverbMix, kReverbType})
    disable(parameter, !reverbOn);
  disable(kParallelBalance, !selected(kRouting, 0.75));

  hide(kTime, synced);
  hide(kDelayDivision, !synced);
}

class Chassis final : public IControl
{
public:
  Chassis() : IControl(IRECT{0.f, 0.f, PLUG_WIDTH, PLUG_HEIGHT}) { SetIgnoreMouse(true); }

  void Draw(IGraphics& graphics) override
  {
    graphics.FillRect(kChassis, GetRECT());
    graphics.FillRect(kPanel, kProcessing);
    graphics.FillRect(kConsole, kConsoleRow);
    graphics.DrawVerticalLine(kDivider, kProcessing.MW(), 50.f, 190.f);
    graphics.DrawHorizontalLine(kDivider, kRoutingRow.T, kRoutingRow.L, kRoutingRow.R);
    graphics.DrawHorizontalLine(kDivider, kConsoleRow.T, kConsoleRow.L, kConsoleRow.R);
    graphics.DrawVerticalLine(kDivider, 410.f, 262.f, 312.f);
  }
};

class Label final : public IControl
{
public:
  Label(const IRECT& bounds, const char* label, const IText& text)
    : IControl(bounds), mLabel(label), mText(text)
  {
    SetIgnoreMouse(true);
  }

  void Draw(IGraphics& graphics) override { graphics.DrawText(mText, mLabel, GetRECT()); }

private:
  const char* mLabel;
  IText mText;
};

enum class Shape { Rotary, Track, CenteredTrack, UnityTrack, InlineTrack };

class ParameterControl final : public IVKnobControl
{
public:
  ParameterControl(const IRECT& bounds, int parameter, const char* label, const IColor& accent,
                   Shape shape = Shape::Rotary)
    : IVKnobControl(bounds, parameter, label,
                    DEFAULT_STYLE.WithShowLabel().WithShowValue().WithHideCursor(false)
                      .WithValueText(ValueText(kValueSize, kText, EAlign::Center).WithTEColors(kRecessed, kText)),
                    true, false, kArcStart, kArcEnd, kArcStart,
                    shape == Shape::Rotary ? EDirection::Vertical : EDirection::Horizontal, 2.2)
    , mShape(shape)
    , mAccent(accent)
    , mIsDivision(parameter == kDelayDivision)
  {
    SetAccessibleLabel(label);
  }

  void OnResize() override
  {
    const IRECT& bounds = GetRECT();
    if (mShape == Shape::Rotary)
    {
      mLabelBounds = bounds.GetFromTop(16.f);
      mWidgetBounds = bounds.GetReducedFromTop(17.f).GetFromTop(56.f).GetCentredInside(56.f);
      mValueBounds = bounds.GetFromBottom(20.f).GetCentredInside(76.f, 20.f);
    }
    else if (mShape == Shape::InlineTrack)
    {
      mLabelBounds = bounds.GetFromLeft(32.f);
      mValueBounds = bounds.GetFromRight(38.f);
      mWidgetBounds = bounds.GetReducedFromLeft(34.f).GetReducedFromRight(44.f);
    }
    else
    {
      const IRECT row = bounds.GetFromTop(18.f);
      mLabelBounds = row.GetReducedFromRight(58.f);
      mValueBounds = row.GetFromRight(58.f);
      mWidgetBounds = bounds.GetReducedFromTop(21.f);
    }
    SetTargetRECT(bounds);
    SetDirty(false);
  }

  void OnMouseOver(float x, float y, const IMouseMod& mod) override
  {
    mWidgetHovered = mWidgetBounds.Contains(x, y);
    IVKnobControl::OnMouseOver(x, y, mod);
  }

  void OnMouseOut() override
  {
    mWidgetHovered = false;
    IVKnobControl::OnMouseOut();
  }

  bool OnKeyDown(float, float, const iplug::IKeyPress& key) override
  {
    if (key.VK != iplug::kVK_RETURN)
      return false;
    if (mIsDivision)
      GetDelegate()->BeginInformHostOfParamChangeFromUI(GetParamIdx());
    PromptUserInput(mValueBounds);
    return true;
  }

  void OnMouseDblClick(float, float, const IMouseMod&) override
  {
    if (const auto* parameter = GetParam())
      SetNonNormalizedValueFromUserInput(0, parameter->GetDefault());
  }

  void OnMouseUp(float x, float y, const IMouseMod& mod) override
  {
    IKnobControlBase::OnMouseUp(x, y, mod);
  }

  void SetValueFromUserInput(double value, int valueIndex) override
  {
    // The Windows edit box can commit after the mouse gesture has finished.
    if (GetUI()->GetControlInTextEntry() == this)
    {
      if (IsDisabled() || IsHidden() || GetValue(valueIndex) == value)
        return;
      GetDelegate()->BeginInformHostOfParamChangeFromUI(GetParamIdx(valueIndex));
      IVKnobControl::SetValueFromUserInput(value, valueIndex);
      GetDelegate()->EndInformHostOfParamChangeFromUI(GetParamIdx(valueIndex));
      return;
    }
    IVKnobControl::SetValueFromUserInput(value, valueIndex);
  }

  bool OnAccessibleAction(EAccessibleAction action, int node = 0, double value = 1.) override
  {
    const auto* parameter = GetParam();
    if (!IsDisabled() && parameter && (action == EAccessibleAction::Increment || action == EAccessibleAction::Decrement))
    {
      const double step = std::max(1., std::round(value)) * parameter->GetStep();
      const double current = parameter->FromNormalized(GetValue());
      SetNonNormalizedValueFromUserInput(0, current + (action == EAccessibleAction::Increment ? step : -step));
      return true;
    }
    return IVKnobControl::OnAccessibleAction(action, node, value);
  }

  void SetDirty(bool push, int valueIndex = iplug::kNoValIdx) override
  {
    IVKnobControl::SetDirty(push, valueIndex);
    if (const auto* parameter = GetParam())
    {
      WDL_String display;
      parameter->GetDisplay(GetValue(), true, display);
      const char* unit = parameter->GetLabel();
      const bool negative = display.Get()[0] == '-';
      const bool positiveDb = std::strcmp(unit, "dB") == 0 && parameter->FromNormalized(GetValue()) > 0.0;
      const char* sign = negative ? "\xE2\x88\x92" : positiveDb ? "+" : "";
      const char* gap = *unit && std::strcmp(unit, "%") != 0 ? " " : "";
      mValueStr.SetFormatted(64, "%s%s%s%s", sign, display.Get() + (negative ? 1 : 0), gap, unit);
    }
  }

  void Draw(IGraphics& graphics) override
  {
    const bool rotary = mShape == Shape::Rotary;
    const bool active = !IsDisabled();
    const auto accent = !active ? IColor::LinearInterpolateBetween(mAccent, kDisabled, 0.88f)
                      : mMouseDown ? IColor::LinearInterpolateBetween(mAccent, kText, 0.14f)
                                   : mAccent;
    graphics.DrawText(Text(kLabelSize, active ? kSecondary : kSubdued,
                           rotary ? EAlign::Center : EAlign::Near), mLabelStr.Get(), mLabelBounds);

    const IRECT value = mIsDivision ? mValueBounds.GetReducedFromRight(10.f) : mValueBounds;
    const auto& ink = !active ? kSubdued : mValueMouseOver ? Shade(kText, 10) : kText;
    graphics.DrawText(ValueText(kValueSize, ink, rotary ? EAlign::Center : EAlign::Far), mValueStr.Get(), value);
    if (mIsDivision)
    {
      const float x = value.MW() + 22.f;
      const float y = value.MH();
      graphics.DrawLine(ink, x - 2.5f, y - 1.f, x, y + 1.5f, nullptr, 1.f);
      graphics.DrawLine(ink, x, y + 1.5f, x + 2.5f, y - 1.f, nullptr, 1.f);
    }

    if (rotary)
      DrawRotary(graphics, accent, active);
    else
      DrawTrack(graphics, active);
  }

private:
  IRECT GetKnobDragBounds() override
  {
    return mShape == Shape::InlineTrack ? mWidgetBounds.GetCentredInside(124.f, mWidgetBounds.H()) : mWidgetBounds;
  }

  void DrawRotary(IGraphics& graphics, const IColor& accent, bool active)
  {
    const float x = mWidgetBounds.MW();
    const float y = mWidgetBounds.MH();
    const float angle = std::lerp(kArcStart, kArcEnd, static_cast<float>(GetValue()));
    const auto& face = !active ? kKnobDisabled : mMouseDown ? kKnobPressed : mWidgetHovered ? kKnobHover : kKnobFace;
    graphics.FillCircle(face, x, y, kFaceRadius);
    graphics.DrawArc(kKnobTrack, x, y, kSweepRadius, kArcStart, kArcEnd, nullptr, kArcWidth);
    if (angle > kArcStart)
      graphics.DrawArc(accent, x, y, kSweepRadius, kArcStart, angle, nullptr, kArcWidth);

    const float radians = angle * std::numbers::pi_v<float> / 180.f;
    const float dx = std::sin(radians);
    const float dy = -std::cos(radians);
    const float baseX = x + 12.f * dx;
    const float baseY = y + 12.f * dy;
    graphics.FillTriangle(accent, x + 20.f * dx, y + 20.f * dy,
                          baseX - kPointerHalfWidth * dy, baseY + kPointerHalfWidth * dx,
                          baseX + kPointerHalfWidth * dy, baseY - kPointerHalfWidth * dx);
  }

  void DrawTrack(IGraphics& graphics, bool active)
  {
    const IRECT track = mWidgetBounds.GetPadded(-4.f, 0.f, -4.f, 0.f);
    const float y = track.MH();
    const float x = std::lerp(track.L, track.R, static_cast<float>(GetValue()));
    float origin = track.L;
    if (mShape == Shape::CenteredTrack)
      origin = track.MW();
    else if (mShape == Shape::UnityTrack)
      origin = std::lerp(track.L, track.R, static_cast<float>(GetParam()->ToNormalized(0.0)));

    graphics.FillRect(kRecessed, {track.L - 3.f, y - 2.f, track.R + 3.f, y + 2.f});
    if (x != origin)
      graphics.DrawLine(active ? mAccent : kDisabled, origin, y, x, y, nullptr, 1.5f);
    if (mShape == Shape::CenteredTrack || mShape == Shape::UnityTrack)
      graphics.DrawVerticalLine(active ? kSubdued : kDisabled, origin, y - 4.f, y + 4.f);

    const auto& handle = !active ? kDisabled : mMouseDown ? kText : mWidgetHovered ? Shade(kTrackHandle, 10) : kTrackHandle;
    graphics.FillRect(handle, {x - 3.f, y - 4.5f, x + 3.f, y + 4.5f});
  }

  Shape mShape;
  IColor mAccent;
  bool mIsDivision;
  bool mWidgetHovered = false;
};

enum class ToggleShape { Power, Bypass, Switch };

class Toggle final : public ISwitchControlBase
{
public:
  Toggle(const IRECT& bounds, int parameter, const char* label, const IColor& accent, ToggleShape shape)
    : ISwitchControlBase(bounds, parameter), mLabel(label), mAccent(accent), mShape(shape)
  {
    SetAccessibleLabel(label);
  }

  void SetDirty(bool push, int valueIndex = iplug::kNoValIdx) override
  {
    ISwitchControlBase::SetDirty(push, valueIndex);
    if (mShape == ToggleShape::Power)
    {
      const bool state = GetValue() >= 0.5;
      if (state != mLastState && GetUI())
      {
        mLastState = state;
        RefreshActivity(*GetUI());
      }
    }
  }

  void Draw(IGraphics& graphics) override
  {
    const auto& bounds = GetRECT();
    const bool on = GetValue() >= 0.5;
    const bool hover = GetMouseIsOver() && !IsDisabled();
    if (mShape == ToggleShape::Power)
    {
      const float x = bounds.L + 11.f;
      const float y = bounds.MH();
      if (mMouseDown || hover)
        graphics.FillCircle(Shade(kPanel, mMouseDown ? -4 : 4), x, y, 9.f);
      const auto& icon = on ? mAccent : kSubdued;
      graphics.DrawArc(icon, x, y + 0.5f, 4.5f, 38.f, 322.f, nullptr, 1.35f);
      graphics.DrawLine(icon, x, y - 5.5f, x, y - 0.5f, nullptr, 1.35f);
      graphics.DrawText(ValueText(kHeadingSize, on ? kText : kSecondary), mLabel, bounds.GetReducedFromLeft(25.f));
    }
    else if (mShape == ToggleShape::Bypass)
    {
      const float x = bounds.L + 12.f;
      const float y = bounds.MH();
      if (mMouseDown || hover)
        graphics.FillCircle(Shade(kChassis, mMouseDown ? -3 : 5), x, y, 8.f);
      if (on)
        graphics.FillCircle(mMouseDown ? Shade(kWarning, -12) : kWarning, x, y, 3.f);
      else
        graphics.DrawCircle(hover ? kSecondary : kSubdued, x, y, 2.5f, nullptr, 1.f);
      graphics.DrawText(Text(kLabelSize, on ? kText : kSecondary), mLabel, bounds.GetReducedFromLeft(22.f));
    }
    else
    {
      const IRECT track = bounds.GetFromRight(20.f).GetCentredInside(20.f, 10.f);
      const float x = on ? track.R - 5.f : track.L + 5.f;
      graphics.FillRoundRect(mMouseDown ? Shade(kRecessed, -3) : hover ? Shade(kRecessed, 3) : kRecessed, track, 4.f);
      graphics.FillCircle(!IsDisabled() && on ? mAccent : kDisabled, x, track.MH(), 2.75f);
      graphics.DrawText(Text(kLabelSize, IsDisabled() ? kSubdued : kSecondary), mLabel, bounds.GetReducedFromRight(24.f));
    }
  }

private:
  const char* mLabel;
  IColor mAccent;
  ToggleShape mShape;
  bool mLastState = false;
};

class SegmentedSwitch final : public IVTabSwitchControl
{
public:
  SegmentedSwitch(const IRECT& bounds, int parameter, const char* name, const std::vector<const char*>& labels)
    : IVTabSwitchControl(bounds, parameter, labels, name,
                         DEFAULT_STYLE.WithShowLabel(false).WithShowValue(false).WithWidgetFrac(1.f))
    , mChangesActivity(parameter == kRouting || parameter == kDelayTimeMode)
  {
    SetAccessibleLabel(name);
  }

  void OnMouseDown(float x, float y, const IMouseMod& mod) override
  {
    mPressedTab = GetButtonForPoint(x, y);
    IVTabSwitchControl::OnMouseDown(x, y, mod);
  }

  void OnMouseUp(float x, float y, const IMouseMod& mod) override
  {
    mPressedTab = -1;
    IVTabSwitchControl::OnMouseUp(x, y, mod);
  }

  void SetDirty(bool push, int valueIndex = iplug::kNoValIdx) override
  {
    IVTabSwitchControl::SetDirty(push, valueIndex);
    if (mChangesActivity && GetSelectedIdx() != mLastState && GetUI())
    {
      mLastState = GetSelectedIdx();
      RefreshActivity(*GetUI());
    }
  }

  void Draw(IGraphics& graphics) override
  {
    graphics.FillRoundRect(kRecessed, GetRECT(), kSwitchRadius + 1.f);
    for (int index = 0; index < mNumStates; ++index)
    {
      const auto& tab = mButtons.Get()[index];
      const bool selected = index == GetSelectedIdx();
      const bool pressed = !IsDisabled() && index == mPressedTab;
      const bool hovered = !IsDisabled() && index == mMouseOverButton;
      const IRECT inset = tab.GetPadded(-2.f);

      if (selected || pressed || hovered)
      {
        const auto& base = selected ? kRaised : kRecessed;
        const int offset = IsDisabled() ? -8 : pressed ? -4 : hovered ? (selected ? 4 : 3) : 0;
        graphics.FillRoundRect(Shade(base, offset), inset, kSwitchRadius);
      }
      graphics.DrawText(ValueText(kLabelSize, IsDisabled() ? kSubdued : selected ? kText : kSecondary, EAlign::Center),
                        mTabLabels.Get(index)->Get(), tab);
    }
  }

private:
  bool mChangesActivity;
  int mLastState = -1;
  int mPressedTab = -1;
};

struct ParameterLabel
{
  int id;
  const char* label;
};

void AddRotaries(IGraphics& graphics, const IRECT& row, const IColor& accent,
                 const std::array<ParameterLabel, 3>& parameters)
{
  for (int index = 0; index < static_cast<int>(parameters.size()); ++index)
  {
    const auto& parameter = parameters[index];
    const IRECT bounds = row.SubRect(EDirection::Horizontal, 3, index);
    graphics.AttachControl(new ParameterControl(bounds, parameter.id, parameter.label, accent), parameter.id);
    if (parameter.id == kTime)
      graphics.AttachControl(new ParameterControl(bounds, kDelayDivision, "Division", accent), kDelayDivision);
  }
}
} // namespace

void LayoutEditor(iplug::igraphics::IGraphics* graphics, const std::atomic<float>& inputPeak,
                  const std::atomic<float>& outputPeak, const DelayStereoMeter& delayStereo)
{
  LoadFonts(*graphics);
  graphics->EnableMouseOver(true);
  graphics->EnableKeyboardNavigation();
  graphics->SetFocusRingColor(kSubdued);
  graphics->AttachPopupMenuControl(Text(kLabelSize));
  auto* popup = graphics->GetPopupMenuControl();
  popup->SetPanelColor(kChassis);
  popup->SetPanelBorderColor(kDivider);
  popup->SetCellBackgroundColor(kRaised);
  popup->SetItemMouseoverColor(kText);
  popup->SetItemColor(kSecondary);
  popup->SetDisabledItemColor(kSubdued);
  popup->SetSeparatorColor(kDivider);
  popup->SetMenuForcedSouth(false);
  graphics->AttachControl(new Chassis);

  graphics->AttachControl(new Label({24.f, 6.f, 208.f, 36.f}, "Diffusion", ValueText(kTitleSize)));
  graphics->AttachControl(new Toggle({628.f, 9.f, 696.f, 33.f}, kGlobalBypass, "Bypass", kWarning,
                                    ToggleShape::Bypass), kGlobalBypass);

  graphics->AttachControl(new Toggle({24.f, 48.f, 100.f, 70.f}, kDelayEnabled, "Delay", kDelay,
                                    ToggleShape::Power), kDelayEnabled);
  graphics->AttachControl(new ParameterControl({106.f, 48.f, 247.f, 70.f}, kDelayWidth,
                                              "Width", kDelay, Shape::InlineTrack), kDelayWidth);
  AddDelayStereoImage(*graphics, {255.f, 46.f, 348.f, 72.f}, delayStereo);
  graphics->AttachControl(new SegmentedSwitch({24.f, 76.f, 102.f, 98.f}, kDelayTimeMode, "Time Mode",
                                             {"ms", "Sync"}), kDelayTimeMode);
  graphics->AttachControl(new Toggle({111.f, 76.f, 187.f, 98.f}, kPingPong, "Ping-Pong", kDelay,
                                    ToggleShape::Switch), kPingPong);
  graphics->AttachControl(new SegmentedSwitch({196.f, 76.f, 348.f, 98.f}, kDelayTransition, "Time Transition",
                                             {"Repitch", "Fade", "Jump"}), kDelayTransition);
  AddRotaries(*graphics, {24.f, 102.f, 348.f, 194.f}, kDelay,
              {{{kTime, "Time"}, {kFeedback, "Feedback"}, {kMix, "Amount"}}});

  graphics->AttachControl(new Toggle({372.f, 48.f, 458.f, 70.f}, kReverbEnabled, "Reverb", kReverb,
                                    ToggleShape::Power), kReverbEnabled);
  graphics->AttachControl(new Label({372.f, 76.f, 414.f, 98.f}, "Type", Text(kLabelSize, kSecondary)));
  graphics->AttachControl(new SegmentedSwitch({414.f, 76.f, 696.f, 98.f}, kReverbType, "Reverb Type",
                                             {"Diffuse", "Room", "Hall", "Shimmer"}), kReverbType);
  AddRotaries(*graphics, {372.f, 102.f, 696.f, 194.f}, kReverb,
              {{{kDecay, "Decay"}, {kDamping, "Damping"}, {kReverbMix, "Amount"}}});

  graphics->AttachControl(new Label({24.f, 210.f, 84.f, 238.f}, "Routing", ValueText(kHeadingSize)));
  graphics->AttachControl(new SegmentedSwitch({88.f, 210.f, 460.f, 238.f}, kRouting, "Routing",
                                             {"Delay - Reverb", "Reverb - Delay", "Parallel"}), kRouting);
  graphics->AttachControl(new ParameterControl({488.f, 204.f, 696.f, 243.f}, kParallelBalance,
                                              "Parallel Balance", kSecondary, Shape::CenteredTrack), kParallelBalance);

  graphics->AttachControl(new ParameterControl({24.f, 267.f, 196.f, 308.f}, kGlobalMix,
                                              "Global Mix", kSecondary, Shape::Track), kGlobalMix);
  graphics->AttachControl(new ParameterControl({220.f, 267.f, 388.f, 308.f}, kOutputTrim,
                                              "Output Trim", kSecondary, Shape::UnityTrack), kOutputTrim);
  AddPeakMeters(*graphics, {420.f, 260.f, 696.f, 322.f}, inputPeak, outputPeak);
  RefreshActivity(*graphics);
}
} // namespace diffusion
