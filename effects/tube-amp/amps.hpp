// The tube amps of Guitarix (gxamp ... gxamp18), written out from
// ../../upstream/guitarix/trunk/src/faust/gxamp*.dsp, gxdistortion.dsp and guitarix.lib:
//
//   Copyright (C) 2009-2012 Hermann Meyer, James Warden, Andreas Degert,
//   Pete Shorthose; gxdistortion (c) brummer 2008, BSD
//   GPL-2.0-or-later
//
// The eighteen are five circuits with different tubes in them, so they are
// that here. The arithmetic is that of the generated C++, in double.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

#ifndef __rt_data
#define __rt_data
#endif
#include "../../upstream/guitarix/trunk/src/gx_head/engine/tabels/valve.h"

namespace amps {

// ------------------------------------------------------------------ tubes

/// One tube with its resistors, as tubestageF() in guitarix.lib.
struct Tube {
  const table1d* plate;
  const table1d* resistance;
  double supply, divider, corner, Rk, bias;
};
constexpr double kRp = 100e3;

inline double look(const table1d& t, double v) {
  double f = (v - t.low) * t.istep;
  const int i = int(f);
  if (i < 0) return t.data[0];
  if (i >= t.size - 1) return t.data[t.size - 1];
  f -= i;
  return t.data[i] * (1 - f) + t.data[i + 1] * f;
}

/// First order, y = g (x + x' - f y') or g (c (x - x') - f y').
struct Coef1 {
  double g, f, c;
  Coef1() = default;
  Coef1(double hz, double rate) : c(1 / std::tan(M_PI * hz / rate)) { g = 1 / (1 + c), f = 1 - c; }
};
struct First {
  double x = 0, y = 0;
  double low(const Coef1& k, double in) {
    y = k.g * (in + x - k.f * y);
    x = in;
    return y;
  }
  double high(const Coef1& k, double in) {
    y = k.g * (k.c * (in - x) - k.f * y);
    x = in;
    return y;
  }
};

/// Second order, with a denominator s^2 + a s + 1.
struct Coef2 {
  double g, a1, a2, cc;
  Coef2() = default;
  Coef2(double hz, double a, double rate) {
    const double c = 1 / std::tan(M_PI * hz / rate);
    cc = c * c;
    g = 1 / (1 + a * c + cc), a1 = 2 * (1 - cc), a2 = 1 - a * c + cc;
  }
};
struct Second {
  double w1 = 0, w2 = 0;
  double low(const Coef2& k, double in) {
    const double w = in - k.g * (k.a2 * w2 + k.a1 * w1);
    const double y = k.g * (w2 + w + 2 * w1);
    w2 = w1, w1 = w;
    return y;
  }
  double high(const Coef2& k, double in) {
    const double w = in - k.g * (k.a2 * w2 + k.a1 * w1);
    const double y = k.g * k.cc * (w2 + w - 2 * w1);
    w2 = w1, w1 = w;
    return y;
  }
  double all(const Coef2& k, double in) {
    const double w = in - k.g * (k.a2 * w2 + k.a1 * w1);
    const double y = w2 + k.g * (k.a1 * w1 + k.a2 * w);
    w2 = w1, w1 = w;
    return y;
  }
};

/// What a stage needs that depends on the sample rate.
struct StageCoef {
  Coef1 cathode;
  double offset;
};

struct Stage {
  double x = 0, a = 0, r1 = 0, r2 = 0, current = 0, cathode = 0, plate = 0, out = 0;

  void settle(const Tube& t, const StageCoef& c) { plate = look(*t.plate, -t.bias) + c.offset; }

