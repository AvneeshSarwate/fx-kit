// EQP-WDF-1A without its plugin wrapper: the network of a classic passive
// equaliser as wave digital filters. The circuit and its values are those of
// upstream's Source/EQP1A.h and EQP1A.cpp:
//
//   Copyright (C) 2023-2024 Alberto Barrera (ABSounds); GPL-3.0
//
// built on its Source/chowdsp_wdf.h, compiled as it is (Jatin Chowdhury, BSD-3-Clause).
//
// Different from it:
// - every control glides, also the frequency switches (the components move);
// - the network starts with the parts of the frequencies it says (upstream's
//   low band kept those of 20 Hz when it started at 60 Hz);
// - the 2x oversampling, there for the shape of the curve near the top, has a
//   half-band filter of this port's in place of JUCE's.
#include <algorithm>
#include <cmath>
#include "../../upstream/eqp-wdf-1a/Source/chowdsp_wdf.h"
#include "fx_api.hpp"

namespace {
using namespace fx;
namespace wdft = chowdsp::wdft;

/// Where the controls stand: pots from 0 to 1, components in farads and henries.
struct Settings { double loBoost, loCut, hiBoost, hiCut, hiWidth, lowC, peakC, cutC; };

class Network {
 public:
  void prepare(double sampleRate) {
    C1.prepare(sampleRate);
    L1.prepare(sampleRate);
    LoFreqC1.prepare(sampleRate);
    LoFreqC2.prepare(sampleRate);
    CHiCut.prepare(sampleRate);
  }

  void set(const Settings& s) {
    RBoostLo.setResistanceValue(s.loBoost * RBOOSTLO_MAX);
    RCutLo.setResistanceValue(s.loCut * RCUTLO_MAX);
    RBoostHi1.setResistanceValue((1 - s.hiBoost) * RBOOSTHI_MAX);
    RBoostHi2.setResistanceValue(s.hiBoost * RBOOSTHI_MAX);
    RCutHi1.setResistanceValue((1 - s.hiCut) * RCUTHI_MAX);
    RCutHi2.setResistanceValue(s.hiCut * RCUTHI_MAX);
    RQ.setResistanceValue(s.hiWidth * RQ_MAX);
    LoFreqC2.setCapacitanceValue(s.lowC);
    LoFreqC1.setCapacitanceValue(s.lowC / 30);
    C1.setCapacitanceValue(s.peakC);
    L1.setInductanceValue(RATIO_L1_C1 * s.peakC);
    CHiCut.setCapacitanceValue(s.cutC);
  }

  double process(double x) {
    Vin.setVoltage(x);
    Vin.incident(S3.reflected());
    S3.incident(Vin.reflected());
    return (wdft::voltage<double>(R3) - wdft::voltage<double>(J)) * 15.4882;  // makes up for the loss of the network
  }

  void reset() {
    C1.reset();
    L1.reset();
    LoFreqC1.reset();
    LoFreqC2.reset();
    CHiCut.reset();
  }

  static constexpr double RATIO_L1_C1 = 12e6;

 private:
  static constexpr double RBOOSTHI_MAX = 12e3, RQ_MAX = 3.9e3, RCUTHI_MAX = 1e3, RBOOSTLO_MAX = 8.2e3, RCUTLO_MAX = 110e3;
  template <class A, class B> using Series = wdft::WDFSeriesT<double, A, B>;
  template <class A, class B> using Parallel = wdft::WDFParallelT<double, A, B>;
  using Resistor = wdft::ResistorT<double>;
  using Capacitor = wdft::CapacitorT<double>;

  Resistor RBoostHi1{RBOOSTHI_MAX};
  // The high peak, across the lower part of its pot.
  Capacitor C1{1e-8};
  wdft::InductorT<double> L1{0.12};
  Resistor RQ{RQ_MAX}, RQ_offset{390};
  Series<Resistor, Resistor> SRQ{RQ, RQ_offset};
  Series<Capacitor, wdft::InductorT<double>> SCLc{C1, L1};
  Series<decltype(SCLc), decltype(SRQ)> C{SCLc, SRQ};
  Resistor RBoostHi2{1};
  // High cut.
  Resistor RCutHi1{RCUTHI_MAX}, RCutHi2{1};
  Capacitor CHiCut{68e-9};
  // Low cut, and the load the output is taken from.
  Capacitor LoFreqC1{2.2e-6 / 30};
  Resistor RCutLo{1};
  Parallel<Capacitor, Resistor> H{LoFreqC1, RCutLo};
  Resistor R2{1e3}, R3{10e3};
  Series<Resistor, Resistor> I{R2, R3};
  // Low boost.
  Resistor RBoostLo{1};
  Capacitor LoFreqC2{2.2e-6};
  Parallel<Resistor, Capacitor> J{RBoostLo, LoFreqC2};

