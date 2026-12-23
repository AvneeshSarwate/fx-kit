// Squeezer without its plugin wrapper. The side chain, the gain stages and the
// filters are the original files, compiled as they are; process() is that of
// ../../upstream/squeezer/Source/compressor.cpp, rewritten for this host:
//
//   Copyright (c) 2013-2020 Martin Zuther (http://www.mzuther.de/)
//   GPL-3.0-or-later
//
// Different from the original: see README.md.
#include <algorithm>
#include "fx_api.hpp"

#include "FrutHeader.h"
// Their fading state has to be flushed (Wasm has no flush-to-zero).
#define private public
#define protected public
#include "side_chain.h"
#include "frut/dsp/biquad_filter.h"
#include "frut/dsp/iir_filter_box.h"
#undef private
#undef protected
#include "frut/dsp/biquad_filter.cpp"
#include "frut/dsp/iir_filter_box.cpp"

namespace {
using namespace fx;

// The original's 0 dB is 20 dB below full scale. Here levels are full scale's.
constexpr double CrestFactor = 20.0;
// Upward expansion in a feedback loop has no end of its own.
constexpr double MaximumBoost = 24.0;
constexpr int Slice = 32;

class CharacterCompressor {
 public:
  explicit CharacterCompressor(double sampleRate)
      : side{SideChain(int(sampleRate)), SideChain(int(sampleRate))}, highpass(2, sampleRate), lowpass(2, sampleRate) {
    for (Smooth* s : {&threshold, &trim, &makeup}) s->setTime(sampleRate, 0.015);
    for (Smooth* s : {&autoOn, &mix}) s->setTime(sampleRate, 0.015);
    peakFall = std::exp(-1 / (0.3 * sampleRate));
  }

  void setParam(int id, double value) {
    if (values[id] == value && known[id]) return;
    values[id] = value;
    known[id] = true;
    const int whole = int(std::lround(value));
    for (SideChain& s : side) {
      switch (id) {
        case P::detector: s.setRmsWindowSize(whole ? 30.0 : 0.0); break;
        case P::curve: s.setCurve(whole); break;
        case P::stage: s.setGainStage(whole); break;
        case P::ratio: s.setRatio(value < 1 ? 1 / value : value); break;
        case P::knee: s.setKneeWidth(value); break;
        case P::attack: s.setAttackRate(value); break;
        case P::release: s.setReleaseRate(whole); break;
      }
    }
    switch (id) {
      case P::threshold: threshold.set(value + CrestFactor); break;
      case P::trim: trim.set(value); break;
      case P::makeup: makeup.set(value); break;
      case P::autoMakeup: autoOn.set(value); break;
      case P::mix: mix.set(value); break;
      case P::link: linkOther = 0.5 * value; break;
      case P::highpass:
        if ((whole > 20) != useHighpass) highpass.resetDelays();
        useHighpass = whole > 20;
        highpass.passFilterSecondOrder(whole, 0.707, false);
        break;
      case P::lowpass:
        if ((whole < 15000) != useLowpass) lowpass.resetDelays();
        useLowpass = whole < 15000;
        lowpass.passFilterSecondOrder(whole, 0.707, true);
        break;
    }
  }

