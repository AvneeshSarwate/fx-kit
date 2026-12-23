// The spring reverb of Surge XT (by Jatin Chowdhury), GPL-3.0-or-later: the
// processor beside this file, and SpringReverbEffect.cpp's use of it.
#include "fx_api.hpp"
#include "SpringReverbProc.h"
#include "sst/basic-blocks/dsp/BlockInterpolators.h"

namespace {
using namespace fx;

class Spring {
  static constexpr int size = chowdsp::SpringReverbProc::BLOCK_SIZE;
  chowdsp::SpringReverbProc proc;
  chowdsp::SpringReverbProc::Params params;
  sst::basic_blocks::dsp::lipol_sse<size, false> mix;
  double values[P::count] = {};
  bool knocked = false;

 public:
  explicit Spring(double sampleRate) { proc.prepare(float(sampleRate), size); }

  void setParam(int id, double v) {
    // However short the press, it knocks once.
    if (id == P::knock && v > 0.5 && values[id] <= 0.5) knocked = true;
    values[id] = v;
  }

  void seed(uint32_t s) { proc.seed(s); }

  void process(const float* const* in, float* const* out, int n) {
    alignas(16) float dryL[size], dryR[size], wetL[size], wetR[size];
    for (int at = 0; at < n; at += size) {
      const int here = std::min(size, n - at);  // always all of it in a browser
      for (int i = 0; i < size; ++i) {
        dryL[i] = wetL[i] = i < here ? in[0][at + i] : 0.f;
        dryR[i] = wetR[i] = i < here ? in[1][at + i] : 0.f;
      }
      params.size = values[P::size];
      params.decay = values[P::decay];
      params.reflections = values[P::reflections];
      params.damping = values[P::damping];
      params.spin = values[P::spin];
      params.chaos = values[P::chaos];
      params.shake = knocked || values[P::knock] > 0.5;
      knocked = false;
      proc.setParams(params, here);
      proc.processBlock(wetL, wetR, here);
      mix.set_target_smoothed(float(std::fmax(1e-9, values[P::mix])));
      mix.fade_2_blocks_inplace(dryL, wetL, dryR, wetR, size >> 2);
      std::memcpy(out[0] + at, dryL, here * sizeof(float));
      std::memcpy(out[1] + at, dryR, here * sizeof(float));
    }
  }

  void reset() {
    proc.reset();
    knocked = false;
    mix.set_target_instant(float(values[P::mix]));
  }
};
}  // namespace

FX_EXPORT(Spring);
