// The chorus of Ultramaster KR-106 as an effect. The model itself is upstream's
// Source/DSP/KR106Chorus.h, compiled as it is:
//
//   Copyright (C) the Ultramaster KR-106 authors (see AUTHORS); GPL-3.0
//
// Added around it: rate and depth beside the switch positions, a dry/wet mix,
// a stereo dry path, one control for all of its noise, and different noise in
// the two channels (upstream seeds both the same).
#include <algorithm>
#include <cmath>
#include <vector>
#include "../../upstream/kr106/Source/DSP/KR106Chorus.h"
#include "fx_api.hpp"

namespace {
using namespace fx;
using Model = kr106::Chorus;

class Chorus {
 public:
  explicit Chorus(double sampleRate) : rate(float(sampleRate)) {
    for (Smooth* s : {&dry, &wet, &stereo, &gain}) s->setTime(sampleRate, 0.02);
    noise.setTime(sampleRate, 0.02);
    model.Init(rate);
  }

  void setParam(int id, double value) { values[id] = float(value); }

  void paramsChanged() {
    model.SetMode(int(values[P::mode]));
    model.mBbdDriveUser = values[P::drive];
    model.updateBbdDrive();
    tune();
    // Half way is the original balance; to either side one of them falls.
    const float mix = values[P::mix];
    dry.set(values[P::mode] > 0 ? std::min(1.f, 2.f - 2.f * mix) : 1.f);
    wet.set(std::min(1.f, 2.f * mix));
    stereo.set(values[P::stereo]);
    gain.set(std::pow(10.0, values[P::output] / 20.0));
    noise.set(values[P::noise]);
  }

  void process(const float* const* in, float* const* out, int n) {
    // The model's own multipliers; the hiss goes through mClockMul too.
    model.mClockMul = model.mMainsMul = float(noise.skip(n));
    for (int i = 0; i < n; ++i) {
      const float mono = 0.5f * (in[0][i] + in[1][i]);
      const int mode = model.mMode;
      float l, r;
      model.Process(mono, l, r);
      const float through = 1.f - model.mFade * (1.f - Model::kDryGain);  // of the dry sound, inside the model
      if (model.mMode != mode) {
        tune();
        model.mDelayDepth = model.mTargetDelayDepth;
      }
      const float w = float(wet.next()), d = float(dry.next()) * through, s = float(stereo.next()), g = float(gain.next());
      out[0][i] = g * (d * (mono + s * (in[0][i] - mono)) + w * (l - through * mono));
      out[1][i] = g * (d * (mono + s * (in[1][i] - mono)) + w * (r - through * mono));
    }
    for (auto* line : {&model.mLine0, &model.mLine1})
      for (auto* f : {&line->mPreFilter, &line->mPostFilter})
        for (float* z : {&f->mBiquad.mIC1eq, &f->mBiquad.mIC2eq, &f->mPole.mS}) *z = flush(*z);
    for (auto* ring : {&model.mClickRing0, &model.mClickRing1}) {
      ring->mLow = flush(ring->mLow);
      ring->mBand = flush(ring->mBand);
    }
  }

  void reset() {
    model.mMode = model.mPendingMode = int(values[P::mode]);
    model.mFade = model.mFadeTarget = 0.f;
    model.mDelayDepth = model.mTargetDelayDepth = 0.f;
    model.Init(rate);  // the buffers are there already: nothing is allocated
    tune();
    model.mDelayDepth = model.mTargetDelayDepth;
    for (auto* line : {&model.mLine0, &model.mLine1}) line->mSatDriveSmooth = line->mSatDrive;
    for (auto* click : {&model.mClick0, &model.mClick1, &model.mSlowClick0, &model.mSlowClick1}) click->Suppress();
    uint32_t s = seeded;
    for (auto* x : {&model.mLeakNoise0, &model.mLeakNoise1}) {
      x->mSeed = s = next(s);
      x->mHpState = x->mLpState = 0.f;
    }
    for (auto* x : {&model.mWetPink0, &model.mWetPink1}) {
      x->mSeed = s = next(s);
      x->mLpState = x->mShelfState = 0.f;
    }
    for (Smooth* x : {&dry, &wet, &stereo, &gain, &noise}) x->jump(x->target());
  }

  void seed(uint32_t s) { seeded = s; }

  void meters(float* m) const { m[P::meter_phase] = model.mLFO.mPhase; }

 private:
  static uint32_t next(uint32_t s) {  // splitmix, so that near seeds give far streams
    s += 0x9E3779B9u;
    s = (s ^ (s >> 16)) * 0x85EBCA6Bu;
    s = (s ^ (s >> 13)) * 0xC2B2AE35u;
    return s ^ (s >> 16);
  }

  /// The rate and depth of the switch position, scaled.
  void tune() {
    if (model.mMode == 0) return;
    constexpr float rates[] = {0, Model::kChorusIRate, Model::kChorusIIRate, Model::kChorusI_IIRate};
    constexpr float depths[] = {0, Model::kChorusIDelayDepthMs, Model::kChorusIIDelayDepthMs, Model::kChorusI_IIDelayDepthMs};
    model.mLFO.SetRate(rates[model.mMode] * values[P::rate], rate);
    model.mTargetDelayDepth = depths[model.mMode] * values[P::depth];
    model.mGainModScale = model.mTargetDelayDepth / Model::kChorusIDelayDepthMs;  // loudness of the ticks
  }

  float rate;
  Model model;
  float values[P::count] = {};
  Smooth dry, wet, stereo, gain, noise;
  uint32_t seeded = 1;
};
}  // namespace

FX_EXPORT(Chorus);
