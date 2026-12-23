// The tube amps, tone stacks and cabinets of Guitarix without its host, after
// ../../upstream/guitarix/trunk/src/LV2/gx_amp.lv2/gxamp.cpp (the chain: amp, presence, tone
// stack, cabinet) and the rack's DSP:
//
//   Copyright (C) 2009-2012 Hermann Meyer, James Warden, Andreas Degert,
//   Pete Shorthose, Steve Poskitt
//   GPL-2.0-or-later
//
// Changes: README.md.
#include "amps.hpp"
#include "fx_api.hpp"
#include "stacks.hpp"

namespace cabinets {
#include "../../upstream/guitarix/trunk/src/LV2/DSP/cab_data.cc"
constexpr int kCount = 18;
const CabDesc* const kAll[kCount] = {  // in the order of models.js
#define CAB(name) reinterpret_cast<const CabDesc*>(&cab_data_##name)
    CAB(4x12), CAB(2x12), CAB(1x12), CAB(4x10), CAB(2x10), CAB(1x15), CAB(1x8), CAB(HighGain), CAB(Twin),
    CAB(Bassman), CAB(Princeton), CAB(mesa), CAB(Marshall), CAB(AC30), CAB(A2), CAB(briliant), CAB(vitalize), CAB(charisma),
#undef CAB
};
const CabDesc* const kPresence = reinterpret_cast<const CabDesc*>(&contrast_ir_desc);
}  // namespace cabinets

namespace {
using namespace fx;
using namespace amps;

constexpr Amp kAmps[] = {  // in the order of AMPS in models.js
    {Clean, T12AX7, 1, 0, 6},
    {Preamp, T12AX7, 1, 0, -6},
    {Preamp, T12AT7, 1, 0, -1},
    {Preamp, T6DJ8, 1, 0, -11},
    {Tetrode, T6V6, 1, 0, -12},
    {Feedback, T12AX7, 1, 0.6, -2.5},
    {Feedback, T12AU7low, 1, 1, 9},
    {Feedback, T12AT7, 1, 0.6, 2},
    {Master, T12AX7, 1, 0, -17.5},
    {Master, T12AU7low, 1, 0, -10},
    {Master, T12AT7, 1, 0, -13},
    {PushPull, T12AX7, 1, 0.6, -9},
    {PushPull, T12AU7low, 2, 0.6, -7},
};
constexpr int kAmpCount = sizeof kAmps / sizeof kAmps[0];
constexpr int kStackCount = sizeof kStacks / sizeof kStacks[0];

/// Mean power of a response from 100 Hz to 5 kHz, each octave alike.
template <class F>
double level(F power) {
  double sum = 0;
  for (int i = 0; i < 48; ++i) sum += power(100 * std::pow(50, (i + 0.5) / 48));
  return std::sqrt(sum / 48);
}

// ------------------------------------------------------------ convolution

typedef float V4 __attribute__((vector_size(16)));
inline V4 load(const float* p) {
  V4 v;
  std::memcpy(&v, p, 16);
  return v;
}
/// `taps` is a multiple of 8.
inline float dot(const float* a, const float* b, int taps) {
  V4 s = {}, t = {};
  for (int i = 0; i < taps; i += 8) {
    s += load(a + i) * load(b + i);
    t += load(a + i + 4) * load(b + i + 4);
  }
  s += t;
  return s[0] + s[1] + s[2] + s[3];
}

/// The last samples, newest first and in one piece.
class History {
 public:
  void prepare(int length) { size = length, data.assign(2 * length, 0.f), at = 0; }
  void clear() { std::fill(data.begin(), data.end(), 0.f); }
  void push(float x) {
    at = (at == 0 ? size : at) - 1;
    data[at] = data[at + size] = std::fabs(x) < 1e-18f ? 0.f : x;
  }
  const float* newest() const { return &data[at]; }
  void copy(const History& from) { std::copy(from.data.begin(), from.data.end(), data.begin()), at = from.at; }

