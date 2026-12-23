// The pieces of JUCE and chowdsp_utils that the tape effect stands on, for two
// channels at once in a pair of doubles.
//
// After JUCE (juce_Oversampling, juce_FilterDesign, juce_SmoothedValue,
// juce_Random, juce_DelayLine), Copyright (c) Raw Material Software Limited,
// and chowdsp_utils (DelayLine, IIRFilter, LevelDetector), Copyright (c)
// Jatin Chowdhury; both used under GPL-3.0-or-later.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace tape {
constexpr double kPi = 3.14159265358979323846, kTwoPi = 2 * kPi;

// ------------------------------------------------------- two doubles, left and right
typedef double V2 __attribute__((vector_size(16)));
typedef long long M2 __attribute__((vector_size(16)));

inline V2 both(double x) { return V2{x, x}; }
inline V2 choose(M2 mask, V2 a, V2 b) { return (V2)((mask & (M2)a) | (~mask & (M2)b)); }
constexpr long long kSign = (long long)0x8000000000000000ull;
inline V2 absolute(V2 x) { return (V2)((M2)x & M2{~kSign, ~kSign}); }
inline V2 withSign(V2 size, V2 sign) { return (V2)((M2)size | ((M2)sign & M2{kSign, kSign})); }
inline V2 least(V2 a, V2 b) { return choose(a < b, a, b); }
/** Zero for what is too small to hear, so that tails do not end in denormals. */
inline void settle(V2& x) { x = choose(absolute(x) > both(1e-15), x, both(0)); }

// ------------------------------------------------------- smoothing
/** juce::SmoothedValue: a straight line, or a constant ratio, over a set number of steps. */
template <bool ratio>
struct Ramp {
  double now = ratio ? 1 : 0, target = now, step = 0;
  int length = 0, left = 0;
  void setLength(double steps) { length = int(steps); }
  void jump(double v) { now = target = v; left = 0; }
  void set(double v) {
    if (v == target) return;
    if (length <= 0) return jump(v);
    target = v;
    left = length;
    step = ratio ? std::exp((std::log(std::fabs(target)) - std::log(std::fabs(now))) / left) : (target - now) / left;
  }
  bool moving() const { return left > 0; }
  double next() {
    if (left <= 0) return target;
    if (--left == 0) return now = target;
    return now = ratio ? now * step : now + step;
  }
  double skip(int n) {
    if (n >= left) { left = 0; return now = target; }
    now = ratio ? now * std::pow(step, n) : now + step * n;
    left -= n;
    return now;
  }
};
using Line = Ramp<false>;
using Glide = Ramp<true>;

/** Switches a section on and off with a crossfade. */
struct Switch {
  bool on = false;
  double wet = 0;
  bool running() const { return on || wet > 0; }
  bool fading() const { return wet != (on ? 1 : 0); }
  void jump() { wet = on ? 1 : 0; }
  V2 mix(V2 dry, V2 x) {
    if (!fading()) return x;
    wet = on ? std::min(1.0, wet + 1.0 / 512) : std::max(0.0, wet - 1.0 / 512);
    return dry + wet * (x - dry);
  }
};

/** juce::Random. */
struct Random {
  uint64_t seed = 1;
  int next() { seed = (seed * 0x5deece66dull + 11) & 0xffffffffffffull; return int(uint32_t(seed >> 16)); }
  float unit() { return std::min(1.f - 1.f / 16777216.f, float(uint32_t(next())) * (1.f / 4294967296.f)); }
  int between(int a, int b) { return b > a ? a + int((uint64_t(uint32_t(next())) * uint64_t(b - a)) >> 32) : a; }
};

// ------------------------------------------------------- filters
struct Biquad {
  double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
  V2 z1{}, z2{};
  V2 operator()(V2 x) {
    const V2 y = z1 + x * b0;
    z1 = z2 + x * b1 - y * a1;
    z2 = x * b2 - y * a2;
    return y;
  }
  void reset() { z1 = z2 = V2{}; }
  void settled() { settle(z1); settle(z2); }
};