  /// `block` is what follows: 31 Hz, or 1 Hz.
  double operator()(double in, const Tube& t, const StageCoef& c, const Coef1& block) {
    // fi.lowpass(3, SR / 2.1)
    a = 0.9302847925323914 * (in + x) - 0.8605695850647829 * a;
    x = in;
    const double r = a - (1.8405051250752198 * r1 + 0.8612942439318627 * r2);
    const double v = 0.9254498422517706 * (r + r2) + 1.8508996845035413 * r1;
    r2 = r1, r1 = r;
    const double i = v / (look(*t.resistance, plate) + kRp);
    cathode = c.cathode.g * (t.Rk * (i + current) - c.cathode.f * cathode);
    current = i;
    const double p = look(*t.plate, v + cathode - t.bias) + c.offset;
    out = block.g * (block.c * (p - plate) / t.divider - block.f * out);
    plate = p;
    return out;
  }
};

// ------------------------------------------------------------- distortion

/// The controls, for one sample.
struct Control {
  double pre, gain, drive, bands;
  double low, high, middleHigh, middleLow;  // what drive makes of each band
  void setDrive(double d) {
    drive = d;
    const double u = std::exp(0.23025850929940457 * d), u2 = u * u, u4 = u2 * u2, u8 = u4 * u4;  // 10^(d / 10)
    low = u8 * u, high = u8, middleHigh = u8 * u4, middleLow = u8 * u8 * u4;
  }
};

inline double cubic(double x) {
  x = std::clamp(x, -1.0, 1.0);
  return x * (1 - x * x / 3);
}

struct Coefs {
  Coefs() = default;
  explicit Coefs(double r) : rate(r) {
    deepBlock.c = 1, deepBlock.g = 1 / (1 + M_PI / r), deepBlock.f = -(1 - M_PI / r);
    block = Coef1(31, r), between = Coef1(6531, r);
    top = Coef2(15000, std::sqrt(2.0), r);
    const double split[3] = {300, 1200, 3200};
    for (int i = 0; i < 3; ++i) first[i] = Coef1(split[i], r), second[i] = Coef2(split[i], 1, r);
    // These were so many samples at 96 kHz.
    slow = std::pow(0.9999, 96000 / r), average = std::pow(0.999, 96000 / r);
    window = std::max(1, int(r / 9));
    // The notch-like filter in front of the third 6V6.
    const double fc = std::log(1200 * 2 * M_PI / r);
    const double p = std::exp(0.00506158 * std::pow(fc, 5) + 0.06446806 * std::pow(fc, 4) + 0.27547621 * std::pow(fc, 3) + 0.43359433 * fc * fc + 1.31282248 * fc + 0.07238887);
    biA1 = -2 * 0.9221 * std::cos(p), biA2 = 0.9221 * 0.9221;
  }
  double rate = 0;
  Coef1 block, deepBlock, between, first[3];
  Coef2 top, second[3];
  double slow = 0, average = 0, biA1 = 0, biA2 = 0;
  int window = 1;
};

/// gxdistortion.dsp: four bands, each through its own cubic curve.
struct Bands {
  First block, split1[6], post;
  Second top, split2[6], all[3];

