#pragma once

namespace diffusion
{
class LinearRamp
{
public:
  void Reset(double value) noexcept
  {
    mValue = mTarget = value;
    mRemaining = 0;
  }

  void SetTarget(double value, int frames) noexcept
  {
    if (value != mTarget)
    {
      mTarget = value;
      mStep = (mTarget - mValue) / frames;
      mRemaining = frames;
    }
  }

  double Advance() noexcept
  {
    if (mRemaining > 0)
      mValue = --mRemaining == 0 ? mTarget : mValue + mStep;
    return mValue;
  }

  double Value() const noexcept { return mValue; }
  double Target() const noexcept { return mTarget; }

private:
  double mValue = 0.0;
  double mTarget = 0.0;
  double mStep = 0.0;
  int mRemaining = 0;
};
} // namespace diffusion
