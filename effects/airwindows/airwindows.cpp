// Airwindows plugins as one effect: runs the chosen one of algorithms.hpp, and
// fades to a fresh one when the choice changes.
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <new>
#include "algorithms.hpp"
#include "fx_api.hpp"

namespace {
using namespace fx;
using airwindows::Algorithm;

constexpr size_t kLargest = std::max({
#define X(N) sizeof(airwindows::N::N),
    AIRWINDOWS_ALL(X)
#undef X
    size_t(0)});
constexpr int kSlots = 10;
constexpr int kStep = 32;  // samples between two values of a moving parameter

/// Room for any of the plugins, and the one now in it.
class Voice {
 public:
  Voice() = default;
  Voice(const Voice&) = delete;

  /// A new plugin in place of the old. Zeroed first: some leave members unset.
  void start(int algorithm, double rate, uint32_t seed) {
    std::memset(memory, 0, sizeof memory);
    switch (index = algorithm) {
#define X(N) case number_##N: plugin = new (memory) airwindows::N::N(rate, seed); break;
      AIRWINDOWS_ALL(X)
#undef X
    }
    std::fill(sent, sent + kSlots, -1.f);
  }

  void set(const float* values) {
    for (int i = 0; i < airwindows::kParameters[index]; ++i) {
      if (values[i] != sent[i]) plugin->setParameter(i, sent[i] = values[i]);
    }
  }

  void process(const float* const* in, float* const* out, int n) {
    // The plugins only read their inputs.
    float* from[2] = {const_cast<float*>(in[0]), const_cast<float*>(in[1])};
    float* to[2] = {out[0], out[1]};
    plugin->processReplacing(from, to, n);
  }

  int index = -1;

 private:
  enum : int {
#define X(N) number_##N,
    AIRWINDOWS_ALL(X)
#undef X
  };
  alignas(16) std::byte memory[kLargest];  // the plugins own nothing outside themselves
  Algorithm* plugin = nullptr;
  float sent[kSlots];
};

class Airwindows {
 public:
  explicit Airwindows(double sampleRate) : rate(sampleRate), fadeStep(float(1 / (0.01 * sampleRate))) {
    glide = float(1 - std::exp(-kStep / (0.015 * sampleRate)));
    mix.setTime(sampleRate, 0.01);
    gain.setTime(sampleRate, 0.01);
  }

  void seed(uint32_t s) {
    firstSeed = s;
    reset();
  }

  void setParam(int id, double value) {
    if (id == P::algorithm) wanted = std::clamp(int(value + 0.5), 0, airwindows::kAlgorithms - 1);
    else if (id >= P::p1 && id < P::p1 + kSlots) target[id - P::p1] = float(value);
    else if (id == P::mix) mix.set(value);
    else if (id == P::output) gain.set(std::pow(10.0, value / 20));
  }

  void process(const float* const* in, float* const* out, int n) {
    if (wanted != voices[now].index && fade >= 1) change();
    // In a fade the next choice waits, and the parameters are already for it.
    const bool waiting = wanted != voices[now].index;
    for (int at = 0; at < n;) {
      const bool moving = !waiting && move();
      const int count = moving ? std::min(kStep, n - at) : n - at;
      const float* from[2] = {in[0] + at, in[1] + at};
      float* to[2] = {out[0] + at, out[1] + at};
      voices[now].set(value);
      voices[now].process(from, to, count);
      if (!sound(to, count)) {
        // Some can be driven to infinity, and would stay there.
        voices[now].start(voices[now].index, rate, nextSeed());
        for (int c = 0; c < 2; ++c) std::fill(to[c], to[c] + count, 0.f);
      }
      at += count;
    }
    if (fade < 1) {
      float last[2][kBlock];
      float* to[2] = {last[0], last[1]};
      voices[1 - now].process(in, to, n);  // with the values it had
      if (!sound(to, n)) std::memset(last, 0, sizeof last);
      for (int i = 0; i < n; ++i) {
        fade = std::min(1.f, fade + fadeStep);
        for (int c = 0; c < 2; ++c) out[c][i] = last[c][i] + fade * (out[c][i] - last[c][i]);
      }
    }
    for (int i = 0; i < n; ++i) {
      const float wet = float(mix.next()), level = float(gain.next());
      for (int c = 0; c < 2; ++c) {
        out[c][i] = level * (wet == 1.f ? out[c][i] : in[c][i] + wet * (out[c][i] - in[c][i]));
        peaks[c] = std::max(peaks[c], std::fabs(in[c][i]));
        peaks[2 + c] = std::max(peaks[2 + c], std::fabs(out[c][i]));
      }
    }
  }

  void reset() {
    random = firstSeed;
    fade = 1;
    voices[now].start(wanted, rate, nextSeed());
    std::copy(target, target + kSlots, value);
    mix.jump(mix.target());
    gain.jump(gain.target());
    std::fill(peaks, peaks + 4, 0.f);
  }

  void meters(float* m) const {
    for (int i = 0; i < 4; ++i) {
      m[i] = 20 * std::log10(peaks[i] + 1e-6f);
      peaks[i] = 0;
    }
  }

 private:
  void change() {
    const bool first = voices[now].index < 0;
    if (!first) now = 1 - now;
    voices[now].start(wanted, rate, nextSeed());
    fade = first ? 1 : 0;
    std::copy(target, target + kSlots, value);
  }

  /// Takes the parameters a step towards where they were set.
  bool move() {
    bool moving = false;
    for (int i = 0; i < kSlots; ++i) {
      const float gap = target[i] - value[i];
      if (gap == 0) continue;
      const bool there = std::fabs(gap) < 1e-3f || (airwindows::kStepped[voices[now].index] >> i & 1);
      value[i] = there ? target[i] : value[i] + glide * gap;
      moving |= !there;
    }
    return moving;
  }

  /// False if there is something in it that is not a number, or absurdly large.
  static bool sound(const float* const* x, int n) {
    for (int c = 0; c < 2; ++c)
      for (int i = 0; i < n; ++i)
        if (!(std::fabs(x[c][i]) < 1e6f)) return false;
    return true;
  }

  uint32_t nextSeed() { return random = random * 1664525u + 1013904223u; }

  double rate;
  float fadeStep, glide;
  Voice voices[2];
  int now = 0, wanted = 0;
  float fade = 1;
  float target[kSlots] = {}, value[kSlots] = {};
  Smooth mix, gain;
  uint32_t firstSeed = 1, random = 1;
  mutable float peaks[4] = {};
};
}  // namespace

FX_EXPORT(Airwindows);
