// An analog delay on modelled bucket brigade chips.
//
// Its chip (the curve of the output, the averager of the compander, hiss) is
// that of ../../upstream/ensemble-chorus/sources/core/bbd.cc:
//
//   Copyright (C) 2017-2018 Jean-Pierre Cimalando.
//   Copyright (C) 2010 Colin Raffel.
//   MIT licence, see LICENSE.
//
// Between the sound's samples and the chip's clock it goes after Holters and
// Parker, "A Combined Model for a Bucket Brigade Device and its Input and
// Output Filters" (DAFx 2018): both filters are analog ones as sums of single
// poles, worked out at the very moment the clock ticks. The clock may have any
// rate, above the sample rate too, and nothing aliases but what the chip does.
#include <algorithm>
#include "fx_api.hpp"

namespace {
using namespace fx;

constexpr int kChunk = 16;             // samples between looks at the clock
constexpr int kMostCells = 8192;       // four chips of 4096 stages
constexpr double kFastest = 100e3, kDoubleBelow = 90e3;  // Hz, see tend()

/// Three complex numbers: the poles of a fifth order filter, two of them
/// standing for a pair each.
struct Triple {
  double re[3] = {}, im[3] = {};
  void multiply(const Triple& o) {
    for (int k = 0; k < 3; ++k) {
      const double r = re[k] * o.re[k] - im[k] * o.im[k];
      im[k] = re[k] * o.im[k] + im[k] * o.re[k];
      re[k] = r;
    }
  }
  void add(const Triple& o, double by) {
    for (int k = 0; k < 3; ++k) re[k] += o.re[k] * by, im[k] += o.im[k] * by;
  }
  /// e^(p t)
  static Triple exp(const Triple& p, double t) {
    Triple e;
    for (int k = 0; k < 3; ++k) {
      const double size = std::exp(p.re[k] * t);
      e.re[k] = size * std::cos(p.im[k] * t);
      e.im[k] = size * std::sin(p.im[k] * t);
    }
    return e;
  }
};

/// A Butterworth lowpass as H(s) = sum of r / (s - p), at 1 rad/s.
struct Lowpass {
  Triple pole, residue, step;  // step = r / p, for the answer to a step
  Lowpass() {
    double re[5], im[5];
    for (int k = 0; k < 5; ++k) re[k] = -std::sin(M_PI * (2 * k + 1) / 10), im[k] = std::cos(M_PI * (2 * k + 1) / 10);
    im[2] = 0;
    for (int k = 0; k < 3; ++k) {
      double dr = 1, di = 0;
      for (int j = 0; j < 5; ++j) {
        if (j == k) continue;
        const double a = re[k] - re[j], b = im[k] - im[j], t = dr * a - di * b;
        di = dr * b + di * a;
        dr = t;
      }
      const double size = (k < 2 ? 2 : 1) / (dr * dr + di * di);
      pole.re[k] = re[k], pole.im[k] = im[k];
      residue.re[k] = dr * size, residue.im[k] = -di * size;
      // 1 / p is the conjugate of p: they are on the unit circle.
      step.re[k] = residue.re[k] * re[k] + residue.im[k] * im[k];
      step.im[k] = residue.im[k] * re[k] - residue.re[k] * im[k];
    }
  }
  static constexpr double kDelay = 3.2360679775;  // of the group, at 0 Hz, in s at 1 rad/s
};

inline double saturate(double x) {
  const double q = x * x;
  return x / std::sqrt(std::sqrt(1 + q * q));  // clean to about 0.5, never above 1
}

/// Half of a compander: the level it goes by, and what that does.
struct Averager {
  double level = 0;
  void add(double x, double k) { level += k * (std::fabs(x) - level); }
  /// The level over the one that is left alone, to `amount`.
  double gain(double amount) const {
    constexpr double kUnity = 0.25, kLeast = 0.03;
    const double r = std::max(level / kUnity, kLeast);
    return amount >= 1 ? r : amount <= 0 ? 1 : std::pow(r, amount);
  }
};

struct Line {
  float cells[kMostCells] = {};
  int count = 512, at = 0;
  double wait = 1;  // clock cycles until the next tick
  double held = 0;
  Triple in, out;
  Triple pole, decay, back, residue;
  Averager press, expand;
  double low = 0, high = 0;  // the tone's
  double hz = 0, corner = 0, period = 1;
  Triple e, f, stepOn, stepBack;
  bool other = false;

  /// Half or twice as many cells, holding the same sound.
  void halve() {
    std::rotate(cells, cells + at, cells + count);
    at = 0;
    count /= 2;
    for (int i = 0; i < count; ++i) cells[i] = 0.5f * (cells[2 * i] + cells[2 * i + 1]);
  }
  void twice() {
    std::rotate(cells, cells + at, cells + count);
    at = 0;
    for (int i = count - 1; i >= 0; --i) {
      const float a = cells[i], b = i + 1 < count ? cells[2 * i + 2] : a;
      cells[2 * i + 1] = 0.5f * (a + b);
      cells[2 * i] = a;
    }
    count *= 2;
  }
};

class BbdDelay {
 public:
  explicit BbdDelay(double sampleRate) : rate(sampleRate) {
    averaging = 1 / (10000 * .82e-6 * rate + 1);
    highest = std::min(15000.0, 0.3 * rate);
    for (Smooth* s : {&input, &dry, &wet, &feedback, &crossed, &width, &amount, &lowCut, &highCut}) s->setTime(sampleRate, 0.02);
  }

