#pragma once

#include "IGraphics.h"
#include "config.h"

namespace diffusion::theme
{
using iplug::igraphics::EAlign;
using iplug::igraphics::IColor;
using iplug::igraphics::IGraphics;
using iplug::igraphics::IText;

inline const IColor kChassis{255, 0x20, 0x20, 0x20};
inline const IColor kPanel{255, 0x29, 0x29, 0x29};
inline const IColor kConsole{255, 0x24, 0x24, 0x24};
inline const IColor kRecessed{255, 0x19, 0x19, 0x19};
inline const IColor kRaised{255, 0x34, 0x34, 0x34};
inline const IColor kDivider{255, 0x38, 0x38, 0x38};
inline const IColor kKnobFace{255, 0x46, 0x46, 0x46};
inline const IColor kKnobHover{255, 0x4C, 0x4C, 0x4C};
inline const IColor kKnobPressed{255, 0x42, 0x42, 0x42};
inline const IColor kKnobTrack{255, 0x1C, 0x1C, 0x1C};
inline const IColor kKnobDisabled{255, 0x3B, 0x3B, 0x3B};
inline const IColor kTrackHandle{255, 0xBB, 0xBB, 0xBB};

inline const IColor kText{255, 0xDE, 0xDE, 0xDE};
inline const IColor kSecondary{255, 0xB0, 0xB0, 0xB0};
inline const IColor kSubdued{255, 0x85, 0x85, 0x85};
inline const IColor kDisabled{255, 0x60, 0x60, 0x60};

inline const IColor kDelay{255, 0x25, 0xB5, 0xA0};
inline const IColor kReverb{255, 0x57, 0x9A, 0xC7};
inline const IColor kWarning{255, 0xCD, 0xA4, 0x54};
inline const IColor kClip{255, 0xD9, 0x57, 0x4F};

inline const IColor kMeterLow{255, 0x32, 0x9A, 0x70};
inline const IColor kMeterNormal{255, 0x50, 0xC5, 0x8A};
inline const IColor kMeterHigh = kWarning;
inline const IColor kMeterClip = kClip;

inline constexpr char kMediumFont[] = "Diffusion UI Medium";
inline constexpr float kTitleSize = 18.f;
inline constexpr float kHeadingSize = 12.f;
inline constexpr float kLabelSize = 11.f;
inline constexpr float kValueSize = 12.f;
inline constexpr float kMeterLabelSize = 10.f;

inline IColor Shade(const IColor& color, int delta)
{
  return IColor(color.A, color.R + delta, color.G + delta, color.B + delta);
}

inline void LoadFonts(IGraphics& graphics)
{
  graphics.LoadFont(iplug::igraphics::DEFAULT_FONT, PLEX_SANS_REGULAR_FN);
  graphics.LoadFont(kMediumFont, PLEX_SANS_MEDIUM_FN);
}

inline IText Text(float size, const IColor& color = kText, EAlign align = EAlign::Near)
{
  return IText(size, align, color);
}

inline IText ValueText(float size, const IColor& color = kText, EAlign align = EAlign::Near)
{
  // IBM Plex Sans has equal native advances for all ten digits.
  return Text(size, color, align).WithFont(kMediumFont);
}
} // namespace diffusion::theme
