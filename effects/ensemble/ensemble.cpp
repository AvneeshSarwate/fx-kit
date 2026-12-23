// The Ensemble Chorus core (../../upstream/ensemble-chorus/sources/core: chorus.cc, bbd.cc, lfos.cc,
// dsp.tcc, core.cc) without its libraries:
//
//   Copyright Jean Pierre Cimalando 2018. Boost Software License, Version 1.0
//   (../../upstream/ensemble-chorus/LICENSE).
//   The delay line: Copyright (C) 2017-2018 Jean-Pierre Cimalando, Copyright
//   (C) 2010 Colin Raffel, MIT licence, after Raffel and Smith, "Practical
//   modeling of bucket-brigade device circuits" (2010).
//
// What differs from the original is listed in README.md.
#include <algorithm>
#include "fx_api.hpp"

namespace {
using namespace fx;

constexpr int kVoices = 6;
constexpr float kMinClock = 1500, kMaxClock = 22050, kMaxDelay = 0.1f;

/// Coefficients of an analog filter, highest power of s first in `a` with a
/// numerator of 1, by the bilinear transform; and a direct form 1 to run it.
template <int N>
struct Iir {
  double b[N + 1], a[N + 1];
  void bilinear(const double (&analog)[N + 1], double fs) {
    auto expand = [&](auto&& coefficient, double* out) {
      std::fill(out, out + N + 1, 0.0);
      for (int i = 0; i <= N; ++i) {
        // (2 fs (1 - z))^i (1 + z)^(N - i)
        double poly[N + 1] = {coefficient(i) * std::pow(2 * fs, i)};
        for (int k = 0; k < N; ++k)
          for (int j = N; j > 0; --j) poly[j] += (k < i ? -1 : 1) * poly[j - 1];
        for (int j = 0; j <= N; ++j) out[j] += poly[j];
      }
    };
    expand([](int i) { return i == 0 ? 1.0 : 0.0; }, b);
    expand([&](int i) { return analog[N - i]; }, a);
    const double k = a[0];
    for (int j = 0; j <= N; ++j) b[j] /= k, a[j] /= k;
  }
  struct State { double x[N] = {}, y[N] = {}; };
  double tick(State& s, double in) const {
    double r = in * b[0];
    for (int j = 0; j < N; ++j) r += s.x[j] * b[j + 1] - s.y[j] * a[j + 1];
    for (int j = N - 1; j > 0; --j) s.x[j] = s.x[j - 1], s.y[j] = s.y[j - 1];
    s.x[0] = in;
    s.y[0] = r;
    return r;
  }
};

struct Biquad {
  double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
  struct State { double s1 = 0, s2 = 0; };
  double tick(State& s, double x) const {
    const double y = b0 * x + s.s1;
    s.s1 = b1 * x - a1 * y + s.s2;
    s.s2 = b2 * x - a2 * y;
    return y;
  }
  void lowpass(double fs, double hz, double q) {
    const double w = 2 * M_PI * hz / fs, c = std::cos(w), alpha = std::sin(w) / (2 * q), a = 1 / (1 + alpha);
    b0 = b2 = (1 - c) / 2 * a;
    b1 = (1 - c) * a;
    a1 = -2 * c * a;
    a2 = (1 - alpha) * a;
  }
};

/// A fifth order Butterworth lowpass in three sections.
struct AntiAlias {
  Biquad section[3];
  void set(double fs, double hz) {
    const double k = std::tan(M_PI * hz / fs);
    for (int i = 0; i < 2; ++i) {
      const double z = 2 * std::sin(M_PI * (2 * i + 1) / 10), a = 1 / (1 + z * k + k * k);
      section[i] = {k * k * a, 2 * k * k * a, k * k * a, 2 * (k * k - 1) * a, (1 - z * k + k * k) * a};
    }
    const double a = 1 / (1 + k);
    section[2] = {k * a, k * a, 0, (k - 1) * a, 0};
  }
};

inline uint32_t fastRandom(uint32_t& seed) { return seed = seed * 1664525u + 1013904223u; }
inline float white(uint32_t& seed) { return float(int32_t(fastRandom(seed))) * (1.0f / float(INT32_MAX)); }

/// What the six lines have in common.
struct Circuit {
  AntiAlias antiAlias;
  Iir<3> rebuild1;
  Iir<2> rebuild2;
  double averaging;

  explicit Circuit(double fs) {
    {
      const double R = 10e3, C1 = .0022e-6, C2 = .033e-6, C3 = .001e-6;
      rebuild1.bilinear({R * R * R * C1 * C2 * C3, R * R * 2 * C1 * C3 + R * R * 2 * C2 * C3, R * C1 + R * C3, 1}, fs);
    }
    {
      const double R = 10e3, C1 = .039e-6, C2 = .00033e-6;
      rebuild2.bilinear({R * R * C1 * C2, 2 * R * C2, 1}, fs);
    }
    averaging = (1 / fs) / (10000 * .82e-6 + 1 / fs);
  }
};

/// One bucket brigade line, with its compressor before and expander after.
struct Line {
  static constexpr int kCells = 4096;
  float cells[kCells] = {};
  int at = 0;
  Biquad::State aa[3];
  Iir<3>::State r1;
  Iir<2>::State r2;
  double compressed = 0, expanded = 0;  // the averagers
  float lastCompressed = 1, held = 0, regenerated = 0, lastIn = 0;
  uint32_t seed = 0;

