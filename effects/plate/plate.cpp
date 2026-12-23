// Plateau, a plate reverb after Dattorro (1997), without the module around it.
// From ../../upstream/valley-rack/src/Plateau and ../../upstream/valley-rack/src/dsp:
//
//   ValleyRackFree
//   Copyright (C) 2020, Valley Audio Soft, Dale Johnson
//   GPL-3.0-or-later; the full text is in ../../upstream/valley-rack/LICENSE-GPLv3.txt
//
// The structure, delay lengths, taps, gains and mappings are the original's;
// 10 V there is 1.0 here. What differs is listed in README.md.
#include <algorithm>
#include <vector>
#include "fx_api.hpp"

namespace {
using namespace fx;

constexpr double kPi = 3.14159265358979323846;

/// A value that follows its target as a knob does in the original's host
/// (a time constant of 1/60 s), and that arrives.
class Glide {
 public:
  void rate(double r) { k_ = 1.0 - std::exp(-60.0 / r); }
  void set(double t) { target_ = t; }
  void jump() { value = target_; }
  bool moving() const { return value != target_; }
  double next() {
    if (value == target_) return value;
    value += (target_ - value) * k_;
    if (std::fabs(target_ - value) <= 1e-6 * std::fabs(target_) + 1e-9) value = target_;
    return value;
  }
  double value = 0;

 private:
  double k_ = 0.001, target_ = 0;
};

/// InterpDelay
class Delay {
 public:
  double input = 0, output = 0;
  void allocate(double length) { buffer_.assign(size_t(length) + 2, 0.0); }

  void process() {
    const int length = int(buffer_.size());
    buffer_[w_] = input;
    int r = w_ - t_;
    if (r < 0) r += length;
    if (++w_ == length) w_ = 0;
    int older = r - 1;
    if (older < 0) older += length;
    output = buffer_[r] + f_ * (buffer_[older] - buffer_[r]);
  }

  double tap(int i) const {
    int j = w_ - i;
    if (j < 0) j += int(buffer_.size());
    return buffer_[j];
  }

  void setTime(double time) {
    time = std::clamp(time, 0.0, double(buffer_.size()) - 1.0);
    t_ = int(time);
    f_ = time - t_;
  }

  void clear() {
    std::fill(buffer_.begin(), buffer_.end(), 0.0);
    input = output = 0;
  }

 private:
  std::vector<double> buffer_ = std::vector<double>(2);
  int w_ = 0, t_ = 0;
  double f_ = 0;
};

/// AllpassFilter
struct Allpass {
  double gain = 0, output = 0;
  Delay delay;

  double process(double input) {
    const double sum = flush(input + delay.output * gain);
    output = delay.output - sum * gain;
    delay.input = sum;
    delay.process();
    return output;
  }

  void clear() {
    output = 0;
    delay.clear();
  }
};

/// OnePoleLPFilter
struct Lowpass {
  double b = 0, z = 0;
  void cutoff(double hz, double rate) { b = std::exp(-2 * kPi * hz / rate); }
  double process(double x) { return z = flush((1.0 - b) * x + b * z); }
};

/// OnePoleHPFilter
struct Highpass {
  double a = 1, b = 0, x1 = 0, y1 = 0;
  void cutoff(double hz, double rate) {
    b = std::exp(-2 * kPi * hz / rate);
    a = (1.0 + b) / 2.0;
  }
  double process(double x) {
    y1 = flush(a * (x - x1) + b * y1);
    x1 = x;
    return y1;
  }
  void clear() { x1 = y1 = 0; }
};

/// TriSawLFO
class Lfo {
 public:
  double step = 0;
  void set(double increment, double turn) {
    increment_ = increment;
    turn_ = std::clamp(turn, 0.0001, 0.999);
    rise_ = 1.0 / turn_;
    fall_ = -1.0 / (1.0 - turn_);
  }
  double process() {
    if (step > 1.0) {
      step -= 1.0;
      rising_ = true;
    }
    if (step >= turn_) rising_ = false;
    const double y = rising_ ? step * rise_ : step * fall_ - fall_;
    step += increment_;
    return 2.0 * y - 1.0;
  }

