// The phaser of Surge, from sst-effects as it is (include/sst/effects/Phaser.h,
// by the Surge Synth Team), GPL-3.0-or-later, with what a browser host needs.
#include "sst_host.hpp"
#include "sst/effects/Phaser.h"

// The one filter method every coefficient goes through (once in 128 samples),
// as in sst-filters' BiquadFilter.h, and then rid of what is too small to
// hear: the stages run it sample by sample, where the original leaves a dying
// tail to the processor's flush-to-zero.
namespace sst::filters::Biquad {
template <>
inline void BiquadFilter<fx::SstHost::GS, 16, fx::SstHost>::set_coef(double a0, double a1, double a2, double b0, double b1, double b2) {
  const double a0inv = 1 / a0;
  const double values[5] = {a1 * a0inv, a2 * a0inv, b0 * a0inv, b1 * a0inv, b2 * a0inv};
  vlag* const lags[5] = {&this->a1, &this->a2, &this->b0, &this->b1, &this->b2};
  for (int i = 0; i < 5; ++i) {
    if (first_run) lags[i]->startValue(values[i]);
    lags[i]->newValue(values[i]);
    if (std::fabs(lags[i]->v.d[0] - values[i]) < 1e-20) lags[i]->v.d[0] = values[i];
  }
  first_run = false;
  for (double* state : {&reg0.d[0], &reg0.d[1], &reg1.d[0], &reg1.d[1]})
    if (std::fabs(*state) < 1e-20) *state = 0;
}
}  // namespace sst::filters::Biquad

namespace {
using namespace fx;

class SurgePhaser {
  using Phaser = sst::effects::phaser::Phaser<SstHost>;
  SstHost::GS global;
  SstHost::ES flags;
  Phaser phaser;
  double values[P::count] = {};

 public:
  explicit SurgePhaser(double sampleRate) : global{sampleRate}, phaser(&global, &flags, nullptr) {
    phaser.paramStorage[Phaser::ph_stages] = 16;
    phaser.init_stages();  // all the filters now, not when the count rises
    phaser.onSampleRateChanged();
  }

  void setParam(int id, double v) { values[id] = v; }

  void paramsChanged() {
    float* p = phaser.paramStorage;
    p[Phaser::ph_center] = values[P::center];
    p[Phaser::ph_feedback] = values[P::feedback];
    p[Phaser::ph_sharpness] = values[P::sharpness];
    p[Phaser::ph_mod_depth] = values[P::depth];
    p[Phaser::ph_stereo] = values[P::stereo];
    p[Phaser::ph_mix] = std::fmax(1e-9, values[P::mix]);  // its smoothing would creep into denormals
    p[Phaser::ph_width] = values[P::width];
    p[Phaser::ph_stages] = values[P::stages];
    p[Phaser::ph_spread] = values[P::spread];
    p[Phaser::ph_mod_wave] = values[P::wave];
    p[Phaser::ph_tone] = values[P::tone];

    const bool hold = values[P::hold] > 0.5, sync = values[P::sync] > 0.5;
    flags.off[Phaser::ph_mod_rate] = hold;
    flags.synced[Phaser::ph_mod_rate] = sync;
    flags.off[Phaser::ph_tone] = values[P::toneOn] < 0.5;
    // With the LFO off, the effect reads its place from the rate's range.
    p[Phaser::ph_mod_rate] = hold ? -7 + 16 * values[P::position] : sync ? syncedRate(values[P::division]) : std::log2(values[P::rate]);
  }

  void setTempo(double bpm) { global.tempo = bpm; }
  void seed(uint32_t s) { phaser.modLFO.rng.reseed(s); }

  void process(const float* const* in, float* const* out, int n) {
    runBlocks(phaser, in, out, n);
    phaser.dL = std::fabs(phaser.dL) < 1e-20f ? 0 : phaser.dL;
    phaser.dR = std::fabs(phaser.dR) < 1e-20f ? 0 : phaser.dR;
  }

  void reset() {
    phaser.initialize();
    phaser.mix.set_target_instant(phaser.paramStorage[Phaser::ph_mix]);
    phaser.widthS.set_target_instant(SstHost::dbToLinear(&global, phaser.paramStorage[Phaser::ph_width]));
  }

  void meters(float* m) const {
    const auto lfo = phaser.modLFO.valueStereo();
    m[P::meter_left] = lfo[0];
    m[P::meter_right] = lfo[1];
  }
};
}  // namespace

FX_EXPORT(SurgePhaser);
