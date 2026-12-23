// CTAGDRC's compressor without its plugin wrapper, after ../../upstream/ctagdrc/Source/dsp:
//
//   Copyright (C) 2020 Phillip Lamp <https://github.com/p-hlp/CTAGDRC>
//   GPL-3.0-or-later
//
// The design is that of Giannoulis, Massberg and Reiss, "Digital Dynamic Range
// Compressor Design - A Tutorial and Analysis"; the lookahead's idea is Daniel
// Rudrich's (SimpleCompressor). Different from the original: see README.md.
#include <algorithm>
#include <vector>
#include "fx_api.hpp"

namespace {
using namespace fx;

inline double decibelsToGain(double db) { return std::exp(db * 0.11512925464970229); }
inline double gainToDecibels(double gain) { return 8.685889638065037 * std::log(gain); }

class GainComputer {
 public:
  void set(double newThreshold, double ratio, double newKnee) {
    threshold = newThreshold;
    slope = ratio > 23.9 ? -1.0 : 1.0 / ratio - 1.0;
    knee = newKnee;
    kneeHalf = 0.5 * newKnee;
  }

  double applyCompression(double levelInDecibels) const {
    const double overshoot = levelInDecibels - threshold;
    if (overshoot <= -kneeHalf) return 0.0;
    if (overshoot <= kneeHalf) return 0.5 * slope * (overshoot + kneeHalf) * (overshoot + kneeHalf) / knee;
    return slope * overshoot;
  }

 private:
  double threshold = -20, slope = -0.5, knee = 6, kneeHalf = 3;
};

/// Attack and release times from the ratio of peak to RMS, averaged over the
/// last 512 samples (at 48 kHz) and renewed every 128: what the original does
/// once a block, at a block of 512.
class CrestFactor {
 public:
  void prepare(double sampleRate) {
    a1 = std::exp(-1.0 / (sampleRate * 0.2));
    b1 = 1 - a1;
    hop = std::max(1, int(sampleRate * 128 / 48000 + 0.5));
    reset();
  }

  void reset() {
    peakState = rmsState = 0;
    count = 0;
    at = 0;
    for (double& c : inverse) c = 0;
    for (int& n : heard) n = 0;
  }

  /// True when there are new times.
  bool process(double x) {
    const double s = x * x;
    if (peakState <= 0) peakState = s;
    if (rmsState <= 0) rmsState = s;
    peakState = std::max(s, a1 * peakState + b1 * s);
    rmsState = a1 * rmsState + b1 * s;
    // Below this is silence: the times stay as they are.
    if (peakState > 1e-20) {
      inverse[at] += rmsState / peakState;
      ++heard[at];
    } else {
      peakState = rmsState = 0;
    }
    if (++count < hop) return false;
    count = 0;
    double sum = 0;
    int n = 0;
    for (int i = 0; i < 4; ++i) sum += inverse[i], n += heard[i];
    at = (at + 1) & 3;
    inverse[at] = 0;
    heard[at] = 0;
    if (!n) return false;
    attack = 2 * maxAttackTime * sum / n;
    release = 2 * maxReleaseTime * sum / n - attack;
    return true;
  }

  double attack = 0, release = 0.14;  // seconds

 private:
  static constexpr double maxAttackTime = 0.08, maxReleaseTime = 1.0;
  double a1 = 0, b1 = 0, peakState = 0, rmsState = 0;
  double inverse[4] = {};
  int heard[4] = {};
  int count = 0, hop = 128, at = 0;
};

/// Delays the gain reduction, and fades each fall of it in over the delay.
class LookAhead {
 public:
  explicit LookAhead(int samples) : delayInSamples(samples), buffer(samples + 1) {}

  double process(double sample) {
    const int size = int(buffer.size());
    buffer[write] = sample;
    // Back from the newest sample, along a line that reaches 0 after the
    // delay, until something already lies below it.
    const double slope = -sample / delayInSamples;
    double nextValue = sample + slope;
    for (int i = 1, index = write; i <= delayInSamples; ++i) {
      if (--index < 0) index += size;
      if (buffer[index] <= nextValue) break;
      buffer[index] = nextValue;
      nextValue += slope;
    }
    if (++write == size) write = 0;
    return buffer[write];
  }

  void reset() { std::fill(buffer.begin(), buffer.end(), 0.0); }

 private:
  int delayInSamples, write = 0;
  std::vector<double> buffer;
};

class DelayLine {
 public:
  explicit DelayLine(int samples) : buffer(samples + 1) {}
  float process(float x) {
    buffer[write] = x;
    if (++write == int(buffer.size())) write = 0;
    return buffer[write];
  }
  void reset() { std::fill(buffer.begin(), buffer.end(), 0.f); }

