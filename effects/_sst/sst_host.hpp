// What the effects of sst-effects ask of their host, for the browser ports:
// ConcreteConfig with real tempo sync, parameters that can be switched off,
// and a random source of its own. GPL-3.0-or-later, as sst-effects.
#pragma once
#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>
#include "fx_api.hpp"
#include "sst/effects/EffectCore.h"
#include "sst/effects/ConcreteConfig.h"

namespace fx {

struct SstHost : sst::effects::core::ConcreteConfig {
  struct GS {
    double sampleRate;
    double tempo = 120;
    uint32_t random = 1;
  };
  struct ES {
    bool synced[BC::maxParamCount] = {};
    bool off[BC::maxParamCount] = {};
  };
  using GlobalStorage = GS;
  using EffectStorage = ES;
  using BiquadAdapter = SstHost;

  static float envelopeRateLinear(GS* s, float f) { return std::pow(2.f, -f) * (blockSize / s->sampleRate); }
  static float temposyncRatio(GS* s, ES* e, int i) { return e->synced[i] ? float(s->tempo / 120) : 1.f; }
  static bool isDeactivated(ES* e, int i) { return e->off[i]; }
  static bool isTemposynced(ES* e, int i) { return e->synced[i]; }
  static bool isExtended(ES*, int) { return false; }
  static float rand01(GS* s) {
    s->random = s->random * 1664525u + 1013904223u;
    return float(s->random >> 8) * 0x1p-24f;
  }
  static double sampleRate(GS* s) { return s->sampleRate; }
  static double sampleRateInv(GS* s) { return 1.0 / s->sampleRate; }
  static float noteToPitch(GS*, float p) { return std::exp2(p / 12.f); }
  static float noteToPitchIgnoringTuning(GS*, float p) { return std::exp2(p / 12.f); }
  static float noteToPitchInv(GS*, float p) { return std::exp2(-p / 12.f); }
  static float dbToLinear(GS*, float f) { return std::pow(10.f, f / 20.f); }
};

/// Quarter notes in one turn of the LFO, for DIVISIONS in def.js.
inline constexpr float kDivisionBeats[] = {32, 16, 8, 4, 3, 2, 4 / 3.f, 1.5f, 1, 2 / 3.f, 0.75f, 0.5f, 1 / 3.f, 0.25f, 1 / 6.f, 0.125f};
/// The rate as these effects take it: log2 of Hz, or of Hz at 120 bpm when synced.
inline float syncedRate(double division) { return std::log2(2.f / kDivisionBeats[int(division)]); }

/// Runs an effect (blocks of 16, in place) over a block that is a multiple of 16, as the browser's 128 are.
template <class Effect>
void runBlocks(Effect& effect, const float* const* in, float* const* out, int n, float bias = 0.f) {
  constexpr int size = SstHost::blockSize;
  alignas(16) float l[size], r[size];
  for (int at = 0; at + size <= n; at += size) {
    for (int i = 0; i < size; ++i) {
      l[i] = in[0][at + i] + bias;
      r[i] = in[1][at + i] + bias;
    }
    effect.processBlock(l, r);
    std::memcpy(out[0] + at, l, sizeof l);
    std::memcpy(out[1] + at, r, sizeof r);
  }
  // Never in a browser: what is left over passes dry.
  for (int i = n & ~(size - 1); i < n; ++i) {
    out[0][i] = in[0][i];
    out[1][i] = in[1][i];
  }
}
}  // namespace fx