  /// `clock` is 0, or where in the sample the clock ticked.
  float tick(const Circuit& c, float x, float clock, int count) {
    compressed += c.averaging * (std::fabs(lastCompressed) - compressed);
    // The original has no limit here: after silence the first sound came out
    // of the compressor thousands of times too loud.
    float y = std::clamp((0.5f * x + regenerated) / (float(compressed) + 1e-5f), -3.f, 3.f);
    lastCompressed = y;
    for (int i = 0; i < 3; ++i) y = float(c.antiAlias.section[i].tick(aa[i], y));
    if (clock > 0) {
      const float in = clock * y + (1 - clock) * lastIn;
      held = cells[at];
      cells[at] = in;
      if (++at >= count) at = 0;
    }
    lastIn = y;

    // The chip's curve, straight past +-1. (It is applied again to what it
    // gave until the next tick, as in the original.)
    constexpr float p2 = -1.0f / 166, p3 = -1.0f / 32;
    const float h = held;
    if (h < -1) held = (1 - 2 * p2 + 3 * p3) * (h + 1) + (-1 + p2 - p3);
    else if (h > 1) held = (1 + 2 * p2 + 3 * p3) * (h - 1) + (1 + p2 + p3);
    else held = h + h * h * (p2 + h * p3);
    held += 2e-3f * (white(seed) - 0.5f);

    const float rebuilt = float(c.rebuild2.tick(r2, float(c.rebuild1.tick(r1, held))));
    expanded += c.averaging * (std::fabs(rebuilt) - expanded);
    const float out = rebuilt * float(expanded);
    regenerated = 0.02f * out;
    return out;
  }
};

/// Six outputs of one oscillator at different phases.
struct Lfo {
  float phase = 0, random = 0;
  int wave = 4;
  uint32_t seed = 0;

  static float wrap(float p) {
    p -= float(int(p));
    return p < 0 ? p + 1 : p;
  }
  float at(float offset) const {
    const float p = wrap(phase + offset);
    switch (wave) {
      case 0: return 0.5f * (1 + std::sin(float(2 * M_PI) * p));
      case 1: return p < 0.5f ? 0.f : 1.f;
      case 2: return 1 - p;
      case 3: return p;
      default: return p < 0.5f ? 2 * p : 2 - 2 * p;
    }
  }
  void advance(float hz, float ts) {
    if (random != 0) hz *= 1 + random * white(seed);
    phase = wrap(phase + hz * ts);
  }
};

class Ensemble {
 public:
  explicit Ensemble(double sampleRate) : rate(float(sampleRate)), circuit(sampleRate) {
    for (Smooth* s : {&clock, &range, &cutoff, &q, &antiAlias}) s->setTime(sampleRate, 0.03);
    for (Smooth* s : {&input, &dry, &wet}) s->setTime(sampleRate, 0.02);
    for (Voice& v : voices) {
      for (Smooth& s : v.route) s.setTime(sampleRate, 0.01);
      for (Smooth& s : v.source) s.setTime(sampleRate, 0.01);
      v.depth.setTime(sampleRate, 0.03);
    }
    duck.setTime(sampleRate, 0.002);
  }

  void setParam(int id, double value) { values[id] = float(value); }

  void paramsChanged() {
    slow.wave = int(values[P::slowWave]);
    fast.wave = int(values[P::fastWave]);
    slow.random = 100 * values[P::slowRandom];
    fast.random = 100 * values[P::fastRandom];
    range.set(2 * values[P::range]);
    const double top = 0.49 * rate;
    antiAlias.set(std::log(std::min<double>(values[P::antiAlias], top)));
    cutoff.set(std::log(std::min<double>(values[P::cutoff], top)));
    q.set(values[P::q]);
    input.set(decibels(values[P::input]));
    const double out = decibels(values[P::output]);
    dry.set(out * values[P::dry]);
    wet.set(out * values[P::wet]);

    static constexpr int kSides[kVoices] = {1, 3, 2, 1, 3, 2};  // left, both, right ...
    const bool mono = values[P::channels] >= 0.5f;
    for (int i = 0; i < kVoices; ++i) {
      Voice& v = voices[i];
      const float* p = values + P::on1 + i * (P::on2 - P::on1);
      const bool on = p[0] >= 0.5f, l = p[3] >= 0.5f, r = p[4] >= 0.5f;
      v.offset = p[1] / 360;
      v.depth.set(p[2]);
      const double gain = l && r ? M_SQRT1_2 : 1;
      v.route[0].set(on && l ? gain : 0);
      v.route[1].set(on && r ? gain : 0);
      const int side = mono ? 3 : kSides[i];
      v.source[0].set(side == 3 ? M_SQRT1_2 : side == 1);
      v.source[1].set(side == 3 ? M_SQRT1_2 : side == 2);
    }
    if (!running) settle();
    else if (stagesWanted() != stages) duck.set(0);
    else setClock();
  }

