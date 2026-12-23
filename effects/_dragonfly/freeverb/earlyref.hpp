/**
 *  Early Reflection Class
 *
 *  Copyright (C) 2006-2018 Teru Kamogashira
 *
 *  This program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation; either version 2 of the License, or
 *  (at your option) any later version.
 *
 *  After ../../../upstream/dragonfly-reverb/common/freeverb/earlyref.cpp, with only what Dragonfly Reverb
 *  uses: the taps of preset 1. Different: a new size fades from the old taps to
 *  the new ones, keeps what is in the lines and allocates nothing; the width is
 *  smoothed; mute() clears the last filters too.
 */
#pragma once
#include "freeverb/biquad.hpp"
#include "freeverb/efilter.hpp"
#include "freeverb/lines.hpp"

namespace fv3 {

class earlyref_f {
 public:
  /// `largest` is the largest factor setRSFactor will be given.
  earlyref_f(float rate, float largest) : fs(rate) {
    for (Tape* line : {&lineL, &lineR}) line->setsize(long(largest * fs * 0.0806f) + 16);
    // 0.2 ms whatever was asked for before: a new sample rate sets it so upstream.
    const long cross = long(fs * 0.2f / 1000.0f);
    LtoR.setsize(cross);
    RtoL.setsize(cross);
    for (biquad_f* f : {&crossL, &crossR}) f->setAPF_RBJ(750, 4, fs, FV3_BIQUAD_RBJ_BW);
    for (biquad_f* f : {&spreadL, &spreadR}) f->setAPF_RBJ(150, 4, fs, FV3_BIQUAD_RBJ_BW);
    setoutputlpf(20000);
    setoutputhpf(4);
    smoothing = 1 - std::exp(-1 / (0.02f * fs));
  }

  void setRSFactor(float factor) {
    static constexpr float left[kTaps] = {0.0199, 0.0354, 0.0389, 0.0414, 0.0699, 0.0796};
    static constexpr float right[kTaps] = {0.0209, 0.0364, 0.0399, 0.0424, 0.0709, 0.0806};
    if (fade != Tape::kFade) for (int i = 0; i < kTaps; ++i) oldL[i] = tapL[i], oldR[i] = tapR[i];
    for (int i = 0; i < kTaps; ++i) {
      tapL[i] = 1 + long(fs * factor * left[i]);
      tapR[i] = 1 + long(fs * factor * right[i]);
    }
    fade = oldL[0] ? Tape::kFade : 0;
  }
  void setwidth(float width) { wet1To = width / 2 + 0.5f; wet2To = (1 - width) / 2; }
  void setoutputlpf(float hz) { for (iir_1st_f* f : {&lpfL, &lpfR}) f->setLPF_BW(std::fmin(hz, fs / 2), fs); }
  void setoutputhpf(float hz) { for (iir_1st_f* f : {&hpfL, &hpfR}) f->setHPF_BW(std::fmin(hz, fs / 2), fs); }

  void mute() {
    for (Tape* line : {&lineL, &lineR}) line->mute();
    for (delay_f* d : {&LtoR, &RtoL}) d->mute();
    for (biquad_f* f : {&crossL, &crossR, &spreadL, &spreadR}) f->mute();
    for (iir_1st_f* f : {&lpfL, &lpfR, &hpfL, &hpfR}) f->mute();
    fade = 0;
    wet1 = wet1To;
    wet2 = wet2To;
  }

  void processreplace(const float* inL, const float* inR, float* outL, float* outR, int n) {
    static constexpr float left[kTaps] = {1.020, 0.818, 0.635, 0.719, 0.267, 0.242};
    static constexpr float right[kTaps] = {1.021, 0.820, 0.633, 0.722, 0.187, 0.243};
    for (int i = 0; i < n; ++i) {
      lineL.write(inL[i]);
      lineR.write(inR[i]);
      float l = 0, r = 0;
      for (int k = 0; k < kTaps; ++k) l += left[k] * lineL.read(tapL[k]);
      for (int k = 0; k < kTaps; ++k) r += right[k] * lineR.read(tapR[k]);
      if (fade) {
        float a = 0, b = 0;
        for (int k = 0; k < kTaps; ++k) a += left[k] * lineL.read(oldL[k]), b += right[k] * lineR.read(oldR[k]);
        const float f = float(fade--) * (1.f / Tape::kFade);
        l += f * (a - l);
        r += f * (b - r);
      }
      wet1 += smoothing * (wet1To - wet1);
      wet2 += smoothing * (wet2To - wet2);
      outL[i] = lpfL(hpfL(spreadL(wet1 * l + wet2 * crossL(RtoL(inR[i] + r)))));
      outR[i] = lpfR(hpfR(spreadR(wet1 * r + wet2 * crossR(LtoR(inL[i] + l)))));
    }
  }

 private:
  static constexpr int kTaps = 6;
  float fs, smoothing;
  Tape lineL, lineR;
  delay_f LtoR, RtoL;
  biquad_f crossL, crossR, spreadL, spreadR;
  iir_1st_f lpfL, lpfR, hpfL, hpfR;
  long tapL[kTaps] = {}, tapR[kTaps] = {}, oldL[kTaps] = {}, oldR[kTaps] = {};
  int fade = 0;
  float wet1 = 1, wet2 = 0, wet1To = 1, wet2To = 0;
};

}  // namespace fv3