  Parallel<decltype(C), Resistor> pCD{C, RBoostHi2};
  Parallel<Resistor, Capacitor> pFG{RCutHi2, CHiCut};
  Series<Resistor, decltype(pFG)> sEFG{RCutHi1, pFG};
  Series<decltype(H), decltype(I)> sHI{H, I};
  Parallel<decltype(sEFG), decltype(sHI)> pEFGHI{sEFG, sHI};
  Series<Resistor, decltype(pCD)> S1{RBoostHi1, pCD};
  Series<decltype(S1), decltype(pEFGHI)> S2{S1, pEFGHI};
  Series<decltype(S2), decltype(J)> S3{S2, J};
  wdft::IdealVoltageSourceT<double, decltype(S3)> Vin{S3};
};

/// Twice the rate and back through a linear-phase half-band filter: flat to
/// 20 kHz at 44.1 kHz, 80 dB down. 55 samples late.
constexpr int kHalf = 28;
struct HalfBand {
  float c[2 * kHalf];
  HalfBand() {
    const auto bessel = [](double x) {
      double sum = 1, term = 1;
      for (int k = 1; k < 40; ++k) sum += term *= (x / (2 * k)) * (x / (2 * k));
      return sum;
    };
    double sum = 0;
    for (int i = 0; i < 2 * kHalf; ++i) {
      const double t = i - kHalf + 0.5, u = t / kHalf;
      const double v = std::sin(M_PI * t) / (M_PI * t) * bessel(7.86 * std::sqrt(1 - u * u));
      c[i] = float(v);
      sum += v;
    }
    for (float& v : c) v = float(v / sum);
  }
};

class History {
 public:
  void push(float x) {
    if (--at < 0) at = kLength - 1;
    data[at] = data[at + kLength] = x;
  }
  float back(int n) const { return data[at + n]; }
  float filter(const HalfBand& h) const {
    float sum = 0;
    for (int i = 0; i < kHalf; ++i) sum += h.c[i] * (data[at + i] + data[at + 2 * kHalf - 1 - i]);
    return sum;
  }
  void clear() { std::fill(data, data + 2 * kLength, 0.f); }

 private:
  static constexpr int kLength = 2 * kHalf;
  float data[2 * kLength] = {};
  int at = 0;
};

struct Channel {
  Network network;
  History input, even, odd;

  float process(float x, const HalfBand& h) {
    input.push(x);
    // Far below hearing: keeps a dying tail out of the denormals.
    constexpr double floor = 1e-18;
    even.push(float(network.process(input.back(kHalf) + floor)));
    odd.push(float(network.process(input.filter(h) + floor)));
    return 0.5f * (even.back(kHalf - 1) + odd.filter(h));
  }

  void reset() {
    network.reset();
    input.clear();
    even.clear();
    odd.clear();
  }
};

class PassiveEq {
 public:
  explicit PassiveEq(double sampleRate) {
    for (Channel& c : channels) c.network.prepare(2 * sampleRate);
    for (Smooth& s : glide) s.setTime(sampleRate, 0.02);
    gain.setTime(sampleRate, 0.02);
  }

  void setParam(int id, double value) { values[id] = value; }

  void paramsChanged() {
    // The low pots glide along their taper, as most happens near their zero;
    // the components by ratio. The ends are those of upstream's controls.
    const auto pot = [&](int id) { return std::clamp(values[id] / 10, 1e-5, 1 - 1e-5); };
    constexpr double low[] = {2.2e-6, 1.1e-6, 560e-9, 330e-9}, cut[] = {270e-9, 135e-9, 68e-9};
    constexpr double peak[] = {3000, 4000, 5000, 8000, 10000, 12000, 16000};
    const double targets[] = {std::pow(pot(P::loBoost), 0.3), std::pow(pot(P::loCut), 0.3), pot(P::hiBoost), pot(P::hiCut), pot(P::hiWidth),
      std::log(low[int(values[P::loFreq])]),
      -std::log(2 * M_PI * peak[int(values[P::hiFreq])] * std::sqrt(Network::RATIO_L1_C1)),
      std::log(cut[int(values[P::hiCutFreq])])};
    for (int i = 0; i < kGlides; ++i) glide[i].set(targets[i]);
    gain.set(std::pow(10.0, values[P::output] / 20));
    moving = true;
  }

  void process(const float* const* in, float* const* out, int n) {
    for (int i = 0; i < n; ++i) {
      if (moving && countdown == 0) {
        moving = false;
        for (Smooth& s : glide) {
          if (std::fabs(s.skip(kStep) - s.target()) < 1e-6) s.jump(s.target());
          else moving = true;
        }
        apply();
      }
      if (++countdown == kStep) countdown = 0;
      const float g = float(gain.next());
      for (int c = 0; c < 2; ++c) out[c][i] = g * channels[c].process(in[c][i], half);
    }
  }

  void reset() {
    for (Smooth& s : glide) s.jump(s.target());
    gain.jump(gain.target());
    apply();
    moving = false;
    countdown = 0;
    for (Channel& c : channels) c.reset();
  }

  int latency() const { return 2 * kHalf - 1; }

 private:
  static constexpr int kGlides = 8, kStep = 16;

  void apply() {
    const auto taper = [](double u) { return std::pow(u, 1 / 0.3); };
    const Settings s{taper(glide[0].value()), taper(glide[1].value()), glide[2].value(), glide[3].value(), glide[4].value(),
      std::exp(glide[5].value()), std::exp(glide[6].value()), std::exp(glide[7].value())};
    for (Channel& c : channels) c.network.set(s);
  }

  double values[P::count] = {};
  Smooth glide[kGlides], gain;
  bool moving = false;
  int countdown = 0;
  HalfBand half;
  Channel channels[2];
};
}  // namespace

FX_EXPORT(PassiveEq);
