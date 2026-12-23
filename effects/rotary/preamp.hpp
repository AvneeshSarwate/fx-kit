// The tube preamp of setBfree without its configuration, after
// ../../upstream/setbfree/b_overdrive/overdrive.c (the output of overmaker.c):
//
//   Copyright (C) 2003-2004 Fredrik Kilander <fk@dsv.su.se>
//   Copyright (C) 2008-2018 Robin Gareus <robin@gareus.org>
//   Copyright (C) 2012 Will Panther <pantherb@setbfree.org>
//   GPL-2.0-or-later
//
// As there, it runs at the sample rate: the four phases of the interpolation
// filter are summed into one sample before the curve, so the filters only
// round off the highs before and after it. The sums are the same; the nine
// weights are added up beforehand.
#pragma once
#include <cmath>
#include "fx_api.hpp"

namespace rotary {
/* Interpolation and decimation filter at digital frequency 0.25; the weights
 * upstream has at 1e-17 are written as 0. */
inline constexpr float kHalfband[33] = {
  0, -0.0018878784030675888f, 0, 0.0038624783046543598f, 0, -0.0082424664869904518f, 0, 0.015947114676237106f,
  0, -0.028676560148596764f, 0, 0.050718560814857483f, 0, -0.098015904426574707f, 0, 0.31594175100326538f,
  0.50070577859878540f,
  0.31594175100326538f, 0, -0.098015904426574707f, 0, 0.050718560814857483f, 0, -0.028676560148596764f, 0,
  0.015947114676237106f, 0, -0.0082424664869904518f, 0, 0.0038624783046543598f, 0, -0.0018878784030675888f, 0,
};

class Preamp {
 public:
  struct Settings {
    double inputGain = 3.5675, outputGain = 0.8795;
    double bias = 0.5347;      // of the curve; more is more even-handed and louder
    double sagToBias = 0.0094; // how far a loud input pulls the bias down
    double before = 0.5821;    // positive feedback before the curve: bass into it
    double after = 0.999;      // the same after it: bass kept
    double global = 0.6214;    // around the curve
  };

  void prepare(double sampleRate) {
    k = 1.0 - std::exp(-1.0 / (0.01 * sampleRate));
    double sum = 0;
    for (float w : kHalfband) sum += std::fabs(w);
    for (int i = 0; i < 33; ++i) out[i] = float(kHalfband[i] / sum);
    for (int i = 0; i < 33; ++i) in[i / 4] += float(kHalfband[i] / sum);
  }

  void set(const Settings& s) { target = s; }

  void clear() {
    now = target;
    for (float& x : xs) x = 0;
    for (float& x : ys) x = 0;
    sag = z = z1 = last = 0;
  }

  float process(float input) {
    constexpr int fields = sizeof(Settings) / sizeof(double);
    for (int i = 0; i < fields; ++i) reinterpret_cast<double*>(&now)[i] += k * (reinterpret_cast<const double*>(&target)[i] - reinterpret_cast<double*>(&now)[i]);

    at = (at + 1) & 63;
    const double x = now.inputGain * input;
    xs[at] = float(x);
    sag = 0.991 * sag + std::fabs(x);
    const double bias = now.bias - now.sagToBias * sag;
    const double norm = 1.0 - 1.0 / (1.0 + bias * bias);

    double u = 0;
    for (int i = 0; i < 9; ++i) u += in[i] * xs[(at - i) & 63];

    /* Adaptive linear-non-linear transfer function */
    u += now.global * last;
    {
      const double temp = u - z;
      z = u + z * now.before;
      u = temp;
    }
    double v;
    if (u < 0.0) {
      const double x2 = u - bias;
      v = 1.0 / (1.0 + x2 * x2) - 1.0 + norm;
    } else {
      const double x2 = u + bias;
      v = 1.0 - norm - 1.0 / (1.0 + x2 * x2);
    }
    {
      const double temp = v + now.after * z1;
      v = temp - z1;
      z1 = temp;
    }
    last = v;

    ys[at] = float(v);
    double y = 0;
    for (int i = 0; i < 33; ++i) y += out[i] * ys[(at - i) & 63];
    return float(now.outputGain * y);
  }

  /// Once in a while, against denormals.
  void tidy() {
    sag = fx::flush(sag);
    z = fx::flush(z);
    z1 = fx::flush(z1);
    last = fx::flush(last);
  }

 private:
  Settings target, now;
  double k = 1;
  float in[9] = {}, out[33] = {}, xs[64] = {}, ys[64] = {};
  int at = 0;
  double sag = 0, z = 0, z1 = 0, last = 0;
};
}  // namespace rotary