 private:
  double increment_ = 0, turn_ = 0.5, rise_ = 2, fall_ = -2;
  bool rising_ = true;
};

/// tanhDriveSignal
inline float softClip(float x) {
  if (x < -1.25f) return -1.f;
  if (x < -0.75f) return -(x * (-2.5f - x) - 0.5625f);
  if (x > 1.25f) return 1.f;
  if (x > 0.75f) return x * (2.5f - x) - 0.5625f;
  return x;
}

class Plate {
 public:
  explicit Plate(double sampleRate) : rate(sampleRate) {
    // The original's tank is laid out for 44.1 kHz at most, so at 48 kHz it is
    // 8 % shorter than its numbers say. Above that it stays as at 48 kHz.
    const double tankRate = rate <= 48000 ? std::min(rate, 44100.0) : rate * 44100.0 / 48000.0;
    scale = tankRate / 29761.0;
    fadeStep = 1.0 / tankRate;

    for (int side = 0; side < 2; ++side) {
      Side& s = sides[side];
      const double excursion = 9.0e-3 * rate;
      s.apf1.delay.allocate(kTimes[side][0] * 4.0 * scale + excursion);
      s.delay1.allocate(kTimes[side][1] * 4.0 * scale);
      s.apf2.delay.allocate(kTimes[side][2] * 4.0 * scale + excursion);
      s.delay2.allocate(kTimes[side][3] * 4.0 * scale);
      s.outBlock.cutoff(20.0, tankRate);
      s.inBlock.cutoff(20.0, tankRate);
    }
    for (int i = 0; i < 7; ++i) taps[i] = int(kTaps[i] * scale);

    preDelay.allocate(0.5 * rate + 1);
    for (int i = 0; i < 4; ++i) {
      const double time = kInputTimes[i] * rate / 29761.0;
      inputApf[i].delay.allocate(time);
      inputApf[i].delay.setTime(time);
      inputApf[i].gain = i < 2 ? 0.75 : 0.625;
    }
    for (Glide& g : glides) g.rate(rate);
    // These move once in eight samples.
    for (int i = kSlow; i < kGlides; ++i) glides[i].rate(rate / 8);
  }

  void setParam(int id, double v) {
    switch (id) {
      case P::preDelay: glides[kPre].set(v * 0.001 * rate); break;
      case P::inLowCut: glides[kInLow].set(std::log(v)); break;
      case P::inHighCut: glides[kInHigh].set(std::log(v)); break;
      case P::send: glides[kSend].set(std::pow(10.0, v / 20.0)); break;
      case P::diffuse: glides[kDiffuse].set(v); break;
      case P::size: size = v; break;
      case P::tuned: tuned = v > 0.5; break;
      case P::pitch: pitch = v; break;
      case P::decay: {
        const double left = 1.0 - (0.1 + 0.8999 * v);
        decay = 1.0 - left * left;
        break;
      }
      case P::diffusion: glides[kDiffusion].set(0.7 * v); break;
      case P::hold: hold = v > 0.5; break;
      case P::clear: {
        const bool now = v > 0.5;
        if (now && !clearPressed && clearing == 0) clearing = -1;
        clearPressed = now;
        break;
      }
      case P::lowCut: glides[kLow].set(std::log(v)); break;
      case P::highCut: glides[kHigh].set(std::log(v)); break;
      case P::modRate: glides[kRate].set(v / rate); break;
      case P::modDepth: glides[kDepth].set(v * 0.001 * rate); break;
      case P::modShape: glides[kShape].set(0.001 + 0.998 * 0.5 * (v + 1.0)); break;
      case P::dry: glides[kDry].set(v); break;
      case P::wet: glides[kWet].set(v); break;
      case P::ceiling: soft = v > 0.5; break;
    }
    glides[kDecay].set(hold ? 1.0 : decay);
    glides[kSize].set(tuned ? 0.0025 * std::pow(2.0, (60.0 - pitch) / 12.0) : size);
  }

  void process(const float* const* in, float* const* out, int n) {
    for (int i = 0; i < n; ++i) {
      if (countdown == 0) {
        countdown = 8;
        for (int g = kSlow; g < kGlides; ++g) {
          if (!glides[g].moving()) continue;
          for (int k = g; k < kGlides; ++k) glides[k].next();
          slowControls();
          break;
        }
      }
      --countdown;

      const float left = std::clamp(in[0][i], -1.f, 1.f), right = std::clamp(in[1][i], -1.f, 1.f);
      if (clearing != 0) moveClear();

      // In: mono, filtered, delayed, diffused.
      const double send = glides[kSend].next() * clearGain;
      preDelay.input = inHighpass.process(inLowpass.process(sides[0].inBlock.process(left * send) + sides[1].inBlock.process(right * send)));
      if (glides[kPre].moving() || !preSet) {
        preDelay.setTime(glides[kPre].next());
        preSet = true;
      }
      preDelay.process();
      double x = preDelay.output;
      for (Allpass& a : inputApf) x = a.process(x);
      const double diffuse = glides[kDiffuse].next();
      tank(preDelay.output * (1.0 - diffuse) + x * diffuse);

      const double dry = glides[kDry].next(), wet = glides[kWet].next() * clearGain;
      for (int c = 0; c < 2; ++c) {
        const float y = float((c == 0 ? left : right) * dry + sides[c].out * wet);
        out[c][i] = soft ? softClip(y * 1.11f * 0.95f) * 0.9999f : std::clamp(y, -1.f, 1.f);
      }
    }
  }

