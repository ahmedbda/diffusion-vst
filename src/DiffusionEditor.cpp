#include "DiffusionEditor.h"

#if defined(_WIN32)
#include <windows.h>
#endif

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
constexpr float kSweepRadius = 26.f;
constexpr float kArcStart = -135.f;
constexpr float kArcEnd = 135.f;
constexpr float kArcWidth = 1.8f;
constexpr float kPointerTip = 20.f;
constexpr float kPointerBase = 13.f;
constexpr float kPanelRadius = 5.f;
constexpr float kControlRadius = 3.f;

const IRECT kDelayPanel{12.f, 42.f, 356.f, 198.f};
const IRECT kReverbPanel{364.f, 42.f, 708.f, 198.f};
const IRECT kRoutingRow{12.f, 203.f, 708.f, 245.f};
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
  Chassis() : IControl(IRECT{0.f, 0.f, kEditorLayoutWidth, kEditorLayoutHeight}) { SetIgnoreMouse(true); }

  void Draw(IGraphics& graphics) override
  {
    graphics.FillRect(kChassis, GetRECT());
    graphics.FillRoundRect(kPanel, kDelayPanel, kPanelRadius);
    graphics.FillRoundRect(kPanel, kReverbPanel, kPanelRadius);
    graphics.FillRoundRect(kConsole, kRoutingRow, kPanelRadius);
    graphics.FillRoundRect(kConsole, kConsoleRow, kPanelRadius);
    graphics.DrawVerticalLine(kDivider, 410.f, 265.f, 310.f);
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
                      .WithValueText(Text(kText, EAlign::Center).WithTEColors(kRecessed, kText)),
                    true, false, kArcStart, kArcEnd, kArcStart,
                    shape == Shape::Rotary ? EDirection::Vertical : EDirection::Horizontal, 2.2)
    , mShape(shape)
    , mAccent(accent)
    , mIsDivision(parameter == kDelayDivision)
    , mEmphasizeValue(parameter == kMix || parameter == kReverbMix || parameter == kGlobalMix)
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
    mHoverX = x;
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
    {
      SetNonNormalizedValueFromUserInput(0, parameter->GetDefault());
      Repaint();
    }
  }

  void OnMouseDown(float x, float y, const IMouseMod& mod) override
  {
    if (mShape == Shape::Rotary || mValueBounds.Contains(x, y))
    {
      IVKnobControl::OnMouseDown(x, y, mod);
      if (mMouseDown)
        Repaint();
      return;
    }

    if (!mWidgetBounds.Contains(x, y))
      return;

    const IRECT track = TrackBounds();
    const bool fine = IsFineControl(mod, false);
    const bool onHandle = std::abs(x - HandleX(track)) <= kHandleHalfWidth + 1.f;
    const bool seek = !fine && !onHandle;
    const double anchor = seek ? TrackPosition(x, track) : GetValue();
    const double position = std::clamp(anchor, 0.0, 1.0);
    mTrackDrag = {x, x, anchor, position, fine};
    mMouseDown = true;
    if (seek)
      SetTrackPosition(position);
    SetDirty(false);
    Repaint();
  }

  void OnMouseDrag(float x, float y, float dX, float dY, const IMouseMod& mod) override
  {
    if (!mMouseDown || IsDisabled() || IsHidden())
      return;

    const double previous = GetValue();
    if (mShape == Shape::Rotary)
      IVKnobControl::OnMouseDrag(x, y, dX, dY, mod);
    else
    {
      if (x == mTrackDrag.lastX)
        return;
      const bool fine = IsFineControl(mod, false);
      if (fine != mTrackDrag.fine)
      {
        // Anchor at the last pointer event when the modifier changes to avoid a jump.
        mTrackDrag.anchorX = mTrackDrag.lastX;
        mTrackDrag.anchorValue = mTrackDrag.position;
        mTrackDrag.fine = fine;
      }
      const double travel = static_cast<double>(x - mTrackDrag.anchorX) / TrackBounds().W();
      mTrackDrag.position = std::clamp(mTrackDrag.anchorValue + (fine ? 0.1 : 1.0) * travel, 0.0, 1.0);
      mTrackDrag.lastX = x;
      SetTrackPosition(mTrackDrag.position);
    }
    if (GetValue() != previous)
      Repaint();
  }

  void OnMouseUp(float x, float y, const IMouseMod& mod) override
  {
    const bool dragging = mMouseDown;
    if (dragging && mShape != Shape::Rotary)
    {
      // Capture protects the displayed value, but iPlug can still receive a host value underneath it.
      if (const auto* parameter = GetParam())
      {
        const double hostValue = parameter->GetNormalized();
        if (std::abs(hostValue - GetValue()) > 1.0e-10)
        {
          if (mTrackDrag.edited && !IsDisabled() && !IsHidden())
            SetDirty(true);
          else
            SetValue(hostValue);
        }
      }
    }
    IKnobControlBase::OnMouseUp(x, y, mod);
    if (dragging)
      Repaint();
  }

  void OnMouseWheel(float x, float y, const IMouseMod& mod, float delta) override
  {
    if (delta == 0.f || mMouseDown || IsDisabled() || IsHidden())
      return;

    const auto previous = GetValue();
    const auto parameter = GetParamIdx();
    GetDelegate()->BeginInformHostOfParamChangeFromUI(parameter);
    IVKnobControl::OnMouseWheel(x, y, mod, delta);
    GetDelegate()->EndInformHostOfParamChangeFromUI(parameter);
    if (GetValue() != previous)
      Repaint();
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
    graphics.DrawText(Text(active ? kSecondary : kSubdued, rotary ? EAlign::Center : EAlign::Near),
                      mLabelStr.Get(), mLabelBounds);

    const auto& valueInk = mEmphasizeValue ? kText : kSecondary;
    const auto ink = !active ? kSubdued : mValueMouseOver ? Shade(valueInk, 12) : valueInk;
    if (mIsDivision)
      graphics.FillRoundRect(Shade(kRecessed, active && mValueMouseOver ? 6 : 0),
                             mValueBounds.GetCentredInside(54.f, 16.f), kControlRadius);
    graphics.DrawText(Text(ink, rotary ? EAlign::Center : EAlign::Far), mValueStr.Get(), mValueBounds);

    if (rotary)
      DrawRotary(graphics, accent, active);
    else
      DrawTrack(graphics, active);
  }