  double operator()(double x, const Control& u, const Coefs& c) {
    const double base = block.high(c.block, top.low(c.top, x));
    const double l3 = split2[0].low(c.second[2], split1[0].low(c.first[2], base));
    const double h3 = split2[1].high(c.second[2], split1[1].high(c.first[2], base));
    const double l2 = split2[2].low(c.second[1], split1[2].low(c.first[1], l3));
    const double h2 = split2[3].high(c.second[1], split1[3].high(c.first[1], l3));
    const double l1 = split2[4].low(c.second[0], split1[4].low(c.first[0], l2));
    const double h1 = split2[5].high(c.second[0], split1[5].high(c.first[0], l2));
    const double h3s = all[1].all(c.second[0], all[0].all(c.second[1], h3));
    const double h2s = all[2].all(c.second[0], h2);
    const double sum = 1.584893192 * (cubic(h3s * u.high) + cubic(h1 * u.middleLow)) + 1.333521432 * cubic(h2s * u.middleHigh) + 1.2589412 * cubic(l1 * u.low);
    const double w = 2 * (u.drive - 0.5);
    return post.low(c.between, sum) * (1 - std::max(0.0, -w)) + x * (1 - std::max(0.0, w));
  }
};

/// The other way round the bands.
inline double soft(double x, double drive) { return x * (1 + 1.25 * drive * (4 * (1 - std::fabs(x)) - 1)); }

/// valve.vt() with a bias that follows the level (after R. Bendiksen).
struct Follower {
  double held = 0, sum = 0, mean = 0;
  static double tr(double x) {
    if (std::fabs(x) <= 1e-4) return 1 + x / 2 + x * x / 12;
    x = std::max(-600.0, x);
    return x < -50 ? -x * std::exp(x) : x / (1 - std::exp(-x));
  }
  double operator()(double x, float* line, int& at, const Coefs& c) {
    const double level = std::fabs(x);
    held = c.slow * held + (1 - c.slow) * level;
    const float peak = float(std::max(held, level));
    sum += double(peak) - double(line[at]);
    line[at] = peak;
    if (++at >= c.window) at = 0;
    mean = c.average * mean + (1 - c.average) * sum / c.window;
    const double q = std::clamp(peak - 1.02 * mean - 1, -1.0, -0.01);
    return (tr(40.1 * (x - q)) - tr(-40.1 * q)) / 40.1;
  }
};

// ------------------------------------------------------------------- amps

enum Circuit { Clean, Preamp, Tetrode, Feedback, Master, PushPull };

struct Amp {
  Circuit circuit;
  int driver;    // which tubes, in kTubes
  double boost;  // on the way into each tube of Preamp, into PushPull
  double back;   // what is fed back around the first two tubes
  double trim;   // dB, so that they are about as loud as each other
};

struct Set {
  int table;  // its 68k table; the 250k one is next
  double supply, divider;
  double bias[3], bias3b;  // of the stages with 2700, 1500, 820 ohm
};
constexpr Set kSets[] = {
    {TUBE_TABLE_12AX7_68k, 250, 40, {1.581656, 1.204285, 0.840703}, 0},
    {TUBE_TABLE_12AU7_68k, 250, 40, {3.718962, 2.314844, 1.356567}, 0},
    {TUBE_TABLE_12AU7_68k, 130, 10, {1.257240, 0.776162, 0.445487}, 0},
    {TUBE_TABLE_12AT7_68k, 250, 40, {2.617753, 1.887332, 1.256962}, 0},
    {TUBE_TABLE_6DJ8_68k, 130, 20, {1.863946, 1.271609, 0.797043}, 0.799031},
    {TUBE_TABLE_6C16_68k, 250, 40, {2.921806, 2.097743, 1.378742}, 0},
    {TUBE_TABLE_6V6_68k, 250, 40, {1.784417, 1.364616, 0.962132}, 0},
};
enum { T12AX7, T12AU7, T12AU7low, T12AT7, T6DJ8, T6C16, T6V6 };

/// The tubes and their coefficients for one amp at one sample rate.
struct Built {
  Circuit circuit = Clean;
  Tube tube[7];
  StageCoef coef[7];
  int stages = 0;
  bool twoLast = false;
  double boost = 1, back = 0.6;
  void add(int table, double supply, double divider, double corner, double Rk, double bias, double rate) {
    tube[stages] = {tubetab[table], tubetab2[table], supply, divider, corner, Rk, bias};
    coef[stages] = {Coef1(corner, rate), bias * kRp / Rk - supply};
    ++stages;
  }
  Built() = default;
  Built(const Amp& amp, double rate) : circuit(amp.circuit), boost(amp.boost), back(amp.back) {
    const Set& s = kSets[amp.driver];
    const auto one = [&](int i) {
      constexpr double corner[3] = {86, 132, 194}, Rk[3] = {2700, 1500, 820};
      add(s.table + (i > 0), s.supply, s.divider, corner[i], Rk[i], s.bias[i], rate);
    };
    const auto power = [&](double Rk, double a, double b) {
      add(TUBE_TABLE_6V6_250k, 250, 40, 6531, Rk, a, rate);
      add(TUBE_TABLE_6V6_68k, 250, 40, 6531, Rk, b, rate);
    };
    switch (circuit) {
      case Clean: break;
      case Preamp:
      case Tetrode:
        one(0), one(1), one(2);
        if (s.bias3b) {
          twoLast = true;
          add(s.table, s.supply, s.divider, 194, 820, s.bias3b, rate);
        }
        break;
      case Feedback: one(0), one(1), one(1), one(2), one(2); break;
      case Master: one(0), one(1), one(2), power(820, 0.962132, 0.963342); break;
      case PushPull: one(0), one(1), one(1), one(2), one(2), power(410, 0.572721, 0.581274); break;
    }
  }
};

/// One channel's memory: doubles only, so that it can be swept for denormals.
struct Memory {
  Stage stage[7];
  First between[3];
  Bands bands;
  Follower follower;
  double loop[2] = {}, bi[3] = {}, lattice[4] = {};
};

class Channel {
 public:
  void prepare(int longestWindow) { line.assign(longestWindow, 0.f); }

  /// Silence, with the tubes warm.
  void clear(const Built& b) {
    m = Memory();
    for (int i = 0; i < b.stages; ++i) m.stage[i].settle(b.tube[i], b.coef[i]);
    std::fill(line.begin(), line.end(), 0.f);
    at = 0;
  }