  void process(const float* const* in, float* const* out, int n) {
    const bool feedForward = values[P::design] < 0.5, external = values[P::external] > 0.5, listen = values[P::listen] > 0.5, upward = values[P::ratio] < 1;
    for (int i = 0; i < n; ++i) {
      if (countdown == 0) control();
      --countdown;

      double sideSamples[2];
      for (int c = 0; c < 2; ++c) {
        double x;
        if (feedForward) {
          x = in[external ? 2 + c : c][i];
        } else if (external) {
          x = in[2 + c][i] * SideChain::decibel2level(-reductionWithMakeup[c]);
        } else {
          x = outputs[c];
        }
        if (useHighpass) highpass.processSample(x, c);
        if (useLowpass) lowpass.processSample(x, c);
        sideSamples[c] = x;
      }

      const double on = autoOn.next(), wet = mix.next();
      for (int c = 0; c < 2; ++c) {
        const double level = std::fabs(sideSamples[c] * (1.0 - linkOther)) + std::fabs(sideSamples[1 - c] * linkOther);
        side[c].processSample(SideChain::level2decibel(level) + CrestFactor + inputTrim);
      }
      for (int c = 0; c < 2; ++c) {
        // Asked twice a sample, as in the original: the optical stage moves with each.
        reduction[c] = side[c].getGainReduction(false);
        reductionWithMakeup[c] = side[c].getGainReduction(true);
        double change = -(reduction[c] + on * (reductionWithMakeup[c] - reduction[c]));
        if (upward) change = std::min(-change, MaximumBoost);
        const double dry = in[c][i];
        outputs[c] = dry * SideChain::decibel2level(change) * makeupGain;
        out[c][i] = float(listen ? sideSamples[c] : outputs[c] * wet + dry * (1 - wet));
        peak[c] = std::max(std::fabs(in[c][i]), peak[c] * peakFall);
        peak[2 + c] = std::max(std::fabs(out[c][i]), peak[2 + c] * peakFall);
      }
    }

    for (SideChain& s : side) {
      for (double* x : {&s.dGainReduction, &s.dGainReductionIntermediate, &s.dDetectorOutputLevelSquared, &s.gainStageOptical.dGainReduction}) *x = flush(*x);
    }
    for (auto* f : {&highpass, &lowpass}) {
      for (auto* a : {&f->x1_, &f->x2_, &f->y1_, &f->y2_}) for (double& x : a->items) x = flush(x);
    }
    for (float& p : peak) p = flush(p);
  }

  void meters(float* m) const {
    for (int c = 0; c < 4; ++c) m[P::meter_inL + c] = 20 * std::log10(std::max(peak[c], 1e-6f));
    const double sign = values[P::ratio] < 1 ? 1 : -1;
    for (int c = 0; c < 2; ++c) m[P::meter_changeL + c] = float(sign * std::min(reduction[c], sign > 0 ? MaximumBoost : 200.0));
  }

  void reset() {
    for (SideChain& s : side) {
      s.dGainReduction = s.dGainReductionIdeal = s.dGainReductionIntermediate = s.dDetectorOutputLevelSquared = 0;
      s.gainStageFET.reset(0);
      s.gainStageOptical.reset(0);
    }
    highpass.resetDelays();
    lowpass.resetDelays();
    for (int c = 0; c < 2; ++c) reduction[c] = reductionWithMakeup[c] = outputs[c] = 0;
    for (float& p : peak) p = 0;
    for (Smooth* s : {&threshold, &trim, &makeup, &autoOn, &mix}) s->jump(s->target());
    countdown = 0;
  }

 private:
  /// The controls that would click, moved in small steps.
  void control() {
    countdown = Slice;
    const auto step = [](Smooth& s) {
      if (std::fabs(s.target() - s.value()) < 1e-3) s.jump(s.target());
      return s.skip(Slice);
    };
    const double t = step(threshold);
    if (t != side[0].dThreshold) for (SideChain& s : side) s.setThreshold(t);
    inputTrim = step(trim);
    makeupGain = SideChain::decibel2level(step(makeup));
  }

  SideChain side[2];
  frut::dsp::IirFilterBox highpass, lowpass;
  bool useHighpass = false, useLowpass = false, known[P::count] = {};
  double values[P::count] = {};
  Smooth threshold, trim, makeup, autoOn, mix;
  double inputTrim = 0, makeupGain = 1, linkOther = 0.5;
  double reduction[2] = {}, reductionWithMakeup[2] = {}, outputs[2] = {};
  int countdown = 0;
  float peak[4] = {}, peakFall = 0;
};
}  // namespace

FX_EXPORT(CharacterCompressor);