/** A fourth-order Butterworth high pass. */
struct DCBlocker {
  Biquad f[2];
  void setUp(double sampleRate, double hz) {
    const double c = 1 / std::tan(kPi * hz / sampleRate), phi = c * c;
    for (int i = 0; i < 2; ++i) {
      const double K = c * (-2 * std::cos((2 * i + 5) * kPi / 8)), a0 = phi + K + 1;
      f[i].b0 = f[i].b2 = phi / a0;
      f[i].b1 = -2 * f[i].b0;
      f[i].a1 = 2 * (1 - phi) / a0;
      f[i].a2 = (phi - K + 1) / a0;
    }
  }
  V2 operator()(V2 x) { return f[1](f[0](x)); }
  void reset() { for (auto& x : f) x.reset(); }
  void settled() { for (auto& x : f) x.settled(); }
};

/** A ring of samples, read at a fraction by Lagrange interpolation. A delay of 0 is the newest one. */
struct Delay {
  std::vector<V2> ring;
  int mask = 0, at = 0;
  explicit Delay(int size) : ring(size), mask(size - 1) {}
  void push(V2 x) { at = (at - 1) & mask; ring[at] = x; }
  void reset() { std::fill(ring.begin(), ring.end(), V2{}); at = 0; }
  V2 tap(int i) const { return ring[(at + i) & mask]; }

  V2 third(double delay) const {
    int i = int(delay);
    double f = delay - i;
    if (i >= 1) { f += 1; i -= 1; }
    const double d1 = f - 1, d2 = f - 2, d3 = f - 3;
    return tap(i) * (-d1 * d2 * d3 / 6) + f * (tap(i + 1) * (d2 * d3 * 0.5) + tap(i + 2) * (-d1 * d3 * 0.5) + tap(i + 3) * (d1 * d2 / 6));
  }

  V2 fifth(double delay) const {
    int i = int(delay);
    double f = delay - i;
    if (i >= 2) { f += 2; i -= 2; }
    const double d1 = f - 1, d2 = f - 2, d3 = f - 3, d4 = f - 4, d5 = f - 5;
    return tap(i) * (-d1 * d2 * d3 * d4 * d5 / 120)
         + f * (tap(i + 1) * (d2 * d3 * d4 * d5 / 24) + tap(i + 2) * (-d1 * d3 * d4 * d5 / 12) + tap(i + 3) * (d1 * d2 * d4 * d5 / 12)
              + tap(i + 4) * (-d1 * d2 * d3 * d5 / 24) + tap(i + 5) * (d1 * d2 * d3 * d4 / 120));
  }
};

// ------------------------------------------------------- oversampling
/** Half of a half-band filter pair: two chains of allpasses, one for the even samples and one for the odd. */
struct HalfBand {
  static constexpr int kMost = 12;
  double a[kMost];
  V2 z[kMost] = {};
  int count = 0, direct = 0;
  double latency = 0;  // in samples of the higher rate

