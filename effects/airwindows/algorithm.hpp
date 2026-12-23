// What the plugins stand on: after src/airwin_consolidated_base.h (MIT, by the
// authors of airwin2rack), without the parts only a plugin host needs.
#pragma once
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdlib>

namespace airwindows {
using VstInt32 = int32_t;

struct Algorithm {
  Algorithm(double rate, uint32_t seed) : sampleRate(float(rate)), state(seed) {}
  virtual ~Algorithm() = default;
  virtual void setParameter(VstInt32 index, float value) = 0;
  virtual void processReplacing(float** inputs, float** outputs, VstInt32 sampleFrames) = 0;

 protected:
  float getSampleRate() const { return sampleRate; }

  int random() {
    state = state * 1664525u + 1013904223u;
    return int(state >> 1);
  }

  /// The exponent that frexpf gives.
  static int exponentOf(float x) {
    const int e = int(std::bit_cast<uint32_t>(x) >> 23 & 255);
    if (e > 0 && e < 255) return e - 126;
    int slow = 0;
    if (x != 0 && e == 0) std::frexp(x, &slow);
    return slow;
  }
  /// pow(2, n) for the n that a float can have.
  static double powerOfTwo(int n) { return std::bit_cast<double>(uint64_t(n + 1023) << 52); }

 private:
  float sampleRate;
  uint32_t state;
};
}  // namespace airwindows