 private:
  std::vector<float> data;
  int size = 0, at = 0;
};

/// An impulse response at the context's rate; `scale` in place of the original's level.
std::vector<float> resampled(const cabinets::CabDesc& ir, double rate, bool even) {
  int count = ir.ir_count;
  while (count > 1 && ir.ir_data[count - 1] == 0) --count;
  double gain = 1;
  if (even) {
    gain = 1 / level([&](double hz) {
      double re = 0, im = 0;
      for (int i = 0; i < count; ++i) {
        const double w = 2 * M_PI * hz * i / ir.ir_sr;
        re += ir.ir_data[i] * std::cos(w), im += ir.ir_data[i] * std::sin(w);
      }
      return re * re + im * im;
    });
  }
  std::vector<float> out;
  const double ratio = ir.ir_sr / rate;
  if (ratio == 1) {
    for (int i = 0; i < count; ++i) out.push_back(float(gain * ir.ir_data[i]));
  } else {
    // A windowed sinc, 8 samples of the slower rate to each side. It starts as
    // much earlier as it rings, which costs a sixth of a millisecond.
    const double cut = std::min(1.0, 1 / ratio), reach = 8 / cut;
    const int n = int(std::ceil((count + 2 * reach) / ratio));
    for (int i = 0; i < n; ++i) {
      const double at = i * ratio - reach;
      double sum = 0;
      for (int k = std::max(0, int(std::ceil(at - reach))); k < count && k <= at + reach; ++k) {
        const double d = at - k, x = M_PI * d * cut;
        const double window = 0.5 + 0.5 * std::cos(M_PI * d / reach);
        sum += ir.ir_data[k] * window * (std::fabs(x) < 1e-9 ? 1 : std::sin(x) / x);
      }
      out.push_back(float(gain * sum * cut * ratio));
    }
  }
  while (out.size() % 8) out.push_back(0);
  return out;
}

// ----------------------------------------------------------- oversampling

/// Half-band filter of 63 taps for both ways; 31 samples of delay in all.
struct HalfBand {
  static constexpr int kTaps = 32;
  float taps[kTaps];  // the even ones; of the odd ones only the middle is not 0
  HalfBand() {
    const auto bessel = [](double x) {
      double sum = 1, term = 1;
      for (int k = 1; k < 30; ++k) sum += term *= x * x / (4.0 * k * k);
      return sum;
    };
    double sum = 0;
    double h[kTaps];
    for (int i = 0; i < kTaps; ++i) {
      const double d = 2 * i - 31;
      h[i] = std::sin(M_PI * d / 2) / (M_PI * d) * bessel(8 * std::sqrt(1 - d * d / 1024)) / bessel(8);
      sum += h[i];
    }
    for (int i = 0; i < kTaps; ++i) taps[i] = float(0.5 * h[i] / sum);
  }
};
class Oversampler {
 public:
  Oversampler() { clear(); }
  void clear() { in.prepare(32), even.prepare(32), odd.prepare(32); }
  void up(const HalfBand& h, float x, double* out) {
    in.push(x);
    out[0] = 2 * dot(h.taps, in.newest(), 32);
    out[1] = in.newest()[15];
  }
  float down(const HalfBand& h, const double* x) {
    even.push(float(x[0]));
    const float y = dot(h.taps, even.newest(), 32) + 0.5f * odd.newest()[15];
    odd.push(float(x[1]));
    return y;
  }
  void copy(const Oversampler& from) { in.copy(from.in), even.copy(from.even), odd.copy(from.odd); }

