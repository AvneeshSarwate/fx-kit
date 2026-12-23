// The tape machine's magnetic hysteresis: the Jiles-Atherton model, solved for
// both channels at once.
//
// After Plugin/Source/Processors/Hysteresis (HysteresisOps, HysteresisProcessing,
// HysteresisSTN), Copyright (c) Jatin Chowdhury, GPL-3.0. The model and its
// constants are his; the arithmetic is rearranged so that one step of it takes
// two divisions and one exponential.
#pragma once
#include "blocks.hpp"

namespace tape {
enum Solver { RK2, RK4, NR4, NR8, STN, V1 };

namespace stn {
constexpr int kSize = 49;  // 5 inputs, two layers of 4 tanh, 1 output
constexpr float weights[11 * 21 * kSize] = {
#include "stn_weights.inc"
};
}  // namespace stn

/** What tanh is made of, for x >= 0: e^2x = (big + small) / (big - small), all finite and exact near 0. */
struct Tanh { V2 above, below; };  // tanh x = below / above
inline Tanh tanhParts(V2 x) {
  x = 2.0 * least(x, both(20));
  // e^x = 2^n (1 + 2rP / (Q - rP)), after Cephes.
  const V2 shifted = x * 1.4426950408889634 + 0x1.8p52;
  const V2 n = shifted - 0x1.8p52;
  const V2 r = x - n * 6.93145751953125e-1 - n * 1.42860682030941723212e-6;
  const V2 rr = r * r;
  const V2 p = r * ((1.2617719307481059087798e-4 * rr + 3.0299440770744196129956e-2) * rr + 1.0);
  const V2 d = ((3.0019850513866445504159e-6 * rr + 2.5244834034968410419224e-3) * rr + 2.2726554820815502876593e-1) * rr + 2.0 - p;
  const V2 s = (V2)((((M2)shifted) << 52) + (M2)both(1.0));
  const V2 grown = s * (2.0 * p);
  return {grown + (s + 1.0) * d, grown + (s - 1.0) * d};
}
inline V2 tanhOf(V2 x) {
  const Tanh t = tanhParts(absolute(x));
  return withSign(t.below / t.above, x);
}

class Hysteresis {
 public:
  void setSampleRate(double fs) {
    T = 1 / fs;
    Talpha = T / 1.9;
    corrected = 96000 / fs;
  }

  void cook(double drive, double width, double sat, bool v1) {
    const int s = std::clamp(int(20.f * float(sat)), 0, 20), w = std::clamp(int(10.f * float(width)), 0, 10);
    net = stn::weights + (w * 21 + s) * stn::kSize;
    Ms = 0.5 + 1.5 * (1 - sat);
    a = Ms / (0.01 + 6 * drive);
    c = std::sqrt(1 - width) - 0.01;
    k = 0.47875;
    limit = 20;
    if (v1) {
      k = 27e3;
      c = 0.17;
      Ms *= 50000;
      a = Ms / (0.01 + 40 * drive);
      limit = 100000;
    }
    oneOverA = 1 / a;
    nc = 1 - c;
    MsA = kAlpha * Ms / a;
    cMs = c * Ms / a;
    cMsA = kAlpha * cMs;
    cMsAA = cMsA / a;
  }

  void reset() { M1 = H1 = Hd1 = V2{}; }
  void settled() { settle(M1); settle(H1); settle(Hd1); }

  template <Solver solver>
  V2 step(V2 H) {
    V2 Hd = (1.75 / T) * (H - H1) - 0.75 * Hd1;
    V2 M;
    if constexpr (solver == RK2) {
      const V2 k1 = slope(M1, H1, Hd1) * T;
      M = M1 + slope(M1 + k1 * 0.5, (H + H1) * 0.5, (Hd + Hd1) * 0.5) * T;
    } else if constexpr (solver == RK4) {
      const V2 Hm = (H + H1) * 0.5, Hdm = (Hd + Hd1) * 0.5;
      const V2 k1 = slope(M1, H1, Hd1) * T;
      const V2 k2 = slope(M1 + k1 * 0.5, Hm, Hdm) * T;
      const V2 k3 = slope(M1 + k2 * 0.5, Hm, Hdm) * T;
      const V2 k4 = slope(M1 + k3, H, Hd) * T;
      M = M1 + (k1 + k4) * (1.0 / 6) + (k2 + k3) * (1.0 / 3);
    } else if constexpr (solver == STN) {
      M = network(H, Hd);
    } else {
      M = M1;
      const V2 before = slope(M1, H1, Hd1);
      for (int i = 0; i < (solver == NR4 ? 4 : 8); ++i) {
        V2 bend;
        const V2 now = slope<true>(M, H, Hd, &bend);
        M -= (M - M1 - Talpha * (now + before)) / (1.0 - Talpha * bend);
      }
    }
    const M2 good = absolute(M) <= both(limit);  // false for what is not a number
    M = choose(good, M, V2{});
    M1 = M;
    H1 = H;
    Hd1 = choose(good, Hd, V2{});
    return M;
  }

