// The flanger of Surge, from sst-effects as it is (include/sst/effects/Flanger.h,
// by the Surge Synth Team), GPL-3.0-or-later, with what a browser host needs.
#include <stdexcept>
#include "sst_host.hpp"
#include "sst/effects/Flanger.h"

namespace {
using namespace fx;

class SurgeFlanger {
  struct Flanger : sst::effects::flanger::Flanger<SstHost> {
    using sst::effects::flanger::Flanger<SstHost>::Flanger;

    void reset() {
      initialize();
      widthS.set_target_instant(SstHost::dbToLinear(globalStorage, paramStorage[fl_width]) / 3.f);
    }

    /// Where each comb is tuned now, and how much of it there is.
    void combs(float* hz, float* level) const {
      for (int c = 0; c < 2; ++c)
        for (int i = 0; i < COMBS_PER_CHANNEL; ++i) {
          const float delay = delaybase[c][i].v * (1.f + lfoval[c][i].v * depth.v) + 1.f;
          hz[4 * c + i] = float(SstHost::sampleRate(globalStorage)) / std::fmax(1.f, delay);
          level[4 * c + i] = vweights[c][i];
        }
    }
  };
  SstHost::GS global;
  SstHost::ES flags;
  Flanger flanger;
  double values[P::count] = {};

 public:
  explicit SurgeFlanger(double sampleRate) : global{sampleRate}, flanger(&global, &flags, nullptr) { flanger.initialize(); }

  void setParam(int id, double v) { values[id] = v; }

  void paramsChanged() {
    float* p = flanger.paramStorage;
    p[Flanger::fl_mode] = values[P::mode];
    p[Flanger::fl_wave] = values[P::wave];
    p[Flanger::fl_depth] = values[P::depth];
    p[Flanger::fl_voices] = values[P::voices];
    p[Flanger::fl_voice_basepitch] = 69 + 12 * std::log2(values[P::basePitch] / 440);
    p[Flanger::fl_voice_spacing] = values[P::spacing];
    p[Flanger::fl_feedback] = values[P::feedback];
    p[Flanger::fl_damping] = values[P::damping];
    p[Flanger::fl_width] = values[P::width];
    p[Flanger::fl_mix] = values[P::mix];

    const bool sync = values[P::sync] > 0.5;
    flags.synced[Flanger::fl_rate] = sync;
    p[Flanger::fl_rate] = sync ? syncedRate(values[P::division]) : std::log2(values[P::rate]);
  }

  void setTempo(double bpm) { global.tempo = bpm; }
  void seed(uint32_t s) { global.random = s; }

  // The bias (-360 dB) keeps the dying feedback out of denormals.
  void process(const float* const* in, float* const* out, int n) { runBlocks(flanger, in, out, n, 1e-18f); }

  void reset() { flanger.reset(); }

  void meters(float* m) const { flanger.combs(m + P::meter_hzL1, m + P::meter_levelL1); }
};
}  // namespace

FX_EXPORT(SurgeFlanger);
