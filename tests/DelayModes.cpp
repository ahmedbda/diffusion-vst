#include "DelayLine.h"
#include "EffectProcessor.h"

#include <array>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace
{
using diffusion::DelayLine;
using Stereo = DelayLine::Stereo;
using Parameters = DelayLine::Parameters;
using Division = DelayLine::Division;
using Transition = DelayLine::Transition;
using TimeMode = DelayLine::TimeMode;

void Require(bool condition, const char* message)
{
  if (!condition)
    throw std::runtime_error(message);
}

void RequireNear(double actual, double expected, const char* message)
{
  Require(std::abs(actual - expected) < 1.0e-9, message);
}

void CheckEcho(DelayLine& delay, double sampleRate, const Parameters& parameters, int echoFrame)
{
  delay.Reset(sampleRate, parameters);
  for (int frame = 0; frame <= echoFrame + 1; ++frame)
  {
    const Stereo input = frame == 0 ? Stereo{1.0, -0.5} : Stereo{};
    const Stereo wet = delay.ProcessFrame(input).wet;
    RequireNear(wet[0], frame == echoFrame ? 1.0 : 0.0, "Left echo spacing");
    RequireNear(wet[1], frame == echoFrame ? -0.5 : 0.0, "Right echo spacing");
  }
}

void CheckTimeModes()
{
  DelayLine delay;
  Parameters parameters{250.0, 0.0, 100.0};
  CheckEcho(delay, 48000.0, parameters, 12000);

  parameters.timeMode = TimeMode::Sync;
  constexpr std::array expectedFrames{96000, 48000, 24000, 12000, 6000, 3000,
                                      72000, 36000, 18000, 9000, 4500,
                                      32000, 16000, 8000, 4000, 2000};
  static_assert(expectedFrames.size() == DelayLine::kTempoDivisionLabels.size());
  for (std::size_t index = 0; index < expectedFrames.size(); ++index)
  {
    parameters.division = static_cast<Division>(index);
    CheckEcho(delay, 48000.0, parameters, expectedFrames[index]);
  }

  parameters.division = Division::Quarter;
  parameters.tempoBpm = 90.0;
  CheckEcho(delay, 44100.0, parameters, 29400);

  parameters.tempoBpm = 15.0;
  parameters.division = Division::Whole;
  CheckEcho(delay, 48000.0, parameters, 384000);

  parameters.tempoBpm = 1000.0;
  parameters.division = Division::TripletThirtySecond;
  RequireNear(DelayLine::TimeMilliseconds(parameters), 1000.0 / 72.0, "High tempo bound");

  parameters.tempoBpm = std::numeric_limits<double>::quiet_NaN();
  parameters.division = static_cast<Division>(-1);
  CheckEcho(delay, 48000.0, parameters, 24000);

  parameters.timeMode = TimeMode::Milliseconds;
  CheckEcho(delay, 48000.0, parameters, 12000);
}

void CheckTransitions()
{
  const std::array transitions{Transition::Repitch, Transition::Fade, Transition::Jump};
  const std::array expectedFirst{0.10025, 0.10, 0.12};
  const std::array expectedLater{0.11275, 0.12, 0.13};
  for (std::size_t index = 0; index < transitions.size(); ++index)
  {
    DelayLine delay;
    Parameters parameters{50.0, 0.0, 100.0};
    parameters.transition = transitions[index];
    delay.Reset(1000.0, parameters);

    for (int frame = 0; frame <= 230; ++frame)
    {
      if (frame == 150)
      {
        parameters.timeMs = 30.0;
        delay.SetParameters(parameters);
      }

      const double wet = delay.ProcessFrame({frame * 0.001, 0.0}).wet[0];
      if (frame == 150)
        RequireNear(wet, expectedFirst[index], "Response on first frame of time change");
      if (frame == 160)
        RequireNear(wet, expectedLater[index], "Response mid-transition");
      if (frame == 230)
        RequireNear(wet, 0.20, "Settled delay after transition");
    }
  }
}

void CheckFirstBlockTempo()
{
  for (Transition transition : {Transition::Repitch, Transition::Fade, Transition::Jump})
  {
    DelayLine delay;
    Parameters parameters{250.0, 0.0, 100.0};
    parameters.timeMode = TimeMode::Sync;
    parameters.division = Division::TripletThirtySecond;
    parameters.transition = transition;
    delay.Reset(48000.0, parameters);
    parameters.tempoBpm = 360.0;
    parameters.pingPong = true;
    delay.SetParameters(parameters);

    for (int frame = 0; frame < 3000; ++frame)
    {
      const Stereo wet = delay.ProcessFrame(frame == 0 ? Stereo{1.0, 1.0} : Stereo{}).wet;
      const double expected = frame == 666 ? 1.0 / 3.0 : (frame == 667 ? 2.0 / 3.0 : 0.0);
      RequireNear(wet[0], expected, "First echo follows the host tempo immediately");
      RequireNear(wet[1], 0.0, "First echo uses the current stereo mode");
    }
  }
}

void CheckStereoFeedback()
{
  DelayLine delay;
  Parameters parameters{10.0, 50.0, 100.0};
  parameters.pingPong = true;
  for (bool mono : {false, true})
  {
    delay.Reset(1000.0, parameters);
    for (int frame = 0; frame <= 45; ++frame)
    {
      const Stereo wet = delay.ProcessFrame(frame == 0 ? Stereo{1.0, 1.0} : Stereo{}, mono).wet;
      double gain = 0.0;
      bool left = false;
      if (frame != 0 && frame % 10 == 0)
      {
        const int repeat = frame / 10;
        gain = std::ldexp(1.0, 1 - repeat);
        left = repeat % 2 == 1;
      }
      RequireNear(wet[0], mono || left ? gain : 0.0, "Ping-pong left feedback");
      RequireNear(wet[1], mono || !left ? gain : 0.0, "Ping-pong right feedback");
    }
    delay.Invalidate();
    for (int frame = 0; frame < 60; ++frame)
    {
      const Stereo wet = delay.ProcessFrame(Stereo{}, mono).wet;
      Require(wet == Stereo{}, "Invalidated delay history is silent");
    }
  }
}

void CheckWidth()
{
  DelayLine delay;
  Parameters parameters{10.0, 0.0, 100.0};
  constexpr std::array widths{0.0, 50.0, 100.0};
  constexpr std::array<Stereo, widths.size()> expected{
    Stereo{0.25, 0.25}, Stereo{0.625, -0.125}, Stereo{1.0, -0.5}
  };
  for (std::size_t index = 0; index < widths.size(); ++index)
  {
    parameters.widthPercent = widths[index];
    delay.Reset(1000.0, parameters);
    delay.ProcessFrame({1.0, -0.5});
    for (int frame = 1; frame < 10; ++frame)
      delay.ProcessFrame(Stereo{});
    Require(delay.ProcessFrame(Stereo{}).wet == expected[index], "Stereo width mix");
  }

  delay.Reset(1000.0, parameters);
  for (int frame = 0; frame < 100; ++frame)
  {
    if (frame == 80)
    {
      parameters.widthPercent = 0.0;
      delay.SetParameters(parameters);
    }

    const Stereo wet = delay.ProcessFrame({1.0, 0.0}).wet;
    if (frame == 80)
    {
      RequireNear(wet[0], 0.975, "Left width change ramps on the first frame");
      RequireNear(wet[1], 0.025, "Right width change ramps on the first frame");
    }
    if (frame == 99)
      Require(wet == Stereo{0.5, 0.5}, "Width holds its new value after the ramp");
  }

  // Width can center one repeat without changing the later repeats in the loop.
  parameters.timeMs = 50.0;
  parameters.feedbackPercent = 50.0;
  parameters.pingPong = true;
  for (bool mono : {false, true})
  {
    parameters.widthPercent = 0.0;
    delay.Reset(1000.0, parameters);
    for (int frame = 0; frame <= 150; ++frame)
    {
      const Stereo wet = delay.ProcessFrame(frame == 0 ? Stereo{1.0, 1.0} : Stereo{}, mono).wet;
      if (frame == 50)
      {
        Require(wet == (mono ? Stereo{1.0, 1.0} : Stereo{0.5, 0.5}), "Centered first stereo repeat");
        parameters.widthPercent = 100.0;
        delay.SetParameters(parameters);
      }
      if (frame == 100)
        Require(wet == (mono ? Stereo{0.5, 0.5} : Stereo{0.0, 0.5}), "Width leaves first feedback intact");
      if (frame == 150)
        Require(wet == (mono ? Stereo{0.25, 0.25} : Stereo{0.25, 0.0}), "Width leaves continued feedback intact");
    }
  }

  parameters.widthPercent = 0.0;
  parameters.mixPercent = 0.0;
  delay.Reset(1000.0, parameters);
  const std::array left{1.0, -0.5};
  const std::array right{-0.75, 0.25};
  std::array<double, 2> leftOut{}, rightOut{};
  const double* const inputs[]{left.data(), right.data()};
  double* const outputs[]{leftOut.data(), rightOut.data()};
  delay.Process(inputs, outputs, 2, 2, 2, parameters);
  Require(left == leftOut && right == rightOut, "Width preserves the original dry channels");
}

void CheckDelayMeterSource()
{
  diffusion::EffectProcessor processor;
  diffusion::EffectProcessor::Parameters parameters;
  parameters.delay = {50.0, 0.0, 100.0};
  parameters.delay.widthPercent = 0.0;
  parameters.reverbEnabled = false;
  processor.Reset(48000.0, parameters);

  for (int frame = 0; frame <= 2400; ++frame)
  {
    Stereo delayReturn{};
    const Stereo input = frame == 0 ? Stereo{1.0, 0.0} : Stereo{};
    const auto output = processor.ProcessFrame(input, false, &delayReturn);
    const Stereo expectedReturn = frame == 2400 ? Stereo{0.5, 0.5} : Stereo{};
    const Stereo expectedOutput = frame == 0 ? Stereo{0.5, 0.0} :
                                  frame == 2400 ? Stereo{0.25, 0.25} : Stereo{};
    Require(delayReturn == expectedReturn, "The stereo imager probe receives only post-Width delay audio");
    Require(output == expectedOutput, "Tapping the delay for metering leaves the stereo mix intact");
  }
}

void CheckStableFeedback()
{
  DelayLine delay;
  Parameters parameters{250.0, 90.0, 100.0};
  parameters.timeMode = TimeMode::Sync;
  delay.Reset(1000.0, parameters);
  for (int frame = 0; frame < 25000; ++frame)
  {
    if (frame % 41 == 0)
    {
      const int change = frame / 41;
      parameters.pingPong = change % 4 < 2;
      parameters.widthPercent = (change % 11) * 10.0;
      parameters.tempoBpm = (change % 370) + 1.0;
      parameters.division = static_cast<Division>(change % static_cast<int>(Division::Count));
      parameters.transition = static_cast<Transition>(change % 3);
      delay.SetParameters(parameters);
    }
    const double input = frame % 73 == 0 ? std::numeric_limits<double>::infinity() : std::sin(frame * 0.01);
    const Stereo wet = delay.ProcessFrame({input, 1.0}).wet;
    for (double tap : wet)
      Require(std::isfinite(tap) && std::abs(tap) <= 10.000000001, "Stable finite feedback");
  }
}
} // namespace

int main()
{
  try
  {
    CheckTimeModes();
    CheckTransitions();
    CheckFirstBlockTempo();
    CheckStereoFeedback();
    CheckWidth();
    CheckDelayMeterSource();
    CheckStableFeedback();
    std::cout << "Delay mode C++20 checks passed.\n";
  }
  catch (const std::exception& error)
  {
    std::cerr << error.what() << '\n';
    return EXIT_FAILURE;
  }
}