  void reset() {
    for (Glide& g : glides) g.jump();
    slowControls();
    preDelay.setTime(glides[kPre].value);
    clearTails();
    for (Lfo& l : lfos) l.step = 0;
    fade = hold ? 0 : 1;
    clearing = countdown = 0;
    clearGain = 1;
  }

 private:
  enum { kPre, kSend, kDiffuse, kSize, kDecay, kDry, kWet, kInLow, kInHigh, kLow, kHigh, kDiffusion, kRate, kDepth, kShape, kGlides, kSlow = kInLow };

  // Dattorro's lengths, in samples at 29761 Hz.
  static constexpr double kTimes[2][4] = {{672, 4453, 1800, 3720}, {908, 4217, 2656, 3163}};
  static constexpr double kInputTimes[4] = {141, 107, 379, 277};
  static constexpr double kTaps[7] = {266, 2974, 1913, 1996, 1990, 187, 1066};

  struct Side {
    Allpass apf1, apf2;
    Delay delay1, delay2;
    Lowpass lowpass;
    Highpass highpass, inBlock, outBlock;
    double sum = 0, out = 0;
  };

  void slowControls() {
    inHighpass.cutoff(std::exp(glides[kInLow].value), rate);
    inLowpass.cutoff(std::exp(glides[kInHigh].value), rate);
    for (Side& s : sides) {
      s.highpass.cutoff(std::exp(glides[kLow].value), rate);
      s.lowpass.cutoff(std::exp(glides[kHigh].value), rate);
      s.apf1.gain = -glides[kDiffusion].value;
      s.apf2.gain = glides[kDiffusion].value;
    }
    static constexpr double kRates[4] = {1.0, 1.5, 1.2, 1.8};
    for (int i = 0; i < 4; ++i) lfos[i].set(glides[kRate].value * kRates[i], glides[kShape].value);
    depth = glides[kDepth].value;
  }

  /// Dattorro1997Tank::process, with the same input to both sides.
  void tank(double input) {
    const double sized = glides[kSize].next() * scale, decayNow = glides[kDecay].next();
    for (int side = 0; side < 2; ++side) {
      Side& s = sides[side];
      s.apf1.delay.setTime(lfos[2 * side].process() * depth + kTimes[side][0] * sized);
      s.apf2.delay.setTime(lfos[2 * side + 1].process() * depth + kTimes[side][2] * sized);
      s.delay1.setTime(kTimes[side][1] * sized);
      s.delay2.setTime(kTimes[side][3] * sized);

      s.delay1.input = s.apf1.process(s.sum + input);
      s.delay1.process();
      const double through = s.delay1.output;
      const double filtered = s.highpass.process(s.lowpass.process(through));
      s.delay2.input = s.apf2.process((through * (1.0 - fade) + filtered * fade) * decayNow);
      s.delay2.process();
    }
    sides[1].sum = sides[0].delay2.output * decayNow;
    sides[0].sum = sides[1].delay2.output * decayNow;

    for (int side = 0; side < 2; ++side) {
      Side &s = sides[side], &o = sides[1 - side];
      s.out = 0.5 * s.outBlock.process(s.apf1.output + s.delay1.tap(taps[0]) + s.delay1.tap(taps[1]) - s.apf2.delay.tap(taps[2]) +
                                       s.delay2.tap(taps[3]) - o.delay1.tap(taps[4]) - o.apf2.delay.tap(taps[5]) - o.delay2.tap(taps[6]));
    }
    // Held, the loop's filters are taken out, over about a second.
    fade = std::clamp(fade + (hold ? -fadeStep : fadeStep), 0.0, 1.0);
  }

  /// Down in 4 ms, empty, up in 4 ms.
  void moveClear() {
    clearGain += clearing / (0.004 * rate);
    if (clearing < 0 && clearGain <= 0) {
      clearTails();
      clearGain = 0;
      clearing = 1;
    } else if (clearing > 0 && clearGain >= 1) {
      clearGain = 1;
      clearing = 0;
    }
  }

  void clearTails() {
    inLowpass.z = 0;
    inHighpass.clear();
    preDelay.clear();
    for (Allpass& a : inputApf) a.clear();
    for (Side& s : sides) {
      s.apf1.clear();
      s.apf2.clear();
      s.delay1.clear();
      s.delay2.clear();
      s.lowpass.z = s.sum = s.out = 0;
      s.highpass.clear();
      s.inBlock.clear();
      s.outBlock.clear();
    }
  }

  double rate, scale = 1, fadeStep = 0;
  Glide glides[kGlides];
  double size = 1, pitch = 30, decay = 0.5;
  bool tuned = false, hold = false, soft = false, clearPressed = false, preSet = false;

  Lowpass inLowpass;
  Highpass inHighpass;
  Delay preDelay;
  Allpass inputApf[4];
  Side sides[2];
  Lfo lfos[4];
  int taps[7] = {};
  double depth = 0, fade = 1, clearGain = 1;
  int clearing = 0, countdown = 0;
};
}  // namespace

FX_EXPORT(Plate);