  /** juce::dsp::FilterDesign::designIIRLowpassHalfBandPolyphaseAllpassMethod */
  void design(double transitionWidth, double stopbandDb) {
    const double wt = kTwoPi * transitionWidth, ds = std::pow(10.0, stopbandDb / 20);
    const double k = std::pow(std::tan((kPi - wt) / 4), 2.0), kp = std::sqrt(1 - k * k);
    const double e = (1 - std::sqrt(kp)) / (1 + std::sqrt(kp)) * 0.5;
    const double q = e + 2 * std::pow(e, 5.0) + 15 * std::pow(e, 9.0) + 150 * std::pow(e, 13.0);
    const double k1 = ds * ds / (1 - ds * ds);
    int n = int(std::ceil(std::log(k1 * k1 / 16) / std::log(q)));
    if (n % 2 == 0) ++n;
    if (n == 1) n = 3;
    count = std::min(kMost, (n - 1) / 2);
    direct = count - count / 2;
    double delay[2] = {0, 1};
    for (int i = 1; i <= count; ++i) {
      double num = 0, den = 0, delta = 1;
      for (int m = 0; std::fabs(delta) > 1e-100; ++m) {
        delta = (m % 2 ? -1 : 1) * std::pow(q, m * (m + 1)) * std::sin((2 * m + 1) * kPi * i / n);
        num += delta;
      }
      num *= 2 * std::pow(q, 0.25);
      delta = 1;
      for (int m = 1; std::fabs(delta) > 1e-100; ++m) {
        delta = (m % 2 ? -1 : 1) * std::pow(q, m * m) * std::cos(m * kTwoPi * i / n);
        den += delta;
      }
      den = 1 + 2 * den;
      const double w = num / den, api = std::sqrt((1 - w * w * k) * (1 - w * w / k)) / (1 + w * w);
      const double alpha = (1 - api) / (1 + api);
      const int path = (i - 1) % 2;
      a[path * direct + (i - 1) / 2] = alpha;
      delay[path] += 2 * (1 - alpha) / (1 + alpha);
    }
    latency = 0.5 * (delay[0] + delay[1]);
  }
  V2 chain(V2 x, int from, int to) {
    for (int i = from; i < to; ++i) {
      const V2 y = a[i] * x + z[i];
      z[i] = x - a[i] * y;
      x = y;
    }
    return x;
  }
};

/** juce::dsp::Oversampling with its minimum-phase filters at "maximum quality", up to eight times. */
class Oversampler {
 public:
  static constexpr int kStages = 3, kFactor = 1 << kStages;
  Oversampler() {
    for (int i = 0; i < kStages; ++i) {
      const double width = i == 0 ? 0.5 : 1;
      up[i].design(0.10 * width, -90 + 10 * i);
      down[i].design(0.12 * width, -75 + 10 * i);
    }
  }
  int stages = 1;
  double latency() const {
    double sum = 0;
    for (int i = 0; i < stages; ++i) sum += (up[i].latency + down[i].latency) / (2 << i);
    return sum;
  }
  void reset() {
    for (int i = 0; i < kStages; ++i) {
      std::fill(up[i].z, up[i].z + HalfBand::kMost, V2{});
      std::fill(down[i].z, down[i].z + HalfBand::kMost, V2{});
      last[i] = V2{};
    }
  }
  /** In place: `x` has room for n << stages. */
  void raise(V2* x, int n) {
    for (int s = 0; s < stages; ++s, n *= 2) {
      HalfBand& h = up[s];
      // Back to front would run the filters backwards, so the input moves out of the way.
      std::copy(x, x + n, spare);
      for (int i = 0; i < n; ++i) {
        x[2 * i] = h.chain(spare[i], 0, h.direct);
        x[2 * i + 1] = h.chain(spare[i], h.direct, h.count);
      }
    }
  }
  void lower(V2* x, int n) {
    for (int s = stages - 1; s >= 0; --s) {
      HalfBand& h = down[s];
      const int m = n << s;
      for (int i = 0; i < m; ++i) {
        const V2 even = h.chain(x[2 * i], 0, h.direct), odd = h.chain(x[2 * i + 1], h.direct, h.count);
        x[i] = 0.5 * (last[s] + even);
        last[s] = odd;
      }
    }
    for (int s = 0; s < stages; ++s) {
      for (int i = 0; i < HalfBand::kMost; ++i) { settle(up[s].z[i]); settle(down[s].z[i]); }
      settle(last[s]);
    }
  }

 private:
  HalfBand up[kStages], down[kStages];
  V2 last[kStages] = {};
  V2 spare[128 * kFactor / 2];
};
}  // namespace tape