 private:
  History in, even, odd;
};

// ------------------------------------------------------------ tone stacks

/// Third order for the passive stacks; four shelves for the active one.
struct StackCoef {
  int kind = 0;  // 0: off
  double b[4], a[4];
  double shelf[4][5];
};

/// One of kStacks, as in tonestack.dsp; `l` already bent to its taper.
void passive(const double* p, double t, double m, double l, double* b, double* a) {
  const double R1 = p[0], R2 = p[1], R3 = p[2], R4 = p[3], C1 = p[4], C2 = p[5], C3 = p[6];
  b[0] = 0;
  b[1] = t * C1 * R1 + m * C3 * R3 + l * (C1 * R2 + C2 * R2) + (C1 * R3 + C2 * R3);
  b[2] = t * (C1 * C2 * R1 * R4 + C1 * C3 * R1 * R4) - m * m * (C1 * C3 * R3 * R3 + C2 * C3 * R3 * R3) + m * (C1 * C3 * R1 * R3 + C1 * C3 * R3 * R3 + C2 * C3 * R3 * R3) + l * (C1 * C2 * R1 * R2 + C1 * C2 * R2 * R4 + C1 * C3 * R2 * R4) + l * m * (C1 * C3 * R2 * R3 + C2 * C3 * R2 * R3) + (C1 * C2 * R1 * R3 + C1 * C2 * R3 * R4 + C1 * C3 * R3 * R4);
  const double C = C1 * C2 * C3;
  b[3] = C * (l * m * (R1 * R2 * R3 + R2 * R3 * R4) - m * m * (R1 * R3 * R3 + R3 * R3 * R4) + m * (R1 * R3 * R3 + R3 * R3 * R4) + t * R1 * R3 * R4 - t * m * R1 * R3 * R4 + t * l * R1 * R2 * R4);
  a[0] = 1;
  a[1] = (C1 * R1 + C1 * R3 + C2 * R3 + C2 * R4 + C3 * R4) + m * C3 * R3 + l * (C1 * R2 + C2 * R2);
  a[2] = m * (C1 * C3 * R1 * R3 - C2 * C3 * R3 * R4 + C1 * C3 * R3 * R3 + C2 * C3 * R3 * R3) + l * m * (C1 * C3 * R2 * R3 + C2 * C3 * R2 * R3) - m * m * (C1 * C3 * R3 * R3 + C2 * C3 * R3 * R3) + l * (C1 * C2 * R2 * R4 + C1 * C2 * R1 * R2 + C1 * C3 * R2 * R4 + C2 * C3 * R2 * R4) + (C1 * C2 * R1 * R4 + C1 * C3 * R1 * R4 + C1 * C2 * R3 * R4 + C1 * C2 * R1 * R3 + C1 * C3 * R3 * R4 + C2 * C3 * R3 * R4);
  a[3] = C * (l * m * (R1 * R2 * R3 + R2 * R3 * R4) - m * m * (R1 * R3 * R3 + R3 * R3 * R4) + m * (R3 * R3 * R4 + R1 * R3 * R3 - R1 * R3 * R4) + l * R1 * R2 * R4 + R1 * R3 * R4);
}
inline double taper(double bass) { return std::exp((bass - 1) * 3.4); }

/// gxlow_shelf and gxhigh_shelf of tone.dsp (R. Bristow-Johnson's cookbook).
void shelf(double* k, bool high, double hz, double dB, double rate) {
  const double A = std::pow(10, dB / 40), w = 2 * M_PI * hz / rate, c = std::cos(w), s = std::sqrt(2 * A) * std::sin(w);
  const double u = high ? -1 : 1;
  const double a0 = (A + 1) + u * (A - 1) * c + s;
  k[0] = A * ((A + 1) - u * (A - 1) * c + s) / a0;
  k[1] = u * 2 * A * ((A - 1) - u * (A + 1) * c) / a0;
  k[2] = A * ((A + 1) - u * (A - 1) * c - s) / a0;
  k[3] = -u * 2 * ((A - 1) + u * (A + 1) * c) / a0;
  k[4] = ((A + 1) + u * (A - 1) * c - s) / a0;
}

class StackMemory {
 public:
  void clear() { *this = StackMemory(); }
  double process(const StackCoef& k, double x) {
    if (k.kind == 1) {
      const double y0 = x - k.a[1] * w[0] - k.a[2] * w[1] - k.a[3] * w[2];
      const double y = k.b[0] * y0 + k.b[1] * w[0] + k.b[2] * w[1] + k.b[3] * w[2];
      w[2] = w[1], w[1] = w[0], w[0] = flush(y0);
      return y;
    }
    for (int i = 0; i < 4; ++i) {
      const double* c = k.shelf[i];
      const double y = c[0] * x + z[i][0];
      z[i][0] = flush(c[1] * x - c[3] * y + z[i][1]);
      z[i][1] = flush(c[2] * x - c[4] * y);
      x = y;
    }
    return x;
  }

 private:
  double w[3] = {}, z[4][2] = {};
};

// ------------------------------------------------------------ the effect

class TubeAmp {
 public:
  explicit TubeAmp(double sampleRate) : rate(sampleRate), factor(sampleRate < 80000 ? 2 : 1), coefs(sampleRate * factor) {
    for (int i = 0; i < kAmpCount; ++i) built[i] = Built(kAmps[i], coefs.rate);
    for (auto* ir : cabinets::kAll) cabs.push_back(resampled(*ir, rate, true));
    presence = resampled(*cabinets::kPresence, rate, false);
    // So that every stack is about as loud as none, with its knobs in the middle.
    for (int i = 0; i < kStackCount; ++i) {
      double b[4], a[4];
      passive(kStacks[i], 0.5, 0.5, taper(0.5), b, a);
      stackGain[i] = 1 / level([&](double hz) {
        const double w = 2 * M_PI * hz;
        const auto size = [&](const double* p) { return std::pow(p[0] - p[2] * w * w, 2) + std::pow(p[1] * w - p[3] * w * w * w, 2); };
        return size(b) / size(a);
      });
    }
    size_t longest = 0;
    for (auto& cab : cabs) longest = std::max(longest, cab.size());
    for (Side& s : sides) {
      s.amp.prepare(coefs.window);
      s.beforeCab.prepare(int(longest));
      s.beforePresence.prepare(int(presence.size()));
    }
    for (Smooth* s : {&input, &pre, &gain, &drive, &bands}) s->setTime(rate, 1 / 96.0);  // 0.999 at 96 kHz
    for (Smooth* s : {&treble, &middle, &bass, &direct, &wet, &output}) s->setTime(rate, 0.015);
  }