  void process(double* x, const Control* u, int n, const Built& b, const Coefs& c, bool deep) {
    const Coef1& block = deep ? c.deepBlock : c.block;
    switch (b.circuit) {
      case Clean: for (int i = 0; i < n; ++i) x[i] *= u[i].pre * u[i].gain; break;
      case Preamp: run<Preamp>(x, u, n, b, c, block); break;
      case Tetrode: run<Tetrode>(x, u, n, b, c, block); break;
      case Feedback: run<Feedback>(x, u, n, b, c, block); break;
      case Master: run<Master>(x, u, n, b, c, block); break;
      case PushPull: run<PushPull>(x, u, n, b, c, block); break;
    }
    // Wasm has no flush-to-zero.
    double* p = reinterpret_cast<double*>(&m);
    for (size_t i = 0; i < sizeof(Memory) / sizeof(double); ++i) p[i] = std::fabs(p[i]) < 1e-30 ? 0 : p[i];
  }

  /// The left channel's state, when stereo starts from mono.
  void copy(const Channel& from) {
    m = from.m;
    std::copy(from.line.begin(), from.line.end(), line.begin());
    at = from.at;
  }

 private:
  template <Circuit kind>
  void run(double* buffer, const Control* u, int n, const Built& b, const Coefs& c, const Coef1& block) {
    const auto tube = [&](int i, double x) __attribute__((always_inline)) { return m.stage[i](x, b.tube[i], b.coef[i], block); };
    const auto between = [&](int i, double x) __attribute__((always_inline)) { return m.between[i].low(c.between, x); };
    for (int i = 0; i < n; ++i) {
      double x = buffer[i];
      const Control& k = u[i];
      if constexpr (kind == Preamp || kind == Tetrode) {
        x = soft(x * (1 - k.bands), k.drive) + m.bands(x * k.bands, k, c);
        if constexpr (kind == Preamp) {
          x = tube(0, x) * k.pre * b.boost;
          x = tube(1, between(0, x)) * k.pre * b.boost;
          x = between(1, x);
          double y = tube(2, x);
          if (b.twoLast) y += tube(3, x);
          x = y * k.gain * b.boost;
        } else {
          x = tube(0, x * k.pre) * 0.77;
          x = tube(1, between(0, x) * k.pre) * 0.77;
          x = between(1, x) * k.gain;
          const double w = x - c.biA1 * m.bi[0] - c.biA2 * m.bi[1];
          x = w - 1.059 * m.bi[0];
          m.bi[1] = m.bi[0], m.bi[0] = w;
          x = tube(2, x) * 0.77;
        }
      } else if constexpr (kind == Feedback) {
        x = m.follower(x, line.data(), at, c);
        const double wet = x * k.bands, clipped = std::clamp(wet, -0.7, 0.7) * std::exp(4.605170185988092 * k.drive);
        x = soft(x * (1 - k.bands), k.drive) + 0.5 * cubic(clipped) + m.bands(wet, k, c);
        const double back0 = b.back * tube(1, m.loop[0]), back1 = b.back * tube(3, m.loop[1]);
        x = m.loop[0] = back0 - tube(0, x);
        x = m.loop[1] = tube(2, between(0, x * k.pre)) + back1;
        x = tube(4, between(1, x)) * k.gain;
      } else if constexpr (kind == Master) {
        x = tube(0, x * k.pre);
        x = tube(2, tube(1, between(0, x)));
        x = soft(x * (1 - k.bands), k.drive) + m.bands(x * k.bands, k, c);
        x = between(1, x) * k.gain;
        x = tube(3, x) + tube(4, x);
      } else {
        const double back0 = b.back * tube(1, m.loop[0]), back1 = b.back * tube(3, m.loop[1]);
        x = m.loop[0] = tube(0, x * k.pre * b.boost) + back0;
        x = m.loop[1] = tube(2, between(0, x)) + back1;
        x = tube(4, x);
        x = soft(x * (1 - k.bands), k.drive) + m.bands(m.follower(x * k.bands, line.data(), at, c), k, c);
        x = between(1, x) * k.gain;
        x = std::min(0.7, tube(5, x)) + std::max(-0.75, tube(6, x));
        // fi.allpassn(4, (-0.2, 0.3, 0.4, 0.5))
        double* s = m.lattice;
        const double t0 = 0.4 * s[2], t1 = 0.5 * s[3], t2 = t1 + 0.3 * s[1] + t0, t3 = 0.2 * s[0] + x;
        const double y = 0.5 * (x - t1) + s[3];
        s[3] = 0.4 * (x - (t0 + t1)) + s[2];
        s[2] = 0.3 * (x - t2) + s[1];
        s[1] = 0.2 * (t2 - t3) + s[0];
        s[0] = t3 - t2;
        x = y;
      }
      buffer[i] = x;
    }
  }

  Memory m;
  std::vector<float> line;
  int at = 0;
};
}  // namespace amps