private:
  static constexpr float kTrackInset = 4.f;
  static constexpr float kHandleHalfWidth = 3.f;
  static constexpr float kHandleHalfHeight = 4.f;

  struct TrackDrag
  {
    float anchorX = 0.f;
    float lastX = 0.f;
    double anchorValue = 0.0;
    double position = 0.0;
    bool fine = false;
    bool edited = false;
  };

  IRECT GetKnobDragBounds() override { return mWidgetBounds; }

  IRECT TrackBounds() const
  {
    return mWidgetBounds.GetPadded(-kTrackInset, 0.f, -kTrackInset, 0.f);
  }

  float HandleX(const IRECT& track) const
  {
    return std::lerp(track.L, track.R, static_cast<float>(GetValue()));
  }

  static double TrackPosition(float x, const IRECT& track)
  {
    return static_cast<double>(x - track.L) / track.W();
  }

  void SetTrackPosition(double position)
  {
    if (const auto* parameter = GetParam())
    {
      const double step = parameter->GetStep();
      if (step > 0.0 && position > 0.0 && position < 1.0)
      {
        // Apply the control's edit increment in plain units without changing host automation resolution.
        const double minimum = parameter->GetMin();
        const double steps = (parameter->FromNormalized(position) - minimum) / step;
        position = parameter->ToNormalized(minimum + std::round(steps) * step);
      }
    }
    if (mMouseDown && position != GetValue())
      mTrackDrag.edited = true;
    IVKnobControl::SetValueFromUserInput(position, 0);
  }

  void Repaint()
  {
#if defined(_WIN32)
    auto* graphics = GetUI();
    if (const auto window = static_cast<HWND>(graphics->GetWindow()))
    {
      const IRECT& bounds = GetRECT();
      const float scale = graphics->GetTotalScale();
      const RECT pixels{static_cast<LONG>(std::floor(bounds.L * scale)),
                        static_cast<LONG>(std::floor(bounds.T * scale)),
                        static_cast<LONG>(std::ceil(bounds.R * scale)),
                        static_cast<LONG>(std::ceil(bounds.B * scale))};
      RedrawWindow(window, &pixels, nullptr, RDW_INVALIDATE | RDW_UPDATENOW | RDW_NOCHILDREN);
    }
#endif
  }

  static void DrawSweep(IGraphics& graphics, const IColor& color, float x, float y, float end)
  {
    IStrokeOptions stroke;
    stroke.mCapOption = ELineCap::Round;
    graphics.PathClear();
    graphics.PathArc(x, y, kSweepRadius, kArcStart, end);
    graphics.PathStroke(color, kArcWidth, stroke);
  }

  void DrawRotary(IGraphics& graphics, const IColor& accent, bool active)
  {
    const float x = mWidgetBounds.MW();
    const float y = mWidgetBounds.MH();
    const float angle = std::lerp(kArcStart, kArcEnd, static_cast<float>(GetValue()));
    const auto& face = !active ? kKnobDisabled : mMouseDown ? kKnobPressed : mWidgetHovered ? kKnobHover : kKnobFace;
    graphics.FillCircle(face, x, y, kFaceRadius);
    DrawSweep(graphics, kKnobTrack, x, y, kArcEnd);
    if (angle > kArcStart)
      DrawSweep(graphics, accent, x, y, angle);

    const float radians = angle * std::numbers::pi_v<float> / 180.f;
    const float dx = std::sin(radians);
    const float dy = -std::cos(radians);
    graphics.DrawLine(accent, x + kPointerBase * dx, y + kPointerBase * dy,
                      x + kPointerTip * dx, y + kPointerTip * dy, nullptr, 1.8f);
  }

  void DrawTrack(IGraphics& graphics, bool active)
  {
    const IRECT track = TrackBounds();
    const float y = track.MH();
    const float x = HandleX(track);
    float origin = track.L;
    if (mShape == Shape::CenteredTrack)
      origin = track.MW();
    else if (mShape == Shape::UnityTrack)
      origin = std::lerp(track.L, track.R, static_cast<float>(GetParam()->ToNormalized(0.0)));

    graphics.FillRoundRect(kRecessed, {track.L - kHandleHalfWidth, y - 1.5f,
                                      track.R + kHandleHalfWidth, y + 1.5f}, 1.f);
    if (x != origin)
      graphics.DrawLine(active ? mAccent : kDisabled, origin, y, x, y, nullptr, 1.f);
    if (mShape == Shape::CenteredTrack || mShape == Shape::UnityTrack)
      graphics.DrawVerticalLine(active ? kSubdued : kDisabled, origin, y - 3.5f, y + 3.5f);

    const bool hover = mWidgetHovered && std::abs(mHoverX - x) <= kHandleHalfWidth + 1.f;
    const auto handle = !active ? kDisabled : Shade(kTrackHandle, mMouseDown ? 14 : hover ? 7 : 0);
    const IRECT body{x - kHandleHalfWidth, y - kHandleHalfHeight, x + kHandleHalfWidth, y + kHandleHalfHeight};
    graphics.FillRoundRect(handle, body, 1.f);
    graphics.DrawVerticalLine(Shade(handle, -32), x, y - 2.5f, y + 2.5f);
  }

  Shape mShape;
  IColor mAccent;
  bool mIsDivision;
  bool mEmphasizeValue;
  bool mWidgetHovered = false;
  float mHoverX = 0.f;
  TrackDrag mTrackDrag;
};

