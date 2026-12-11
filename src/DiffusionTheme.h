#pragma once

#include "IGraphics.h"
#include "config.h"

namespace diffusion::theme
{
using iplug::igraphics::EAlign;
using iplug::igraphics::IColor;
using iplug::igraphics::IGraphics;
using iplug::igraphics::IText;

inline const IColor kChassis{255, 0x15, 0x15, 0x15};
inline const IColor kPanel{255, 0x23, 0x23, 0x23};
inline const IColor kConsole{255, 0x20, 0x20, 0x20};
inline const IColor kRecessed{255, 0x13, 0x13, 0x13};
inline const IColor kRaised{255, 0x35, 0x35, 0x35};
inline const IColor kDivider{255, 0x33, 0x33, 0x33};
inline const IColor kKnobFace{255, 0x3B, 0x3B, 0x3B};
inline const IColor kKnobHover{255, 0x45, 0x45, 0x45};
inline const IColor kKnobPressed{255, 0x2B, 0x2B, 0x2B};
inline const IColor kKnobTrack{255, 0x11, 0x11, 0x11};
inline const IColor kKnobDisabled{255, 0x30, 0x30, 0x30};
inline const IColor kTrackHandle{255, 0xAF, 0xAF, 0xAF};

inline const IColor kText{255, 0xE6, 0xE6, 0xE6};
inline const IColor kSecondary{255, 0xC1, 0xC1, 0xC1};
inline const IColor kSubdued{255, 0x9A, 0x9A, 0x9A};
inline const IColor kDisabled{255, 0x77, 0x77, 0x77};

inline const IColor kDelay{255, 0x6D, 0x9E, 0xE7};
inline const IColor kReverb{255, 0xBA, 0x94, 0xDE};
inline const IColor kWarning{255, 0xD4, 0xAF, 0x77};
inline const IColor kClip{255, 0xD8, 0x79, 0x6C};

inline const IColor kMeterLow{255, 0x38, 0x92, 0x76};
inline const IColor kMeterNormal{255, 0x65, 0xB5, 0x97};
inline const IColor kMeterHigh = kWarning;
inline const IColor kMeterClip = kClip;

inline constexpr float kTextSize = 11.f;

inline IColor Shade(const IColor& color, int delta)
{
  return IColor(color.A, color.R + delta, color.G + delta, color.B + delta);
}

inline void LoadFont(IGraphics& graphics)
{
  graphics.LoadFont(iplug::igraphics::DEFAULT_FONT, PLEX_SANS_REGULAR_FN);
}

inline IText Text(const IColor& color = kText, EAlign align = EAlign::Near)
{
  return IText(kTextSize, align, color);
}
} // namespace diffusion::theme