  void setParam(int id, double value) { values[id] = value; }

  void paramsChanged() {
    const auto db = [this](int id) { return std::pow(10, values[id] / 20); };
    input.set(db(P::input));
    pre.set(db(P::pre));
    gain.set(db(P::gain));
    drive.set(values[P::drive]);
    bands.set(values[P::bands]);
    treble.set(values[P::treble]);
    middle.set(values[P::middle]);
    bass.set(values[P::bass]);
    output.set(db(P::output));
    // The knob brings the filter in up to its middle, and raises it all the way.
    const double p = values[P::presence] / 10, t = std::min(2 * p, 1.0), mix = t * t * (3 - 2 * t), v = 5 * p;
    direct.set(mix >= 0.9999 ? 0 : std::cos(M_PI / 2 * mix));
    wet.set(std::sin(M_PI / 2 * mix) * v * std::pow(10, -0.1 * v));
    wanted = {int(values[P::amp]), int(values[P::stack]), int(values[P::cabinet]), values[P::mono] >= 0.5};
  }

  void process(const float* const* in, float* const* out, int n) {
    if (fade == 0 && !(now == wanted)) change();
    const double toward = now == wanted ? 1 : 0, step = 1 / (0.005 * rate);

    control(n);
    float peakIn = 0, peakOut = 0;
    const int count = now.mono ? 1 : 2;
    double level[kBlock], before[kBlock], a[kBlock], b[kBlock];
    for (int i = 0; i < n; ++i) before[i] = input.next(), a[i] = direct.next(), b[i] = wet.next(), level[i] = output.next() * trim;
    settle(direct), settle(wet);
    const bool filtered = b[0] != 0 || b[n - 1] != 0;
    StackCoef stack[(kBlock + 31) / 32];
    for (int i = 0; i * 32 < n; ++i) tune(stack[i], std::min(32, n - i * 32));

    for (int c = 0; c < count; ++c) {
      Side& s = sides[c];
      double x[2 * kBlock];
      for (int i = 0; i < n; ++i) {
        const float dry = float(before[i]) * (now.mono ? 0.5f * (in[0][i] + in[1][i]) : in[c][i]);
        peakIn = std::max(peakIn, std::fabs(dry));
        if (factor == 2) s.oversampler.up(half, dry, x + 2 * i);
        else x[i] = dry;
      }
      s.amp.process(x, controls, factor * n, built[now.amp], coefs, values[P::deep] >= 0.5);
      for (int i = 0; i < n; ++i) {
        double y = factor == 2 ? s.oversampler.down(half, x + 2 * i) : x[i];
        s.beforePresence.push(float(y));
        if (filtered) y = a[i] * y + b[i] * dot(presence.data(), s.beforePresence.newest(), int(presence.size()));
        if (stack[i / 32].kind) y = s.stack.process(stack[i / 32], y);
        s.beforeCab.push(float(y));
        if (now.cabinet) {
          const auto& cab = cabs[now.cabinet - 1];
          y = dot(cab.data(), s.beforeCab.newest(), int(cab.size()));
        }
        out[c][i] = float(y);
      }
    }
    for (int i = 0; i < n; ++i) {
      fade = toward > fade ? std::min(1.0, fade + step) : std::max(toward, fade - step);
      const float g = float(level[i] * fade * fade * (3 - 2 * fade));
      out[0][i] *= g;
      out[1][i] = now.mono ? out[0][i] : out[1][i] * g;
      peakOut = std::max({peakOut, std::fabs(out[0][i]), std::fabs(out[1][i])});
    }
    const float fall = float(std::exp(-n / (0.25 * rate)));
    meterIn = std::max(meterIn * fall, peakIn);
    meterOut = std::max(meterOut * fall, peakOut);
  }

  void reset() {
    for (Smooth* s : {&input, &pre, &gain, &drive, &bands, &treble, &middle, &bass, &direct, &wet, &output}) s->jump(s->target());
    now = wanted;
    trim = std::pow(10, kAmps[now.amp].trim / 20);
    for (Side& s : sides) {
      s.amp.clear(built[now.amp]);
      s.oversampler.clear();
      s.stack.clear();
      s.beforeCab.clear();
      s.beforePresence.clear();
    }
    fade = 1;
    meterIn = meterOut = 0;
    tuned = false, controlled = false;
  }