  void process(const float* const* in, float* const* out, int n) {
    running = true;
    for (int i = 0; i < n; ++i) {
      if (countdown-- == 0) {
        countdown = 15;
        control();
      }
      const float hz = float(clock.next()), modulation = float(range.next()) * 0.25f * stages;
      const float gain = float(input.next());
      const float l = gain * in[0][i], r = gain * in[1][i];
      float sum[2] = {};
      for (Voice& v : voices) {
        const float left = float(v.route[0].next()), right = float(v.route[1].next()), depth = float(v.depth.next());
        const float fromL = float(v.source[0].next()), fromR = float(v.source[1].next());
        if (!v.awake) continue;
        const float mod = (slow.at(v.offset) - 0.5f) + (fast.at(v.offset) - 0.5f);
        const float f = std::min(hz + mod * modulation * depth, 0.98f * rate);
        v.hz = f;
        const float p = v.phase + f / rate;
        const int ticks = int(p);
        v.phase = p - ticks;
        const float wetOut = v.line.tick(circuit, fromL * l + fromR * r, ticks ? std::max(p - 1, 1.2e-7f) : 0.f, stages / 2);
        sum[0] += left * wetOut;
        sum[1] += right * wetOut;
      }
      slow.advance(values[P::slowRate], 1 / rate);
      fast.advance(values[P::fastRate], 1 / rate);
      const float d = float(dry.next()), w = float(wet.next() * duck.next());
      out[0][i] = d * l + w * float(lowpass.tick(lowpassState[0], sum[0]));
      out[1][i] = d * r + w * float(lowpass.tick(lowpassState[1], sum[1]));
    }
  }

  void reset() {
    slow.phase = fast.phase = 0;
    slow.seed = fast.seed = 0;
    for (Voice& v : voices) {
      v.line = Line();
      v.phase = 0;
    }
    for (Biquad::State& s : lowpassState) s = {};
    countdown = 0;
    settle();
  }

  /// The delay of each voice now, in ms; 0 while it is off.
  void meters(float* m) const {
    for (int i = 0; i < kVoices; ++i) m[i] = voices[i].awake && voices[i].hz > 0 ? 500 * stages / voices[i].hz : 0;
  }

 private:
  struct Voice {
    Line line;
    float phase = 0, offset = 0, hz = 0;
    bool awake = false;
    Smooth route[2], source[2], depth;
  };

  static double decibels(double db) { return std::pow(10, db / 20); }
  int stagesWanted() const { return 512 << int(values[P::stages]); }

  void setClock() {
    // A line of `stages` holds a sample in each second one, so its delay is
    // stages / (2 clock).
    float shortest = stages / (2 * kMaxClock), longest = std::min(stages / (2 * kMinClock), kMaxDelay);
    if (shortest > longest) std::swap(shortest, longest);
    clock.set(std::min(stages / (2 * (shortest + values[P::delay] * (longest - shortest))), 0.95f * rate));
  }

  /// Everything goes where the parameters are, at once.
  void settle() {
    stages = stagesWanted();
    setClock();
    for (Smooth* s : {&clock, &range, &cutoff, &q, &antiAlias, &input, &dry, &wet}) s->jump(s->target());
    duck.jump(1);
    for (Voice& v : voices) {
      for (Smooth& s : v.route) s.jump(s.target());
      for (Smooth& s : v.source) s.jump(s.target());
      v.depth.jump(v.depth.target());
    }
    control();
  }

  void control() {
    if (duck.target() == 0 && duck.value() < 1e-3) {
      stages = stagesWanted();
      setClock();
      clock.jump(clock.target());
      for (Voice& v : voices) v.line = Line();
      duck.set(1);
    }
    for (Voice& v : voices) {
      const bool wanted = v.route[0].target() + v.route[1].target() > 0;
      if (wanted && !v.awake) v.line = Line();
      v.awake = wanted || v.route[0].value() + v.route[1].value() > 1e-5;
    }
    circuit.antiAlias.set(rate, std::exp(antiAlias.skip(16)));
    lowpass.lowpass(rate, std::exp(cutoff.skip(16)), q.skip(16));
  }

  float rate;
  float values[P::count] = {};
  Circuit circuit;
  Voice voices[kVoices];
  Lfo slow, fast;
  Biquad lowpass;
  Biquad::State lowpassState[2];
  Smooth clock, range, cutoff, q, antiAlias, input, dry, wet, duck;
  int stages = 1024, countdown = 0;
  bool running = false;
};
}  // namespace

FX_EXPORT(Ensemble);
