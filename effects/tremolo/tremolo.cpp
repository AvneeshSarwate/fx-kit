// The Tremolo of Guitarix, after ../../upstream/guitarix/trunk/src/faust/tremolo.dsp:
// a model of a vactrol tremolo unit by "transmogrifox".
//
//   Copyright (C) Hermann Meyer, James Warden, Andreas Degert, Pete Shorthose
//   GPL-2.0-or-later
//
// Changes: README.md.
#include <algorithm>
#include "fx_api.hpp"

namespace {
using namespace fx;

/// A lamp and photocell in one, over a 2.7k resistor.
class Vactrol {
 public:
  void prepare(double sampleRate) { period = 1 / sampleRate; }
  void clear(double light) {
    // Settled: as bright as it is lit.
    cell = std::pow(light, 1.9);
  }
  /// The gain for `light`, 0 to 1.
  double operator()(double light) {
    const double held = cell * (1 - alpha(cell));
    cell = held + alpha(held) * std::pow(light, 1.9);
    return gain = R1 / (std::exp(kLogRa / std::log(kB * cell + M_E)) + R1);
  }
  double gain = 0;

 private:
  static constexpr double R1 = 2700, dTC = 0.06;
  static constexpr double kLogRa = 13.815510557964274;  // log(1e6), the cell in the dark
  static constexpr double kB = 8.551967507929417;       // exp(log(1e6) / log(300)) - e
  static constexpr double kMinTC = 2.4849066497880004;  // -log(0.005 / dTC)
  double alpha(double x) const { return period / (period + dTC * std::exp(-kMinTC * x)); }
  double period = 1, cell = 0;
};

class Tremolo {
 public:
  explicit Tremolo(double sampleRate) : rate(sampleRate) {
    for (Vactrol& v : cells) v.prepare(sampleRate);
    for (Smooth* s : {&depth, &offset, &mix, &output}) s->setTime(sampleRate, 0.015);
  }

  void setParam(int id, double value) { values[id] = value; }

  void paramsChanged() {
    step = values[P::rate] / rate;
    shape = int(values[P::shape]);
    depth.set(values[P::depth]);
    offset.set(values[P::phase] / 360);
    mix.set(values[P::mix]);
    output.set(std::pow(10., values[P::output] / 20));
  }

  void process(const float* const* in, float* const* out, int n) {
    for (int i = 0; i < n; ++i) {
      const double d = depth.next(), o = offset.next(), w = mix.next(), level = output.next();
      const double left = cells[0](1 - d * (1 - lfo(phase)));
      const double right = o == 0 && same ? (cells[1] = cells[0]).gain : cells[1](1 - d * (1 - lfo(phase + o)));
      out[0][i] = float(level * in[0][i] * (1 - w + w * left));
      out[1][i] = float(level * in[1][i] * (1 - w + w * right));
      phase += step;
      phase -= std::floor(phase);
    }
    // One cell does for both sides once they have come together.
    if (offset.target() != 0) same = false;
    else if (!same && std::fabs(offset.value()) < 1e-9) { offset.jump(0); same = std::fabs(cells[0].gain - cells[1].gain) < 1e-6; }
  }

  void reset() {
    phase = 0;
    for (Smooth* s : {&depth, &offset, &mix, &output}) s->jump(s->target());
    same = offset.target() == 0;
    cells[0].clear(1 - depth.target() * (1 - lfo(0)));
    cells[1].clear(1 - depth.target() * (1 - lfo(offset.target())));
  }

  void meters(float* m) const {
    m[P::meter_left] = float(cells[0].gain);
    m[P::meter_right] = float(cells[1].gain);
    m[P::meter_phase] = float(phase);
  }

 private:
  double lfo(double at) const {
    at -= std::floor(at);
    switch (shape) {
      case 0: return 1 - std::fabs(1 - 2 * at);            // up, then down
      case 1: return 0.5 + 0.5 * std::cos(2 * M_PI * at);  // from the top
      default: return at < 0.5 ? 1 : 0;
    }
  }

  double rate, step = 0, phase = 0;
  double values[P::count] = {};
  int shape = 0;
  bool same = true;
  Vactrol cells[2];
  Smooth depth, offset, mix, output;
};
}  // namespace

FX_EXPORT(Tremolo);