class Toggle final : public ISwitchControlBase
{
public:
  Toggle(const IRECT& bounds, int parameter, const char* label, const IColor& accent)
    : ISwitchControlBase(bounds, parameter)
    , mLabel(label)
    , mAccent(accent)
    , mModule(parameter == kDelayEnabled || parameter == kReverbEnabled)
  {
    SetAccessibleLabel(label);
  }

  void SetDirty(bool push, int valueIndex = iplug::kNoValIdx) override
  {
    ISwitchControlBase::SetDirty(push, valueIndex);
    if (mModule)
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
    const bool enabled = !IsDisabled();
    const bool on = GetValue() >= 0.5;
    const int shade = enabled && mMouseDown ? -5 : enabled && GetMouseIsOver() ? 5 : 0;
    const auto background = on && enabled ? kRaised : kRecessed;
    const auto label = !enabled ? kSubdued : on && mModule ? mAccent : kSecondary;
    const auto status = !enabled ? kSubdued : on ? mAccent : kSecondary;
    graphics.FillRoundRect(Shade(background, shade), bounds.GetPadded(0.f, -1.f, 0.f, -1.f), kControlRadius);
    graphics.DrawText(Text(label), mLabel, bounds.GetReducedFromLeft(6.f).GetReducedFromRight(23.f));
    graphics.DrawText(Text(status, EAlign::Far), on ? "On" : "Off", bounds.GetReducedFromRight(6.f));
  }

private:
  const char* mLabel;
  IColor mAccent;
  bool mModule;
  bool mLastState = false;
};

