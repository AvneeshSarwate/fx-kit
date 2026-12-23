/*
 * Dragonfly Room Reverb for the browser
 * Copyright (c) 2018 Michael Willis, Rob van den Berg
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License as
 * published by the Free Software Foundation; either version 3 of
 * the License, or any later version.
 *
 * After ../../upstream/dragonfly-reverb/plugins/dragonfly-room-reverb/DSP.cpp, around freeverb3's progenitor2.
 */
#include "dragonfly.hpp"
#include "freeverb/progenitor2.hpp"

namespace {
using namespace fx;

class Room : public Dragonfly<fv3::progenitor2_f> {
 public:
  explicit Room(double sampleRate) : Dragonfly(sampleRate, 32.f / 10, 32.f / 10) {}

  void setParam(int id, double value) {
    const float v = float(value);
    if (v == values[id] && known[id]) return;
    values[id] = v;
    known[id] = true;
    switch (id) {
      case P::size: case P::predelay: lengths = true; break;
      case P::width: early.setwidth(v / 120); lateWidth(v / 100); break;
      case P::decay: late.setrt60(v); setBoost(); break;
      case P::lowBoost: setBoost(); break;
      case P::boostFreq: late.setdamp2(v); break;
      case P::diffuse: late.setidiffusion1(v / 120); late.setodiffusion1(v / 120); break;
      case P::spin: late.setspin(v); late.setspin2(std::sqrt(100.f - (10 - v) * (10 - v)) / 2); break;
      case P::wander: late.setwander(v / 200 + 0.1f); late.setwander2(v / 200 + 0.1f); break;
      case P::highCut: for (auto& f : lpf) f.setLPF_BW(std::fmin(v, rate / 2), rate); break;
      case P::lowCut: for (auto& f : hpf) f.setHPF_BW(lowCut(v), rate); break;
      case P::earlyDamp: early.setoutputlpf(v); break;
      case P::lateDamp: late.setdamp(v); late.setoutputdamp(v); break;
    }
  }

  void paramsChanged() { levels(values[P::dry], values[P::early], values[P::late], values[P::earlySend]); }

  void process(const float* const* in, float* const* out, int n) {
    if (settled(n) && lengths) setLengths();
    for (int c = 0; c < 2; ++c) for (int i = 0; i < n; ++i) filtered[c][i] = lpf[c](hpf[c](in[c][i]));
    const float* wet[2] = {filtered[0], filtered[1]};
    render(in, wet, out, n);
  }

  void reset() {
    setLengths();
    silence();
    for (int c = 0; c < 2; ++c) lpf[c].mute(), hpf[c].mute();
  }

 private:
  void setLengths() {
    if (values[P::size] != size) {
      size = values[P::size];
      early.setRSFactor(size / 10);
      late.setRSFactor(size / 10);
      setBoost();
    }
    setPredelay(values[P::predelay]);
    lengths = false;
    changing();
  }
  /// The original's boost, held below what would keep the lows up for more than
  /// 30 s: a small size with a decay near 2 s let them grow for ever.
  void setBoost() {
    const float scale = size / 10;
    const float asked = values[P::lowBoost] / 20 / std::pow(values[P::decay], 1.5f) * scale;
    const float loss = (19.45f / values[P::decay] - 0.523f) * scale;  // dB on the way from one side to the other
    late.setbassboost(std::fmin(asked, std::pow(10.f, loss / 20) - 1));
  }

  float values[P::count] = {}, size = 0;
  bool known[P::count] = {}, lengths = true;
  fv3::iir_1st_f lpf[2], hpf[2];
  float filtered[2][kBlock];
};
}  // namespace

FX_EXPORT(Room);
