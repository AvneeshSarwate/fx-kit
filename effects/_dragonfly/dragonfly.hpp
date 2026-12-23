/*
 * Dragonfly Reverb, what its hall and its room share
 * Copyright (c) 2018 Michael Willis, Rob van den Berg
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License as
 * published by the Free Software Foundation; either version 3 of
 * the License, or any later version.
 *
 * After ../../upstream/dragonfly-reverb/plugins/dragonfly-{hall,room}-reverb/DSP.cpp. Different: levels,
 * early send and width are smoothed, and what changes the length of delay lines
 * (size, predelay and so on) waits until the fade of the last such change is over.
 */
#pragma once
#include <cstdlib>
#include <initializer_list>

#include "fx_api.hpp"
#include "freeverb/earlyref.hpp"

template <class Late>
class Dragonfly {
 public:
  Dragonfly(double sampleRate, float largestEarly, float largestLate) : rate(float(sampleRate)), early(rate, largestEarly) {
    late.setMuteOnChange(false);
    late.setwet(0);
    late.setdryr(0);
    late.setwidth(1);  // the width is applied here, smoothed
    late.setSampleRate(rate);
    // The longest of everything first: nothing is allocated after this.
    late.setRSFactor(largestLate);
    late.setPreDelay(100);
    for (fx::Smooth* s : {&dry, &earlyLevel, &lateLevel, &send, &wet1, &wet2}) s->setTime(sampleRate, 0.02);
  }

  void seed(uint32_t s) { std::srand(s); }

 protected:
  void levels(float dryPct, float earlyPct, float latePct, float sendPct) {
    dry.set(dryPct / 100);
    earlyLevel.set(earlyPct / 100);
    lateLevel.set(latePct / 100);
    send.set(sendPct / 100);
  }
  void lateWidth(float width) {
    wet1.set(width / 2 + 0.5f);
    wet2.set((1 - width) / 2);
  }
  /// The line cannot be empty.
  void setPredelay(float ms) { late.setPreDelay(std::fmax(ms, 0.1f)); }
  /// A high-pass at 0 Hz would hold any offset for ever.
  static float lowCut(float hz) { return std::fmax(hz, 0.5f); }

  /// True when lines may change length again; `n` samples follow.
  bool settled(int n) {
    if (busy > 0) busy -= n;
    return busy <= 0;
  }
  void changing() { busy = fv3::Tape::kFade; }

  /// `wet` is what the reverb hears.
  void render(const float* const* in, const float* const* wet, float* const* out, int n) {
    early.processreplace(wet[0], wet[1], early_[0], early_[1], n);
    for (int i = 0; i < n; ++i) {
      const float s = float(send.next());
      for (int c = 0; c < 2; ++c) toLate[c][i] = s * early_[c][i] + wet[c][i];
    }
    late.processreplace(toLate[0], toLate[1], late_[0], late_[1], n);
    for (int i = 0; i < n; ++i) {
      const float d = float(dry.next()), e = float(earlyLevel.next()), l = float(lateLevel.next());
      const float a = float(wet1.next()), b = float(wet2.next());
      out[0][i] = d * in[0][i] + e * early_[0][i] + l * (late_[0][i] * a + late_[1][i] * b);
      out[1][i] = d * in[1][i] + e * early_[1][i] + l * (late_[1][i] * a + late_[0][i] * b);
    }
  }

  void silence() {
    early.mute();
    late.mute();
    busy = 0;
    for (fx::Smooth* s : {&dry, &earlyLevel, &lateLevel, &send, &wet1, &wet2}) s->jump(s->target());
  }

  float rate;
  fv3::earlyref_f early;
  Late late;

 private:
  fx::Smooth dry, earlyLevel, lateLevel, send, wet1, wet2;
  int busy = 0;
  float early_[2][fx::kBlock], toLate[2][fx::kBlock], late_[2][fx::kBlock];
};