 private:
  int write = 0;
  std::vector<float> buffer;
};

class BusCompressor {
 public:
  explicit BusCompressor(double sampleRate)
      : rate(sampleRate), delayInSamples(int(0.005 * sampleRate)), lookahead(delayInSamples), delayL(delayInSamples), delayR(delayInSamples) {
    crestFactor.prepare(sampleRate);
    // The original moves 3 % of the way with every block: 350 ms at 512 samples and 48 kHz.
    autoMakeupStep = 1 - std::pow(1 - 0.03, 48000.0 / (512 * sampleRate));
    peakFall = std::exp(-1 / (0.3 * sampleRate));
    for (Smooth* s : {&input, &makeup, &autoOn, &mix}) s->setTime(sampleRate, 0.015);
  }

  void setParam(int id, double value) { values[id] = value; }

  void paramsChanged() {
    gainComputer.set(values[P::threshold], values[P::ratio], values[P::knee]);
    if (values[P::autoAttack] < 0.5) alphaAttack = alpha(values[P::attack] * 0.001);
    if (values[P::autoRelease] < 0.5) alphaRelease = alpha(values[P::release] * 0.001);
    input.set(decibelsToGain(values[P::input]));
    makeup.set(values[P::makeup]);
    autoOn.set(values[P::autoMakeup]);
    mix.set(values[P::mix]);
  }

  int latency() const { return values[P::lookahead] > 0.5 ? delayInSamples : 0; }

  void process(const float* const* in, float* const* out, int n) {
    const bool autoAttack = values[P::autoAttack] > 0.5, autoRelease = values[P::autoRelease] > 0.5, ahead = values[P::lookahead] > 0.5;
    for (int i = 0; i < n; ++i) {
      const float g = float(input.next());
      float l = in[0][i] * g, r = in[1][i] * g;
      const double level = std::max(std::fabs(l), std::fabs(r));

      if (crestFactor.process(level)) {
        if (autoAttack) alphaAttack = alpha(crestFactor.attack);
        if (autoRelease) alphaRelease = alpha(crestFactor.release);
      }

      const double attenuation = gainComputer.applyCompression(gainToDecibels(std::max(level, 1e-6)));
      const double a = attenuation < state ? alphaAttack : alphaRelease;
      state = a * state + (1 - a) * attenuation;
      autoMakeup += autoMakeupStep * (-state - autoMakeup);

      double gain = lookahead.process(state);
      const float lateL = delayL.process(l), lateR = delayR.process(r);
      if (ahead) l = lateL, r = lateR;
      else gain = state;

      const float wet = float(mix.next());
      const float w = wet * float(decibelsToGain(gain + makeup.next() + autoOn.next() * autoMakeup)) + (1 - wet);
      out[0][i] = l * w;
      out[1][i] = r * w;

      const float shown[4] = {in[0][i], in[1][i], out[0][i], out[1][i]};
      for (int c = 0; c < 4; ++c) peak[c] = std::max(std::fabs(shown[c]), peak[c] * peakFall);
      reduction = std::min(gain, reduction * double(peakFall));
    }
    state = flush(state);
    autoMakeup = flush(autoMakeup);
    reduction = flush(reduction);
    for (float& p : peak) p = flush(p);
  }

  void meters(float* m) const {
    for (int c = 0; c < 4; ++c) m[P::meter_inL + c] = float(gainToDecibels(std::max(peak[c], 1e-6f)));
    m[P::meter_reduction] = float(reduction);
  }

  void reset() {
    crestFactor.reset();
    lookahead.reset();
    delayL.reset();
    delayR.reset();
    state = autoMakeup = reduction = 0;
    for (float& p : peak) p = 0;
    for (Smooth* s : {&input, &makeup, &autoOn, &mix}) s->jump(s->target());
  }

 private:
  double alpha(double seconds) const { return seconds > 0 ? std::exp(-1.0 / (rate * seconds)) : 0.0; }

  double rate;
  int delayInSamples;
  double values[P::count] = {};
  GainComputer gainComputer;
  CrestFactor crestFactor;
  LookAhead lookahead;
  DelayLine delayL, delayR;
  Smooth input, makeup, autoOn, mix;
  double alphaAttack = 0, alphaRelease = 0, state = 0;
  double autoMakeup = 0, autoMakeupStep = 0;
  float peak[4] = {}, peakFall = 0;
  double reduction = 0;
};
}  // namespace

FX_EXPORT(BusCompressor);
