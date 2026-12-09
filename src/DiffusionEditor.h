#pragma once

#include <atomic>

namespace iplug::igraphics {
class IGraphics;
}

namespace diffusion {
struct DelayStereoMeter
{
  std::atomic<float> leftPeak{0.f};
  std::atomic<float> rightPeak{0.f};
  std::atomic<float> midRms{0.f};
  std::atomic<float> sideRms{0.f};
};

void LayoutEditor(iplug::igraphics::IGraphics* graphics, const std::atomic<float>& inputPeak,
                  const std::atomic<float>& outputPeak, const DelayStereoMeter& delayStereo);
}