enum class ChoiceAppearance { TimeMode, Transition, ReverbType, Routing };

class SegmentedSwitch final : public IVTabSwitchControl
{
public:
  SegmentedSwitch(const IRECT& bounds, int parameter, const char* name, const std::vector<const char*>& labels,
                  ChoiceAppearance appearance)
    : IVTabSwitchControl(bounds, parameter, labels, name,
                         DEFAULT_STYLE.WithShowLabel(false).WithShowValue(false).WithWidgetFrac(1.f))
    , mAppearance(appearance)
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
    if ((mAppearance == ChoiceAppearance::Routing || mAppearance == ChoiceAppearance::TimeMode) &&
        GetSelectedIdx() != mLastState && GetUI())
    {
      mLastState = GetSelectedIdx();
      RefreshActivity(*GetUI());
    }
  }

  void Draw(IGraphics& graphics) override
  {
    const bool routing = mAppearance == ChoiceAppearance::Routing;
    const auto& selectedInk = routing ? kText : mAppearance == ChoiceAppearance::ReverbType ? kReverb : kDelay;
    const auto bounds = GetRECT().GetPadded(0.f, -1.f, 0.f, -1.f);
    graphics.FillRoundRect(kRecessed, bounds, kControlRadius);

    for (int index = 0; index < mNumStates; ++index)
    {
      const auto& tab = mButtons.Get()[index];
      const bool selected = index == GetSelectedIdx();
      const bool pressed = !IsDisabled() && index == mPressedTab;
      const bool hovered = !IsDisabled() && index == mMouseOverButton;
      if (selected || pressed || hovered)
      {
        const auto background = selected ? kRaised : kRecessed;
        const int shade = IsDisabled() ? -7 : pressed ? -5 : hovered ? 5 : 0;
        graphics.FillRoundRect(Shade(background, shade), tab.GetPadded(-2.f, -3.f, -2.f, -3.f), kControlRadius - 1.f);
      }
      const auto ink = IsDisabled() ? kSubdued : selected ? selectedInk : kSecondary;
      graphics.DrawText(Text(ink, EAlign::Center), mTabLabels.Get(index)->Get(), tab);
    }
  }

private:
  ChoiceAppearance mAppearance;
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
      graphics.AttachControl(new ParameterControl(bounds, kDelayDivision, "Division", accent), kDelayDivision)
        ->SetTooltip("Click the note value to choose a timing division.");
  }
}
} // namespace

