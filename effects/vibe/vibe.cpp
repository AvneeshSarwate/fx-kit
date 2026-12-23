// The Vibe of Guitarix, after ../../upstream/guitarix/trunk/src/plugins/vibe.cc:
//
//   Copyright (C) 2008-2010 Ryan Billing
//   Modified for Guitarix by Andreas Degert
//   GPL-2.0-or-later (from GPL-2 with permission of Ryan Billing)
//
// and its LFO, ../../upstream/guitarix/trunk/src/faust/vibe_lfo_sine.dsp. Changes: README.md.
#include <algorithm>
#include "fx_api.hpp"

namespace {
using namespace fx;

constexpr float kDenormalGuard = 1e-18f;
constexpr float kE = 2.7182818284590452354f;

inline float f_pow2(float x) {
  static constexpr float a[5] = {1.00000534060469f, 0.693057900547259f, 0.239411678986933f, 0.0532229404911678f, 0.00686649174914722f};
  if (x >= 24) return 16777216.f;
  if (x <= -24.f) return 5.96046447753906e-08f;
  const float whole = std::ceil(x);
  x -= whole;
  const uint32_t bits = uint32_t(int(whole) + 127) << 23;  // 2 to the whole
  float power;
  std::memcpy(&power, &bits, 4);
  return power * (x * (x * (x * (x * a[4] + a[3]) + a[2]) + a[1]) + a[0]);
}
inline float f_exp(float x) { return f_pow2(x * 1.442695041f); }

/// Really rough, simplistic bjt turn-on emulator.
inline float bjt_shape(float data) {
  const float vin = std::clamp(7.5f * (1.0f + data), 0.f, 15.f);
  const float vbe = 0.8f - 0.8f / (vin + 1.0f);
  return (vin - vbe) * 0.1333333333f - 0.90588f;  // magic numbers: unity gain, no DC
}

struct Filter {
  float x1 = 0, y1 = 0, n0 = 0, n1 = 0, d1 = 0;
  float operator()(float data) {
    const float y0 = data * n0 + x1 * n1 - y1 * d1;
    y1 = y0 + kDenormalGuard;
    x1 = data;
    return y0;
  }
  void set(float cn1, float cn0, float cd1, float cd0) {
    const float gain = 1.0f / (cd1 + cd0);
    n1 = gain * (cn0 - cn1);
    n0 = gain * (cn1 + cn0);
    d1 = gain * (cd0 - cd1);
  }
  void clear() { x1 = y1 = 0; }
};

constexpr float R1 = 4700.0f, C2 = 1e-6f, kBeta = 150.0f, kGain = -kBeta / (kBeta + 1.0f);
constexpr float C1[4] = {0.015e-6f, 0.22e-6f, 470e-12f, 0.0047e-6f};

/// A lamp, its photocells and the four stages they tune.
class Channel {
 public:
  explicit Channel(float rate) : k(2.0f * rate), period(1.0f / rate) {
    Ra = std::log(700000.0f);  // the cell in the dark
    b = std::exp(Ra / std::log(500.0f)) - kE;  // and fully lit
    minTC = std::log(0.005f / dTC);
    lampTC = period / (0.012f + period);
    clear();
  }

  void clear() {
    lamp = cell = back = 0;
    alpha = dalpha = 1.0f - period / (dTC + period);
    resistance = f_exp(Ra);
    for (int j = 0; j < 4; ++j) {
      old[j] = 0;
      vc[j].clear(), vcvo[j].clear(), ecvc[j].clear(), vevo[j].clear();
    }
    modulate();
  }

  /// `light` is what the lamp is driven with, 0 to 1.
  float process(float x, float light, float fb, bool tune) {
    lamp = light * lampTC + lamp * (1.0f - lampTC);
    cell = lamp * alpha + dalpha * cell;
    const float dRC = dTC * f_exp(cell * minTC);
    alpha = period / (dRC + period);
    dalpha = 1.0f - period / (0.5f * dRC + period);  // different attack and release
    resistance = f_exp(Ra / std::log(kE + cell * b));
    if (tune) modulate();

    float input = bjt_shape(fb * back + x);
    const float emitterfb = 25.0f / resistance;
    for (int j = 0; j < 4; ++j) {
      const float cvolt = ecvc[j](input) + vc[j](input + emitterfb * old[j]);
      old[j] = vcvo[j](cvolt);
      input = bjt_shape(old[j] + vevo[j](input));
    }
    back = old[3];
    return input;
  }

  float lamp, resistance;