  int latency() const { return factor == 2 ? 31 : 0; }

  void meters(float* m) const {
    m[P::meter_in] = 20 * std::log10(meterIn + 1e-6f);
    m[P::meter_out] = 20 * std::log10(meterOut + 1e-6f);
  }

 private:
  struct Choice {
    int amp, stack, cabinet;
    bool mono;
    bool operator==(const Choice&) const = default;
  };
  struct Side {
    Channel amp;
    Oversampler oversampler;
    StackMemory stack;
    History beforeCab, beforePresence;
  };

  /// While it is silent: other tubes, warm ones; another stack or cabinet.
  void change() {
    if (now.amp != wanted.amp) for (Side& s : sides) s.amp.clear(built[wanted.amp]);
    if (now.stack != wanted.stack) for (Side& s : sides) s.stack.clear();
    if (now.mono && !wanted.mono) {
      sides[1].amp.copy(sides[0].amp);
      sides[1].oversampler.copy(sides[0].oversampler);
      sides[1].stack = sides[0].stack;
      sides[1].beforeCab.copy(sides[0].beforeCab);
      sides[1].beforePresence.copy(sides[0].beforePresence);
    }
    now = wanted;
    trim = std::pow(10, kAmps[now.amp].trim / 20);
    tuned = false;
  }

  /// Ends the last trickle of a smoothed value.
  static bool settle(Smooth& s) {
    if (std::fabs(s.value() - s.target()) > 1e-6) return false;
    s.jump(s.target());
    return true;
  }

  /// The amp's knobs for each (oversampled) sample of the block.
  void control(int n) {
    bool still = true;
    for (Smooth* s : {&pre, &gain, &drive, &bands}) still = settle(*s) && still;
    if (still && controlled) return;
    for (int i = 0; i < (still ? kBlock : n); ++i) {
      Control k;
      k.pre = pre.next(), k.gain = gain.next(), k.bands = bands.next();
      k.setDrive(drive.next());
      for (int f = 0; f < factor; ++f) controls[factor * i + f] = k;
    }
    controlled = still;
  }

  void tune(StackCoef& out, int n) {
    bool still = true;
    for (Smooth* s : {&treble, &middle, &bass}) still = settle(*s) && still;
    if (!(still && tuned)) {
      const double t = treble.skip(n), m = middle.skip(n), l = taper(bass.skip(n));
      if (now.stack == 0) {
        stackNow.kind = 0;
      } else if (now.stack == 1) {
        const double low = 20 * (l - 0.5), mid = 10 * (m - 0.5), high = 20 * (t - 0.5);
        stackNow.kind = 2;
        shelf(stackNow.shelf[0], false, 600, low - mid, rate);
        shelf(stackNow.shelf[1], false, 2400, mid, rate);
        shelf(stackNow.shelf[2], true, 600, mid, rate);
        shelf(stackNow.shelf[3], true, 2400, high - mid, rate);
      } else {
        double b[4], a[4];
        passive(kStacks[now.stack - 2], t, m, l, b, a);
        const double c = 2 * rate, c2 = c * c, c3 = c2 * c, g = stackGain[now.stack - 2];
        const auto digital = [&](const double* s, double* z) {
          z[0] = s[0] + s[1] * c + s[2] * c2 + s[3] * c3;
          z[1] = 3 * s[0] + s[1] * c - s[2] * c2 - 3 * s[3] * c3;
          z[2] = 3 * s[0] - s[1] * c - s[2] * c2 + 3 * s[3] * c3;
          z[3] = s[0] - s[1] * c + s[2] * c2 - s[3] * c3;
        };
        stackNow.kind = 1;
        digital(b, stackNow.b);
        digital(a, stackNow.a);
        for (int i = 0; i < 4; ++i) stackNow.b[i] *= g / stackNow.a[0];
        for (int i = 3; i >= 0; --i) stackNow.a[i] /= stackNow.a[0];
      }
      tuned = still;
    }
    out = stackNow;
  }

  double rate;
  int factor;
  Coefs coefs;
  HalfBand half;
  Built built[kAmpCount];
  std::vector<std::vector<float>> cabs;
  std::vector<float> presence;
  double stackGain[kStackCount];
  double values[P::count] = {};
  Side sides[2];
  Control controls[2 * kBlock];
  bool controlled = false, tuned = false;
  StackCoef stackNow;
  Choice now = {}, wanted = {};
  double fade = 1, trim = 1;
  float meterIn = 0, meterOut = 0;
  Smooth input, pre, gain, drive, bands, treble, middle, bass, direct, wet, output;
};
}  // namespace

FX_EXPORT(TubeAmp);
