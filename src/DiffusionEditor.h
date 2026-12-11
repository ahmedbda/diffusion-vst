#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>

namespace iplug::igraphics {
class IGraphics;
}

namespace diffusion {
inline constexpr int kEditorLayoutWidth = 720;
inline constexpr int kEditorLayoutHeight = 336;

class DelayStereoMeter
{
public:
  static constexpr std::size_t kCapacity = 128;

  struct Point
  {
    float side;
    float mid;
  };

  void Reset(double sampleRate) noexcept;
  void Push(double left, double right) noexcept;

  std::uint64_t Latest() const noexcept { return mPublished.load(std::memory_order_acquire); }
  std::uint64_t ResetSequence() const noexcept { return mReset.load(std::memory_order_acquire); }
  bool Read(std::uint64_t sequence, Point& point) const noexcept;

private:
  static_assert(std::atomic<std::uint64_t>::is_always_lock_free);

  std::array<std::atomic<std::uint64_t>, kCapacity> mRecords{};
  std::atomic<std::uint64_t> mPublished{0};
  std::atomic<std::uint64_t> mReset{0};
  std::uint64_t mWritten = 0;
  int mFramesPerPoint = 1;
  int mFrames = 0;
  double mStrength = 0.0;
  double mLeft = 0.0;
  double mRight = 0.0;
};

void LayoutEditor(iplug::igraphics::IGraphics* graphics, const std::atomic<float>& inputPeak,
                  const std::atomic<float>& outputPeak, const DelayStereoMeter& delayStereo);
}
