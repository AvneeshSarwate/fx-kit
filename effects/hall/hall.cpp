/*
 * Dragonfly Hall Reverb for the browser
 * Copyright (c) 2018 Michael Willis, Rob van den Berg
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License as
 * published by the Free Software Foundation; either version 3 of
 * the License, or any later version.
 *
 * After ../../upstream/dragonfly-reverb/plugins/dragonfly-hall-reverb/DSP.cpp, around freeverb3's zrev2.
 */
#include "dragonfly.hpp"
#include "freeverb/zrev2.hpp"

namespace {
using namespace fx;

class Hall : public Dragonfly<fv3::zrev2_f> {
 public:
  explicit Hall(double sampleRate) : Dragonfly(sampleRate, 60.f / 10, 60.f / 80) { late.setwander(40); }

  void setParam(int id, double value) {
    const float v = float(value);
    if (v == values[id] && known[id]) return;
    values[id] = v;
    known[id] = true;
    switch (id) {
      case P::size: case P::predelay: case P::wander: lengths = true; break;
      case P::width: early.setwidth(v / 100); lateWidth(v / 100); break;
      case P::diffuse: late.setidiffusion1(v / 140); late.setapfeedback(v / 140); break;
      case P::lowCut: early.setoutputhpf(lowCut(v)); late.setoutputhpf(lowCut(v)); break;
      case P::highCut: early.setoutputlpf(v); late.setoutputlpf(v); break;
      case P::lowCross: late.setxover_low(v); break;
      case P::lowMult: late.setrt60_factor_low(v); break;
      case P::highCross: late.setxover_high(v); break;
      case P::highMult: late.setrt60_factor_high(v); break;
      case P::decay: late.setrt60(v); break;
      case P::spin: late.setspin(v); break;
      case P::modulation: {
        const float mod = v == 0 ? 0.001f : v / 100;  // none at all sounds bad, says the original
        late.setspinfactor(mod);
        late.setlfofactor(mod);
        break;
      }
    }
  }

  void paramsChanged() { levels(values[P::dry], values[P::early], values[P::late], values[P::earlySend]); }

  void process(const float* const* in, float* const* out, int n) {
    if (settled(n) && lengths) setLengths();
    render(in, in, out, n);
  }

  void reset() {
    setLengths();
    silence();
  }

 private:
  void setLengths() {
    if (values[P::size] != size) {
      size = values[P::size];
      early.setRSFactor(size / 10);
      late.setRSFactor(size / 80);
    }
    setPredelay(values[P::predelay]);
    late.setwander(values[P::wander]);
    lengths = false;
    changing();
  }

  float values[P::count] = {}, size = 0;
  bool known[P::count] = {}, lengths = true;
};
}  // namespace

FX_EXPORT(Hall);
