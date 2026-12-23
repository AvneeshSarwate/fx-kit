// What an effect gives the browser host: include this, write a class, and end
// one source file with FX_EXPORT(TheClass).
//
//   struct Effect {
//     explicit Effect(double sampleRate);         // may allocate and be slow: it runs off the audio thread
//     void setParam(int id, double value);        // ids: fx::P::key, from def.js; arrives between blocks
//     void process(const float* const* in, float* const* out, int n);   // n <= 128; stereo; in != out
//     void reset();                               // silence: clear tails, keep parameters
//     // Any of these, if it has them:
//     void paramsChanged();                       // once after each batch of setParam
//     void setTempo(double bpm);
//     void seed(uint32_t);                        // a different one for every instance
//     int latency() const;                        // samples
//     void meters(float* m) const;                // def.js METERS values, read about 30 times a second
//     void message(const uint8_t* bytes, int size);   // structured state (see "data" in README)
//   };
//
// With `sidechain: true` in def.js, in[2] and in[3] are the sidechain's
// channels (the main input's when nothing is connected to it).
#pragma once
#include <cmath>
#include <cstdint>
#include <cstring>
#include <new>
#include "fx_params.hpp"  // made from def.js by the build

namespace fx {
constexpr int kBlock = 128;

/// Wasm has no flush-to-zero: put feedback state through this (every sample
/// or once a block), or a dying tail makes the processor crawl.
template <class T>
inline T flush(T x) { return std::fabs(x) < T(1e-15) ? T(0) : x; }

/// One-pole smoothing for a parameter. `next()` per sample, or `skip(n)`.
class Smooth {
 public:
  void setTime(double sampleRate, double seconds) { k_ = seconds > 0 ? 1.0 - std::exp(-1.0 / (seconds * sampleRate)) : 1.0; }
  void set(double target) { target_ = target; if (!started_) { value_ = target; started_ = true; } }
  void jump(double v) { value_ = target_ = v; started_ = true; }
  double next() { value_ += (target_ - value_) * k_; return value_; }
  double skip(int n) { value_ += (target_ - value_) * (1.0 - std::pow(1.0 - k_, n)); return value_; }
  double value() const { return value_; }
  double target() const { return target_; }
 private:
  double k_ = 0.002, value_ = 0, target_ = 0;
  bool started_ = false;
};

template <class T>
struct Host {
  alignas(16) float in[4][kBlock] = {};
  alignas(16) float out[2][kBlock] = {};
  float meter[P::meterCount + 1] = {};
  uint8_t* bytes = nullptr;
  int capacity = 0;
  T effect;
  explicit Host(double sr) : effect(sr) {}
};
// The methods an effect may leave out.
template <class T> void paramsChanged(T& e) { if constexpr (requires { e.paramsChanged(); }) e.paramsChanged(); }
template <class T> void setTempo(T& e, double bpm) { if constexpr (requires { e.setTempo(bpm); }) e.setTempo(bpm); }
template <class T> void seed(T& e, uint32_t s) { if constexpr (requires { e.seed(s); }) e.seed(s); }
template <class T> int latency(T& e) { if constexpr (requires { e.latency(); }) return e.latency(); else return 0; }
template <class T> void meters(T& e, float* m) { if constexpr (requires { e.meters(m); }) e.meters(m); }
template <class T> void message(T& e, const uint8_t* b, int n) { if constexpr (requires { e.message(b, n); }) e.message(b, n); }
}  // namespace fx

#define FX_FN(name) extern "C" __attribute__((used, export_name(#name)))
#define FX_EXPORT(T)                                                                                        \
  using FxHost = fx::Host<T>;                                                                               \
  FX_FN(fx_create) FxHost* fx_create(double sr) {                                                           \
    /* zeroed first: some upstream code reads members it never set */                                       \
    void* at = ::operator new(sizeof(FxHost), std::align_val_t(alignof(FxHost)));                           \
    std::memset(at, 0, sizeof(FxHost));                                                                     \
    auto* h = new (at) FxHost(sr);                                                                          \
    for (int i = 0; i < fx::P::count; ++i) h->effect.setParam(i, fx::P::defaults[i]);                       \
    fx::paramsChanged(h->effect);                                                                           \
    return h;                                                                                               \
  }                                                                                                         \
  FX_FN(fx_in) float* fx_in(FxHost* h, int c) { return h->in[c]; }                                          \
  FX_FN(fx_out) float* fx_out(FxHost* h, int c) { return h->out[c]; }                                       \
  FX_FN(fx_set) void fx_set(FxHost* h, int id, double v) { if (id >= 0 && id < fx::P::count) h->effect.setParam(id, v); }\
  FX_FN(fx_set_done) void fx_set_done(FxHost* h) {                                                          \
    fx::paramsChanged(h->effect);                                                                           \
  }                                                                                                         \
  FX_FN(fx_process) void fx_process(FxHost* h, int n) {                                                     \
    const float* in[4] = {h->in[0], h->in[1], h->in[2], h->in[3]};                                          \
    float* out[2] = {h->out[0], h->out[1]};                                                                 \
    h->effect.process(in, out, n);                                                                          \
  }                                                                                                         \
  FX_FN(fx_reset) void fx_reset(FxHost* h) { h->effect.reset(); }                                           \
  FX_FN(fx_tempo) void fx_tempo(FxHost* h, double bpm) {                                                    \
    fx::setTempo(h->effect, bpm);                                                                           \
  }                                                                                                         \
  FX_FN(fx_seed) void fx_seed(FxHost* h, uint32_t s) {                                                      \
    fx::seed(h->effect, s);                                                                                 \
  }                                                                                                         \
  FX_FN(fx_latency) int fx_latency(FxHost* h) {                                                             \
    return fx::latency(h->effect);                                                                          \
  }                                                                                                         \
  FX_FN(fx_meters) float* fx_meters(FxHost* h) {                                                            \
    fx::meters(h->effect, h->meter);                                                                        \
    return h->meter;                                                                                        \
  }                                                                                                         \
  /* Where to write `size` bytes for fx_message; grows only here. */                                        \
  FX_FN(fx_bytes) uint8_t* fx_bytes(FxHost* h, int size) {                                                  \
    if (size > h->capacity) { delete[] h->bytes; h->capacity = size * 2; h->bytes = new uint8_t[h->capacity]; }\
    return h->bytes;                                                                                        \
  }                                                                                                         \
  FX_FN(fx_message) void fx_message(FxHost* h, int size) {                                                  \
    fx::message(h->effect, h->bytes, size);                                                                 \
  }                                                                                                         \
  static_assert(true, "")
