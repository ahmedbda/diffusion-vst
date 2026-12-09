#include "../src/Reverb.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <new>
#include <numbers>
#include <vector>

namespace
{
using diffusion::Reverb;
using Type = Reverb::Type;
using Stereo = std::array<double, 2>;
constexpr Stereo kSilence{};
constexpr std::array kTypes{Type::Diffuse, Type::Room, Type::Hall, Type::Shimmer};
std::size_t allocations = 0;

void Require(bool condition, const char* message)
{
  if (!condition)
  {
    std::cerr << message << '\n';
    std::exit(EXIT_FAILURE);
  }
}

double Amplitude(const Stereo& frame)
{
  Require(std::isfinite(frame[0]) && std::isfinite(frame[1]), "Reverb produced a non-finite sample");
  return std::max(std::abs(frame[0]), std::abs(frame[1]));
}

double Energy(const Stereo& frame)
{
  return frame[0] * frame[0] + frame[1] * frame[1];
}

void CheckImpulseAndInvalidation(Reverb& reverb, int rate, Type type, double onset)
{
  reverb.Reset(rate, 2.4, 45.0, type);
  const auto preparedAllocations = allocations;
  const int onsetSample = static_cast<int>(std::round(onset * rate));
  double leftEnergy = 0.0, rightEnergy = 0.0, dot = 0.0;
  for (int i = 0; i < rate / 3; ++i)
  {
    const double input = i == 0 ? 1.0 : 0.0;
    const auto wet = reverb.ProcessFrame(input, input);
    if (i < onsetSample)
      Require(wet == kSilence, "A dry or prematurely delayed sample appeared");
    if (i == onsetSample)
      Require(Amplitude(wet) > 0.005, "Expected first reflection is absent");
    leftEnergy += wet[0] * wet[0];
    rightEnergy += wet[1] * wet[1];
    dot += wet[0] * wet[1];
  }
  Require(leftEnergy > 0.005 && rightEnergy > 0.005, "Reverb lost energy in one channel");
  Require(std::abs(dot) < 0.8 * std::sqrt(leftEnergy * rightEnergy), "Stereo reflections collapsed");

  reverb.Invalidate();
  for (int i = 0; i < rate / 2; ++i)
    Require(reverb.ProcessFrame(0.0, 0.0) == kSilence, "Invalidated history leaked into the next tail");
  Require(allocations == preparedAllocations, "Audio frames allocated memory");
}

std::vector<Stereo> ToneResponse(int rate, double frequency, Type type)
{
  Reverb reverb;
  reverb.Reset(rate, 4.5, 25.0, type);
  std::vector<Stereo> audio;
  audio.reserve(2 * rate);
  for (int i = 0; i < 2 * rate; ++i)
  {
    const double envelope = std::clamp(std::min(i, rate - i) / (0.15 * rate), 0.0, 1.0);
    const double tone = 0.35 * envelope * std::sin(2.0 * std::numbers::pi * frequency * i / rate);
    audio.push_back(reverb.ProcessFrame(tone, tone));
  }
  return audio;
}

double BandEnergy(const std::vector<Stereo>& signal, int rate, double frequency, double start, double end)
{
  const auto beginning = static_cast<std::size_t>(start * rate);
  const auto length = static_cast<std::size_t>((end - start) * rate);
  double energy = 0.0;
  for (double offset = -30.0; offset <= 30.0; offset += static_cast<double>(rate) / length)
  {
    const double angle = 2.0 * std::numbers::pi * (frequency + offset) / rate;
    const double rotation = 2.0 * std::cos(angle);
    Stereo recent{}, previous{};
    for (std::size_t i = 0; i < length; ++i)
    {
      const double weight = 0.5 - 0.5 * std::cos(2.0 * std::numbers::pi * i / length);
      for (std::size_t channel = 0; channel < recent.size(); ++channel)
      {
        const double current = weight * signal[beginning + i][channel] +
                               rotation * recent[channel] - previous[channel];
        previous[channel] = recent[channel];
        recent[channel] = current;
      }
    }

    for (std::size_t channel = 0; channel < recent.size(); ++channel)
      energy += recent[channel] * recent[channel] + previous[channel] * previous[channel] -
                rotation * recent[channel] * previous[channel];
  }
  return energy / (static_cast<double>(length) * length);
}

void CheckOctave(int rate, double frequency)
{
  const auto hall = ToneResponse(rate, frequency, Type::Hall);
  const auto shimmer = ToneResponse(rate, frequency, Type::Shimmer);
  const double fundamental = BandEnergy(shimmer, rate, frequency, 0.4, 0.9);
  const double pitched = BandEnergy(shimmer, rate, 2.0 * frequency, 0.4, 0.9);
  const double octaveTail = BandEnergy(shimmer, rate, 2.0 * frequency, 1.1, 1.6);
  const double hallTail = BandEnergy(hall, rate, 2.0 * frequency, 1.1, 1.6);
  Require(fundamental > 1e-5 && pitched > 0.01 * fundamental, "Shimmer did not create an audible octave band");
  Require(octaveTail > 1e-6 && octaveTail > 50.0 * hallTail, "Shimmer octave failed to ring into the tail");
  std::cout << rate << " Hz, " << frequency << " Hz tone, octave/fundamental while driven " << pitched / fundamental
            << ", octave tail energy " << octaveTail << ", Hall comparison " << hallTail << '\n';
}

void CheckTransitionsAndStability(int rate)
{
  Reverb switched;
  switched.Reset(rate, 8.0, 0.0, Type::Hall);
  const auto firstRoomFrame = static_cast<int>(std::round(0.0069 * rate));
  const auto fadeFrames = static_cast<int>(std::round(0.020 * rate));
  const auto preparedAllocations = allocations;
  for (int i = 0; i < rate / 4; ++i)
    switched.ProcessFrame(i == 0 ? 1.0 : 0.0, i == 0 ? 1.0 : 0.0);
  switched.SetParameters(8.0, 0.0, Type::Room);
  for (int i = 0; i < fadeFrames - 1; ++i)
    switched.ProcessFrame(0.0, 0.0);
  Require(switched.ProcessFrame(1.0, 1.0) == kSilence, "Type change did not cross zero output");
  for (int i = 1; i < firstRoomFrame; ++i)
    Require(switched.ProcessFrame(0.0, 0.0) == kSilence, "An old algorithm's tail leaked across a type change");
  Require(Amplitude(switched.ProcessFrame(0.0, 0.0)) > 0.05, "Room did not begin at its own reflection time");

  for (Type type : kTypes)
  {
    switched.SetParameters(8.0, 0.0, type);
    double peak = 0.0;
    double energy = 0.0;
    for (int i = 0; i < 2 * rate; ++i)
    {
      const double left = std::sin(2.0 * std::numbers::pi * 147.0 * i / rate);
      const double right = std::sin(2.0 * std::numbers::pi * 274.0 * i / rate);
      if (i >= rate && i % 107 == 0)
      {
        const bool bright = i % 2 == 0;
        switched.SetParameters(bright ? 8.0 : 0.3, bright ? 0.0 : 100.0, type);
      }
      const auto wet = switched.ProcessFrame(left, right);
      peak = std::max(peak, Amplitude(wet));
      energy += Energy(wet);
    }
    Require(peak > 0.1 && peak < 4.0 && energy > 0.01 * rate, "Unstable or inaudible automated reverb");
    switched.ProcessFrame(std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::infinity());
    switched.SetParameters(0.3, 0.0, type);
    // Let the old feedback decay before measuring the shortest new tail.
    for (int i = 0; i < 3 * rate; ++i)
      Require(Amplitude(switched.ProcessFrame(0.0, 0.0)) < 4.0, "Invalid input poisoned feedback history");
    Require(Amplitude(switched.ProcessFrame(0.0, 0.0)) < 1e-8, "Short automated tail did not decay");
  }
  Require(allocations == preparedAllocations, "Algorithm change allocated memory");
}

void CheckTailEstimate(Type type)
{
  constexpr int rate = 48000;
  Reverb reverb;
  reverb.Reset(rate, 8.0, 0.0, type);
  double lastPeak = 0.0;
  const int tail = static_cast<int>(Reverb::TailSeconds(8.0, type) * rate);
  for (int i = 0; i < tail + rate / 4; ++i)
  {
    const auto wet = reverb.ProcessFrame(i == 0 ? 1.0 : 0.0, 0.0);
    if (i >= tail)
      lastPeak = std::max(lastPeak, Amplitude(wet));
  }
  Require(lastPeak < 1e-6, "Reported tail ended before the impulse had decayed to -120 dBFS");
}
} // namespace

void* operator new(std::size_t size)
{
  if (void* data = std::malloc(std::max(size, std::size_t{1})))
  {
    ++allocations;
    return data;
  }
  throw std::bad_alloc();
}

void operator delete(void* data) noexcept { std::free(data); }
void operator delete(void* data, std::size_t) noexcept { std::free(data); }

int main()
{
  Reverb reverb;
  constexpr std::array onset{0.0296, 0.0069, 0.0217, 0.0377};
  for (int rate : {44100, 48000, 88200, 96000})
  {
    for (std::size_t i = 0; i < kTypes.size(); ++i)
      CheckImpulseAndInvalidation(reverb, rate, kTypes[i], onset[i]);
    CheckTransitionsAndStability(rate);
  }

  CheckOctave(48000, 220.0);
  CheckOctave(48000, 277.18);
  CheckOctave(96000, 329.63);
  for (Type type : kTypes)
    CheckTailEstimate(type);
  std::cout << "Reverb modes, algorithm transitions, and tails passed.\n";
}
