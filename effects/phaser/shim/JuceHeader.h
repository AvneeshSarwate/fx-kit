// The little that upstream's filter headers use of JUCE, written for this port.
#pragma once
#include <algorithm>
#include <cmath>

#define JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(Class) \
  Class(const Class&) = delete;                             \
  Class& operator=(const Class&) = delete;

namespace dsp::FastMathApproximations {
/// A Pade approximant of the tangent, for -pi/2 to pi/2.
template <class T>
T tan(T x) {
  const T x2 = x * x;
  return x * (T(135135) - x2 * (T(17325) - x2 * (T(378) - x2))) / (T(135135) - x2 * (T(62370) - x2 * (T(3150) - T(28) * x2)));
}
}  // namespace dsp::FastMathApproximations