void LayoutEditor(iplug::igraphics::IGraphics* graphics, const std::atomic<float>& inputPeak,
                  const std::atomic<float>& outputPeak, const DelayStereoMeter& delayStereo)
{
  LoadFont(*graphics);
  graphics->EnableMouseOver(true);
  graphics->EnableTooltips(true);
  graphics->EnableKeyboardNavigation();
  graphics->SetFocusRingColor(kSubdued);
  graphics->AttachPopupMenuControl(Text());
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

  graphics->AttachControl(new Label({24.f, 6.f, 208.f, 36.f}, "Diffusion", Text()));
  graphics->AttachControl(new Toggle({628.f, 9.f, 696.f, 33.f}, kGlobalBypass, "Bypass", kWarning), kGlobalBypass);

  graphics->AttachControl(new Toggle({24.f, 48.f, 100.f, 70.f}, kDelayEnabled, "Delay", kDelay), kDelayEnabled);
  graphics->AttachControl(new ParameterControl({112.f, 48.f, 346.f, 70.f}, kDelayWidth,
                                              "Width", kDelay, Shape::InlineTrack), kDelayWidth)
    ->SetTooltip("Stereo spread of the delay repeats. 0% centers the echoes.");
  graphics->AttachControl(new SegmentedSwitch({24.f, 76.f, 102.f, 98.f}, kDelayTimeMode, "Time Mode",
                                             {"ms", "Sync"}, ChoiceAppearance::TimeMode), kDelayTimeMode)
    ->SetTooltip("Sync follows the host tempo. Choose a note value at Division.");
  graphics->AttachControl(new Toggle({111.f, 76.f, 187.f, 98.f}, kPingPong, "Ping-Pong", kDelay), kPingPong);
  graphics->AttachControl(new SegmentedSwitch({196.f, 76.f, 348.f, 98.f}, kDelayTransition, "Time Transition",
                                             {"Repitch", "Fade", "Jump"}, ChoiceAppearance::Transition), kDelayTransition);
  AddRotaries(*graphics, {24.f, 102.f, 252.f, 194.f}, kDelay,
              {{{kTime, "Time"}, {kFeedback, "Feedback"}, {kMix, "Amount"}}});
  graphics->AttachControl(new Label({262.f, 98.f, 346.f, 110.f}, "Stereo", Text(kSecondary, EAlign::Center)));
  AddDelayStereoImage(*graphics, {262.f, 110.f, 346.f, 194.f}, delayStereo);

  graphics->AttachControl(new Toggle({372.f, 48.f, 458.f, 70.f}, kReverbEnabled, "Reverb", kReverb), kReverbEnabled);
  graphics->AttachControl(new Label({372.f, 76.f, 414.f, 98.f}, "Type", Text(kSecondary)));
  graphics->AttachControl(new SegmentedSwitch({414.f, 76.f, 696.f, 98.f}, kReverbType, "Reverb Type",
                                             {"Diffuse", "Room", "Hall", "Shimmer"}, ChoiceAppearance::ReverbType), kReverbType)
    ->SetTooltip("Shimmer adds a soft octave to the reverb tail.");
  AddRotaries(*graphics, {372.f, 102.f, 696.f, 194.f}, kReverb,
              {{{kDecay, "Decay"}, {kDamping, "Damping"}, {kReverbMix, "Amount"}}});

  graphics->AttachControl(new Label({24.f, 210.f, 84.f, 238.f}, "Routing", Text()));
  graphics->AttachControl(new SegmentedSwitch({88.f, 210.f, 460.f, 238.f}, kRouting, "Routing",
                                             {"Delay - Reverb", "Reverb - Delay", "Parallel"}, ChoiceAppearance::Routing), kRouting);
  graphics->AttachControl(new ParameterControl({488.f, 204.f, 696.f, 243.f}, kParallelBalance,
                                              "Parallel Balance", kSecondary, Shape::CenteredTrack), kParallelBalance);

  graphics->AttachControl(new ParameterControl({24.f, 267.f, 196.f, 308.f}, kGlobalMix,
                                              "Global Mix", kSecondary, Shape::Track), kGlobalMix)
    ->SetTooltip("Blend the original signal with the effects. 0% plays the original signal.");
  graphics->AttachControl(new ParameterControl({220.f, 267.f, 388.f, 308.f}, kOutputTrim,
                                              "Output Trim", kSecondary, Shape::UnityTrack), kOutputTrim);
  AddPeakMeters(*graphics, {420.f, 260.f, 696.f, 322.f}, inputPeak, outputPeak);
  RefreshActivity(*graphics);
}
} // namespace diffusion
