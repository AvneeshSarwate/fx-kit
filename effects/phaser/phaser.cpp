// ChowPhaser without its plugin wrapper, mono and stereo versions in one. The
// two filter stages are upstream's src/FBSection.h and src/PhaseSection.h,
// compiled as they are; what is around them is after src/SingleChannelPhaser.cpp,
// src/ChowPhaserPlugin.cpp and src/ChowPhaserStereo.cpp:
//
//   Copyright (c) 2020, jatinchowdhury18; BSD-3-Clause
#include "../../upstream/chow-phaser/src/FBSection.h"
#include "../../upstream/chow-phaser/src/PhaseSection.h"
#include "fx_api.hpp"

namespace {
using namespace fx;
constexpr float kPi = 3.14159265358979f;

/// A straight ramp of 50 ms to each new value, like juce::SmoothedValue.
class Ramp {
 public:
  explicit Ramp(double sampleRate) : length(int(0.05 * sampleRate)) {}
  void set(float v) {
    if (v == target) return;
    target = v;
    left = length;
    step = (target - value) / float(length);
  }
  void jump() { value = target; left = 0; }
  float next() {
    if (left <= 0) return target;
    value = --left > 0 ? value + step : target;
    return value;
  }

 private:
  int length, left = 0;
  float value = 0, target = 0, step = 0;
};

/// The controls, smoothed once for both channels.
struct Settings { float depth, skew, feedback, drive, dirt, thrash, modulation, stages; };

struct Channel {
  FBSection feedbackStage;
  PhaseSection stages;
  float light = 0;

  void reset(double sampleRate) {
    feedbackStage.reset(sampleRate);
    stages.reset(sampleRate);
  }

  void process(float x, float lfo, const Settings& s, float& modulated, float& plain) {
    // The light on a photoresistor, and its resistance.
    constexpr float maxDepth = 20.f;
    light = std::pow((lfo * s.depth + 1.f) / 2.f, s.skew) * 2.f - 1.f;
    const float r = 100000.f * std::pow((maxDepth + 0.1f - light * maxDepth) / 0.1f, -0.75f);
    feedbackStage.calcCoefs(r, -s.feedback);
    plain = feedbackStage.processSampleTanh(x, s.drive, s.dirt, s.thrash);
    stages.calcCoefs(r);
    modulated = s.modulation * stages.processSample(plain, s.stages) + (1.f - s.modulation) * plain;
  }
};

class Phaser {
 public:
  explicit Phaser(double sampleRate) : rate(sampleRate), depth(rate), skew(rate), feedback(rate), drive(rate), dirt(rate), thrash(rate),
      modulation(rate), stages(rate), frequency(rate), offset(rate), level(rate), wet(rate), gain(rate) {
    side.setTime(rate, 0.01);
  }

  void setParam(int id, double value) { values[id] = float(value); }

  void paramsChanged() {
    const bool fast = values[P::fast] > 0;
    frequency.set(values[P::rate] * (fast ? 10.f : 1.f));
    depth.set(values[P::depth] * (fast ? 0.8f : 1.f));
    skew.set(std::pow(2.f, values[P::skew]));
    feedback.set(values[P::feedback]);
    drive.set(values[P::drive]);
    dirt.set(values[P::dirt]);
    thrash.set(values[P::thrash]);
    modulation.set(std::fabs(values[P::modulation]));
    stages.set(values[P::stages]);
    offset.set(values[P::offset] * kPi / 180.f);
    level.set(values[P::level] > 0 ? 1.f - values[P::feedback] : 1.f);
    wet.set(values[P::mix]);
    gain.set(std::pow(10.f, values[P::output] / 20.f));
    side.set(values[P::modulation] >= 0 ? 1 : 0);
  }

  void process(const float* const* in, float* const* out, int n) {
    const bool wanted = values[P::stereo] > 0;
    const float ratio = values[P::ratio];
    for (int i = 0; i < n; ++i) {
      // Mono to stereo: out, over, and in again.
      if (stereo != wanted && (fade -= float(400 / rate)) <= 0) {
        stereo = wanted;
        channels[0].reset(rate);
        channels[1].reset(rate);
        fade = 0;
      } else if (stereo == wanted && fade < 1) {
        fade = std::min(1.f, fade + float(400 / rate));
      }
      const Settings s{depth.next(), skew.next(), feedback.next(), drive.next(), dirt.next(), thrash.next(), modulation.next(), stages.next()};
      const double turn = frequency.next() * 2 * kPi / rate;
      const float left = std::sin(float(phase) - kPi);
      const float behind = offset.next();
      float l, r;
      if (stereo) {
        const float right = std::sin(float(phase + drift) - behind - kPi);
        float plain;
        channels[0].process(in[0][i], left, s, l, plain);
        channels[1].process(in[1][i], right, s, r, plain);
      } else {
        float modulated, plain;
        channels[0].process(0.5f * (in[0][i] + in[1][i]), left, s, modulated, plain);
        const float at = float(side.next());
        l = at * plain + (1 - at) * modulated;
        r = at * modulated + (1 - at) * plain;
      }
      if ((phase += turn) >= 2 * kPi) phase -= 2 * kPi;
      // The right sweep's lead; at the same speed they come together again.
      if (ratio != 1.f) {
        drift += turn * (ratio - 1);
        if (drift > kPi) drift -= 2 * kPi;
        if (drift < -kPi) drift += 2 * kPi;
      } else if (drift != 0) {
        drift *= 1 - 5 / rate;
        if (std::fabs(drift) < 1e-6) drift = 0;
      }
      const float g = gain.next(), w = wet.next(), k = w * level.next() * fade;
      out[0][i] = g * ((1 - w) * in[0][i] + k * l);
      out[1][i] = g * ((1 - w) * in[1][i] + k * r);
    }
  }

  void reset() {
    channels[0].reset(rate);
    channels[1].reset(rate);
    for (Ramp* r : {&depth, &skew, &feedback, &drive, &dirt, &thrash, &modulation, &stages, &frequency, &offset, &level, &wet, &gain}) r->jump();
    side.jump(side.target());
    stereo = values[P::stereo] > 0;
    fade = 1;
    phase = drift = 0;
  }

  void meters(float* m) const {
    m[P::meter_left] = channels[0].light;
    m[P::meter_right] = channels[stereo ? 1 : 0].light;
  }

 private:
  double rate;
  float values[P::count] = {};
  Ramp depth, skew, feedback, drive, dirt, thrash, modulation, stages, frequency, offset, level, wet, gain;
  Smooth side;
  Channel channels[2];
  bool stereo = true;
  float fade = 1;
  double phase = 0, drift = 0;
};
}  // namespace

FX_EXPORT(Phaser);