 private:
  void modulate() {
    const float Rv = 4700.0f + resistance, R1pRv = R1 + Rv;
    for (int i = 0; i < 4; ++i) {
      const float C2pC1 = C2 + C1[i], ratio = 1.0f + C1[i] / C2;
      const float d1 = k * R1pRv * C1[i];
      vc[i].set(k * kGain * Rv * C1[i], kGain * ratio, d1, ratio);
      // k is in here twice, as in the original: a plain gain at any audible frequency.
      ecvc[i].set(k * kGain * R1 * d1 * C2 / (Rv * C2pC1), 0.0f, k * d1 * C2 / C2pC1, 1.0f);
      vcvo[i].set(k * Rv * C2, 1.0f, k * Rv * C2, 1.0f + C2 / C1[i]);
      vevo[i].set(k * R1 * C1[i], 1.0f, d1, ratio);
    }
  }

  static constexpr float dTC = 0.085f;
  float k, period, Ra, b, minTC, lampTC;
  float cell, back, alpha, dalpha;
  float old[4];
  Filter vc[4], vcvo[4], ecvc[4], vevo[4];
};

class Vibe {
 public:
  explicit Vibe(double sampleRate) : rate(sampleRate), left(float(sampleRate)), right(float(sampleRate)) {
    for (Smooth* s : {&feedback, &straight, &crossed, &panLeft, &panRight, &dry, &wet}) s->setTime(sampleRate, 0.015);
  }

  void setParam(int id, double value) { values[id] = float(value); }

  void paramsChanged() {
    const double w = 2 * M_PI * 16 * values[P::rate] / rate, shift = 2 * M_PI * values[P::phase] / 360;
    turnCos = std::cos(w), turnSin = std::sin(w);
    shiftCos = std::cos(shift), shiftSin = std::sin(shift);
    rest = (1 - std::pow(values[P::depth], 0.2f)) * 0.6f;
    swing = std::pow(10.f, 2.14f * values[P::width]) * 0.01f;

    feedback.set(values[P::feedback]);
    crossed.set(values[P::cross]);
    straight.set(1 - std::fabs(values[P::cross]));
    const auto pan = [](float side) { return 1.3f * (1.0f - 1.0f / (10.0f * side * side * side * side + 1.0f)); };
    panLeft.set(pan(1 - values[P::pan]));
    panRight.set(pan(1 + values[P::pan]));
    const float mix = values[P::mix], gain = std::pow(10.f, values[P::output] / 20.f);
    dry.set(gain * std::min(1.f, (1 - mix) * 2));
    wet.set(gain * std::min(1.f, mix * 2));
  }

  void process(const float* const* in, float* const* out, int n) {
    for (int i = 0; i < n; ++i, count = (count + 1) & 15) {
      if (count == 0) {
        lightLeft = light(0.5 * (lfoSin + 1));
        lightRight = light(0.5 * (shiftCos * lfoSin + shiftSin * lfoCos + 1));
        const double c = turnSin * lfoCos + turnCos * lfoSin;
        lfoCos = turnCos * lfoCos - turnSin * lfoSin;
        lfoSin = c;
      }
      const bool tune = (count & 3) == 0;
      const float fb = float(feedback.next()), s = float(straight.next()), x = float(crossed.next());
      const float l = float(panLeft.next()) * left.process(in[0][i], lightLeft, fb, tune);
      const float r = float(panRight.next()) * right.process(in[1][i], lightRight, fb, tune);
      const float w = float(wet.next()), d = float(dry.next());
      out[0][i] = w * (l * s + r * x) + d * in[0][i];
      out[1][i] = w * (r * s + l * x) + d * in[1][i];
    }
    // The rotation loses or gains nothing worth hearing, but keep it at 1.
    const double size = 1.5 - 0.5 * (lfoSin * lfoSin + lfoCos * lfoCos);
    lfoSin *= size, lfoCos *= size;
  }

  void reset() {
    lfoSin = 0, lfoCos = 1;
    count = 0;
    left.clear(), right.clear();
    for (Smooth* s : {&feedback, &straight, &crossed, &panLeft, &panRight, &dry, &wet}) s->jump(s->target());
  }

  void meters(float* m) const {
    m[P::meter_lampLeft] = left.lamp;
    m[P::meter_lampRight] = right.lamp;
    m[P::meter_cellLeft] = left.resistance;
    m[P::meter_cellRight] = right.resistance;
  }

 private:
  /// The lamp's turn on/off characteristic by typical curves.
  float light(double lfo) const {
    const float x = std::clamp(rest + float(lfo) * swing, 0.f, 1.f);
    return 2.0f - 2.0f / (x + 1.0f);
  }

  double rate;
  float values[P::count] = {};
  Channel left, right;
  double turnCos = 1, turnSin = 0, shiftCos = 1, shiftSin = 0, lfoSin = 0, lfoCos = 1;
  float rest = 0, swing = 0, lightLeft = 0, lightRight = 0;
  int count = 0;
  Smooth feedback, straight, crossed, panLeft, panRight, dry, wet;
};
}  // namespace

FX_EXPORT(Vibe);