  void setParam(int id, double value) { values[id] = value; }
  void setTempo(double bpm) {
    tempo = bpm > 0 ? bpm : 120;
    setTime();
  }
  void seed(uint32_t s) { noise = s * 2654435761u + 1; }

  void paramsChanged() {
    const double* v = values;
    const double drive = std::pow(10, v[P::drive] / 20), gain = std::pow(10, v[P::output] / 20);
    input.set(drive);
    feedback.set(v[P::feedback]);
    crossed.set(v[P::mode] >= 0.5);
    width.set(v[P::width]);
    amount.set(v[P::compander] >= 0.5 ? v[P::amount] : 0);
    lowCut.set(1 - std::exp(-2 * M_PI * v[P::lowCut] / rate));
    highCut.set(1 - std::exp(-2 * M_PI * std::min(v[P::highCut], 0.49 * rate) / rate));
    dry.set(gain * std::min(1.0, 2 - 2 * v[P::mix]));
    wet.set(gain * std::min(1.0, 2 * v[P::mix]) * std::pow(drive, -0.6));
    hiss = 0.02 * v[P::hiss] * v[P::hiss];
    whine = 0.05 * v[P::clockNoise] * v[P::clockNoise];
    depth = 0.12 * v[P::depth] * v[P::depth];
    setTime();
    if (!running) settle();
  }

  void process(const float* const* in, float* const* out, int n) {
    running = true;
    for (int i = 0; i < n; ++i) {
      if (countdown == 0) {
        control();
        countdown = kChunk;
      }
      --countdown;
      const double drive = input.next(), loop = feedback.next(), x = crossed.next(), a = amount.next();
      const double lc = lowCut.next(), hc = highCut.next(), wide = width.next(), d = dry.next(), w = wet.next();
      const double l = drive * in[0][i], r = drive * in[1][i];
      const double fromL = loop * echo[0], fromR = loop * echo[1];
      echo[0] = tick(lines[0], l + x * 0.5 * (r - l) + fromL + x * (fromR - fromL), a, lc, hc);
      echo[1] = tick(lines[1], (1 - x) * r + fromR + x * (fromL - fromR), a, lc, hc);
      const double mid = 0.5 * (echo[0] + echo[1]), side = 0.5 * wide * (echo[0] - echo[1]);
      out[0][i] = float(d * in[0][i] + w * (mid + side));
      out[1][i] = float(d * in[1][i] + w * (mid - side));
    }
  }

  void reset() {
    for (Line& line : lines) line = Line();
    echo[0] = echo[1] = phase = 0;
    settle();
  }

  void meters(float* m) const {
    m[P::meter_timeLeft] = float(1000 * std::exp(now[0]));
    m[P::meter_timeRight] = float(1000 * std::exp(now[1]));
    m[P::meter_corner] = float(lines[0].corner);
  }

 private:
  double tick(Line& s, double x, double a, double lc, double hc) {
    // Into the chip: an averaging compressor that listens to what it gives.
    const double pressed = saturate(saturate(x) / s.press.gain(a));
    s.press.add(pressed, averaging);
    s.in.multiply(s.decay);
    for (double& re : s.in.re) re += pressed;
    s.out.multiply(s.decay);

    while (s.wait * s.period < 1) {
      double v = 0;
      for (int k = 0; k < 3; ++k) {
        const double re = s.e.re[k] * s.in.re[k] - s.e.im[k] * s.in.im[k], im = s.e.re[k] * s.in.im[k] + s.e.im[k] * s.in.re[k];
        v += s.residue.re[k] * re - s.residue.im[k] * im;
      }
      double y = s.cells[s.at];
      s.cells[s.at] = float(v);
      if (++s.at >= s.count) s.at = 0;

      constexpr double p2 = -1.0 / 166, p3 = -1.0 / 32;
      if (y < -1) y = (1 - 2 * p2 + 3 * p3) * (y + 1) + (-1 + p2 - p3);
      else if (y > 1) y = (1 + 2 * p2 + 3 * p3) * (y - 1) + (1 + p2 + p3);
      else y += y * y * (p2 + y * p3);
      if (hiss > 0) y += hiss * white();
      s.other = !s.other;
      if (whine > 0) y += s.other ? whine : -whine;

      const double jump = y - s.held;
      s.held = y;
      for (int k = 0; k < 3; ++k) {
        s.out.re[k] += jump * (lowpass.step.re[k] * s.f.re[k] - lowpass.step.im[k] * s.f.im[k]);
        s.out.im[k] += jump * (lowpass.step.re[k] * s.f.im[k] + lowpass.step.im[k] * s.f.re[k]);
      }
      s.wait += 1;
      s.e.multiply(s.stepOn);
      s.f.multiply(s.stepBack);
    }
    s.wait -= 1 / s.period;
    s.e.multiply(s.back);
    s.f.multiply(s.decay);

    // Out of the chip: the expander, by the same rule, undoes it.
    double y = s.held + s.out.re[0] + s.out.re[1] + s.out.re[2];
    s.expand.add(y, averaging);
    y *= s.expand.gain(a);
    s.high += hc * (y - s.high);
    s.low += lc * (s.high - s.low);
    return s.high - s.low;
  }

