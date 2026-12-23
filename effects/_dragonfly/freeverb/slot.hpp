// In place of ../../../upstream/dragonfly-reverb/common/freeverb/slot.hpp: the buffer of the noise
// generator in efilter_t.hpp, which is all that is used of it, without exceptions.
#pragma once
#include <algorithm>
#include <vector>
#include "freeverb/fv3_defs.h"
#include "freeverb/utils.hpp"

namespace fv3 {

template <class T>
class slot_t {
 public:
  void alloc(long size, long) { data.assign(size, T(0)); L = data.data(); }
  void mute() { std::fill(data.begin(), data.end(), T(0)); }
  long getsize() const { return long(data.size()); }
  T* L = nullptr;

 private:
  std::vector<T> data;
};
using slot_f = slot_t<float>;
using slot_ = slot_t<double>;
using slot_l = slot_t<long double>;

}  // namespace fv3