 private:
  static constexpr double kAlpha = 1.6e-3;

  /** dM/dt, and with `prime` its derivative by M. */
  template <bool prime = false>
  V2 slope(V2 M, V2 H, V2 Hd, V2* bend = nullptr) const {
    const V2 Q = (H + M * kAlpha) * oneOverA;
    const M2 nearZero = absolute(Q) < both(0.001);
    const Tanh t = tanhParts(absolute(Q));
    const V2 both1 = 1.0 / (Q * t.below);  // 1/Q and coth Q from one division
    const V2 oneOverQ = t.below * both1;
    const V2 coth = withSign(t.above * absolute(Q * both1), Q);
    const V2 oneOverQSq = oneOverQ * oneOverQ, cothSq = coth * coth;

    const V2 diff = choose(nearZero, Q * (1.0 / 3), coth - oneOverQ) * Ms - M;
    const V2 delta = choose(Hd >= V2{}, both(nc), both(-nc));
    const V2 kap = choose(delta * diff * nc > V2{}, both(nc), V2{});
    const V2 L1 = choose(nearZero, both(1.0 / 3), oneOverQSq - cothSq + 1.0);
    const V2 f1Denom = delta * k - kAlpha * diff;
    const V2 f2 = L1 * cMs, f3 = 1.0 - L1 * cMsA;
    const V2 both2 = 1.0 / (f1Denom * f3);
    const V2 result = Hd * (kap * diff + f2 * f1Denom) * both2;
    if constexpr (prime) {
      const V2 oneOverF1 = f3 * both2, oneOverF3 = f1Denom * both2;
      const V2 L2 = choose(nearZero, (-2.0 / 15) * Q, 2.0 * coth * (cothSq - 1.0) - 2.0 * oneOverQ * oneOverQSq);
      const V2 diff1 = L1 * MsA - 1.0;
      const V2 f1p = kap * (diff1 * oneOverF1 + diff * kAlpha * diff1 * (oneOverF1 * oneOverF1));
      const V2 f2p = L2 * cMsAA, f3p = L2 * (-kAlpha * cMsAA);
      *bend = (Hd * (f1p + f2p) - result * f3p) * oneOverF3;
    }
    return result;
  }

  /** The state transition network: small nets trained on the model, one for each step of saturation and bias. */
  V2 network(V2 H, V2 Hd) const {
    const double scale = 0.7071 / a, rate = scale / 6.0e4;
    const V2 in[5] = {H * scale, Hd * rate, H1 * scale, Hd1 * rate, M1};
    const float* w = net;
    V2 x[4], y[4];
    for (int o = 0; o < 4; ++o) {
      V2 sum = both(w[20 + o]);
      for (int i = 0; i < 5; ++i) sum += in[i] * double(w[4 * i + o]);
      x[o] = tanhOf(sum);
    }
    w += 24;
    for (int o = 0; o < 4; ++o) {
      V2 sum = both(w[16 + o]);
      for (int i = 0; i < 4; ++i) sum += x[i] * double(w[4 * i + o]);
      y[o] = tanhOf(sum);
    }
    w += 20;
    V2 sum = both(w[4]);
    for (int i = 0; i < 4; ++i) sum += y[i] * double(w[i]);
    return sum * corrected + M1;
  }

  double T = 1.0 / 96000, Talpha = T / 1.9, corrected = 1, limit = 20;
  double Ms = 1, a = 0.25, oneOverA = 4, k = 0.47875, c = 0.17, nc = 0.83, MsA = 0, cMs = 0, cMsA = 0, cMsAA = 0;
  const float* net = stn::weights;
  V2 M1{}, H1{}, Hd1{};
};
}  // namespace tape