  double white() {
    noise = noise * 1664525u + 1013904223u;
    return int32_t(noise) * (1.0 / 2147483648.0);
  }

  void setTime() {
    static constexpr double kBeats[] = {0, 1 / 8., 1 / 6., 1 / 4., 3 / 8., 1 / 3., 1 / 2., 3 / 4., 2 / 3., 1, 3 / 2., 2};
    double ms = values[P::time];
    if (const int division = int(values[P::sync])) {
      ms = kBeats[division] * 60000 / tempo;
      while (ms > 1200) ms /= 2;
    }
    ms = std::max(ms, 20.0);
    wanted[0] = std::log(ms / 1000);
    wanted[1] = std::log(ms * (1 + values[P::spread]) / 1000);
  }

  /// Every chunk: the time glides, the clocks follow it and wobble.
  void control() {
    const double glide = 1 - std::exp(-kChunk / (rate * 0.001 * values[P::glide]));
    phase += values[P::rate] * kChunk / rate;
    if (phase >= 1) phase -= 1;
    for (int c = 0; c < 2; ++c) {
      now[c] += glide * (wanted[c] - now[c]);
      tend(lines[c], std::exp(now[c]), 1 + depth * std::sin(2 * M_PI * (phase + 0.25 * c)));
    }
  }

  void tend(Line& s, double seconds, double wobble) {
    // The filters follow the clock, up to a limit; they and the holding of
    // each cell for one tick are part of the delay.
    const double ratio = values[P::filter];
    const auto clockFor = [&](int count) {
      const double hz = (count + 0.5 + 2 * Lowpass::kDelay / (2 * M_PI * ratio)) / seconds;
      return ratio * hz <= highest ? hz : (count + 0.5) / (seconds - 2 * Lowpass::kDelay / (2 * M_PI * highest));
    };
    // A clock far above what can be heard costs time and changes nothing: there
    // the line has half the cells and half the clock. The same goes for a new
    // number of stages, so that the sound in the line is never lost.
    const int full = 512 << int(values[P::stages]);
    if (s.count > full || clockFor(s.count) > kFastest) s.halve();
    else if (s.count < full && clockFor(2 * s.count) < kDoubleBelow) s.twice();

    // The corner takes a few ms where the clock jumps to another octave.
    const double hz = clockFor(s.count), aim = std::min(highest, ratio * hz);
    const double corner = s.corner > 0 ? std::clamp(aim, s.corner / 1.03, s.corner * 1.03) : aim;
    s.hz = hz * wobble;
    s.period = rate / s.hz;
    if (corner != s.corner) {
      s.corner = corner;
      const double w = 2 * M_PI * corner / rate;
      for (int k = 0; k < 3; ++k) {
        s.pole.re[k] = lowpass.pole.re[k] * w, s.pole.im[k] = lowpass.pole.im[k] * w;
        s.residue.re[k] = lowpass.residue.re[k] * w, s.residue.im[k] = lowpass.residue.im[k] * w;
      }
      s.decay = Triple::exp(s.pole, 1);
      s.back = Triple::exp(s.pole, -1);
    }
    const double next = s.wait * s.period;
    s.e = Triple::exp(s.pole, next);
    s.f = Triple::exp(s.pole, 1 - next);
    if (s.period < kChunk) {
      s.stepOn = Triple::exp(s.pole, s.period);
      s.stepBack = Triple::exp(s.pole, -s.period);
    }
    for (Triple* t : {&s.in, &s.out})
      for (int k = 0; k < 3; ++k) t->re[k] = flush(t->re[k]), t->im[k] = flush(t->im[k]);
    for (double* v : {&s.press.level, &s.expand.level, &s.low, &s.high}) *v = flush(*v);
  }

  void settle() {
    for (Smooth* s : {&input, &dry, &wet, &feedback, &crossed, &width, &amount, &lowCut, &highCut}) s->jump(s->target());
    countdown = 0;
    for (int c = 0; c < 2; ++c) {
      now[c] = wanted[c];
      for (int i = 0; i < 6; ++i) {
        lines[c].corner = 0;
        tend(lines[c], std::exp(now[c]), 1);
      }
    }
  }

  double rate, averaging, highest;
  double values[P::count] = {};
  Lowpass lowpass;
  Line lines[2];
  Smooth input, dry, wet, feedback, crossed, width, amount, lowCut, highCut;
  double hiss = 0, whine = 0, depth = 0, tempo = 120, phase = 0;
  double wanted[2] = {}, now[2] = {}, echo[2] = {};
  uint32_t noise = 1;
  int countdown = 0;
  bool running = false;
};
}  // namespace

FX_EXPORT(BbdDelay);
