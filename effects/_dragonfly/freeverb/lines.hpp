/*
 *  The delay lines of freeverb3 (delay, comb, allpass and their modulated and
 *  nested kinds) for the browser port of Dragonfly Reverb. The sums are those of
 *  ../../../upstream/dragonfly-reverb/common/freeverb/{delay,comb,allpass}_t.hpp, in the same order:
 *
 *  Copyright (C) 2006-2018 Teru Kamogashira
 *
 *  This program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation; either version 2 of the License, or
 *  (at your option) any later version.
 *
 *  Different: what is in a line outlives a change of its length. The line keeps
 *  its samples in a ring at least as long as the longest length ever set, so
 *  that after the longest has been set once nothing is allocated, and a new
 *  length is faded to from the old one instead of starting from silence.
 */
#pragma once
#include <cmath>
#include <cstdint>
#include <cstring>

#include "freeverb/fv3_defs.h"

namespace fv3 {

class Tape {
 public:
  static constexpr int kFade = 1024;  // samples

  Tape() = default;
  Tape(const Tape&) = delete;
  Tape& operator=(const Tape&) = delete;
  ~Tape() { delete[] buffer_; }

  /// `size` samples of delay, moving by `mod` either way.
  void setsize(long size, long mod = 0) {
    if (size <= 0) return;
    if (mod < 0) mod = 0;
    if (mod > size) mod = size;
    if (size == size_ && mod == mod_) return;
    reserve(size + mod + 4);
    if (size_ == 0) fade_ = 0;
    else if (fade_ != kFade) {  // else: a second change before any sound
      oldSize_ = size_;
      oldMod_ = mod_;
      oldZ_ = z_;
      fade_ = kFade;
    }
    size_ = size;
    mod_ = mod;
    ratio_ = float(oldSize_) / float(size_);
  }

  void mute() {
    if (buffer_) std::memset(buffer_, 0, sizeof(float) * (mask_ + 1));
    z_ = oldZ_ = last_ = 0;
    fade_ = 0;
  }

  long size() const { return size_; }
  long mod() const { return mod_; }

  /// The oldest sample, `size` ago.
  float read() const {
    const float x = at(size_);
    return fade_ ? mix(x, at(oldSize_)) : x;
  }
  /// `index` samples ago; the last one written is 1.
  float read(long index) const {
    const float x = at(index);
    return fade_ ? mix(x, at(std::lround(float(index) * ratio_))) : x;
  }
  /// `index` samples before where a moving line reads at rest, not before the last
  /// one written: how freeverb3's allpass3 counts for its first line.
  float readFromHead(long index) const {
    const float x = at(fromHead(index, size_, mod_));
    return fade_ ? mix(x, at(fromHead(std::lround(float(index) * ratio_), oldSize_, oldMod_))) : x;
  }
  /// The oldest sample, moved by `modulation` (-1 to 1), between samples by an allpass.
  float readAllpass(float modulation) {
    allpass(modulation, size_, mod_, z_);
    last_ = z_;
    if (fade_) {
      allpass(modulation, oldSize_, oldMod_, oldZ_);
      last_ = mix(z_, oldZ_);
    }
    return last_;
  }
  /// The same by a straight line.
  float readLinear(float modulation) const {
    const float x = linear(modulation, size_, mod_);
    return fade_ ? mix(x, linear(modulation, oldSize_, oldMod_)) : x;
  }
  float last() const { return last_; }

  void write(float x) {
    buffer_[at_++ & mask_] = x;
    if (fade_) --fade_;
  }

 private:
  float at(long ago) const { return buffer_[(at_ - uint32_t(ago)) & mask_]; }
  static long fromHead(long index, long size, long mod) {
    const long ago = index - 2 * mod;
    return ago > 0 ? ago : ago + size + mod;
  }
  float mix(float now, float before) const { return now + float(fade_) * (1.f / kFade) * (before - now); }

  void allpass(float modulation, long size, long mod, float& z) const {
    modulation = (modulation + 1.) * float(mod);
    const float whole = std::floor(modulation);
    const float part = 1. - (modulation - whole);
    // freeverb3 reads such a line one sample late when it moves by its whole length.
    const long ago = size - mod + long(whole) + (mod == size);
    z = at(ago + 1) + part * (at(ago) - z);
    UNDENORMAL(z);
  }
  float linear(float modulation, long size, long mod) const {
    modulation = (modulation + 1.) * float(mod);
    const float whole = std::floor(modulation);
    const float part = modulation - whole;
    const long ago = size - mod + long(whole);
    return at(ago + 1) * part + at(ago) * (1 - part);
  }

  void reserve(long samples) {
    if (buffer_ && samples <= long(mask_) + 1) return;
    uint32_t room = 16;
    while (long(room) < samples) room *= 2;
    float* bigger = new float[room]();
    if (buffer_) for (uint32_t i = 1; i <= mask_ + 1; ++i) bigger[(at_ - i) & (room - 1)] = buffer_[(at_ - i) & mask_];
    delete[] buffer_;
    buffer_ = bigger;
    mask_ = room - 1;
  }

  float* buffer_ = nullptr;
  uint32_t mask_ = 0, at_ = 0;
  long size_ = 0, mod_ = 0, oldSize_ = 0, oldMod_ = 0;
  int fade_ = 0;
  float ratio_ = 1, z_ = 0, oldZ_ = 0, last_ = 0;
};

class delay_f {
 public:
  void setsize(long size) { tape.setsize(size); }
  long getsize() const { return tape.size(); }
  void mute() { tape.mute(); }
  float _getlast() const { return tape.read(); }
  float _get_z(long index) const { return tape.read(index); }
  float process(float x) { return tape.size() ? _process(x) : x; }
  float operator()(float x) { return process(x); }
  float _process(float x) {
    const float out = tape.read();
    tape.write(x);
    return out;
  }

 private:
  Tape tape;
};

class delaym_f {
 public:
  void setsize(long size, long mod) { tape.setsize(size, mod); }
  long getsize() const { return tape.size() + tape.mod(); }
  void mute() { tape.mute(); }
  void setfeedback(float v) { feedback = v; }
  float _getlast() const { return tape.last(); }
  float _process(float x, float modulation) {
    const float out = tape.readAllpass(modulation);
    tape.write(feedback * x);
    return out;
  }

 private:
  Tape tape;
  float feedback = 1;
};

class comb_f {
 public:
  void setsize(long size) { tape.setsize(size); }
  long getsize() const { return tape.size(); }
  void mute() { tape.mute(); }
  float _process_ff(float x, float feedback) {
    float out = tape.read() * feedback + x;
    tape.write(x);
    UNDENORMAL(out);
    return out;
  }

 private:
  Tape tape;
};

class allpass_f {
 public:
  void setsize(long size) { tape.setsize(size); }
  void mute() { tape.mute(); }
  void setfeedback(float v) { feedback = v; }
  float _process(float x) {
    const float z = tape.read();
    x += feedback * z;
    float out = z - feedback * x;
    UNDENORMAL(out);
    tape.write(x);
    return out;
  }

 private:
  Tape tape;
  float feedback = 0;
};

class allpassm_f {
 public:
  void setsize(long size, long mod) { tape.setsize(size, mod); }
  long getsize() const { return tape.size() + tape.mod(); }
  void mute() { tape.mute(); }
  void setfeedback(float v) { feedback = v; }
  void setdecay(float v) { decay = v; }

  float _process(float x, float modulation, float fmod = 0) { return run(x, modulation, feedback + fmod, 1); }
  float _process_dc(float x, float modulation, float fmod = 0) { return run(x, modulation, feedback + fmod, decay); }
  float process_dc(float x, float modulation) { return _process_dc(x, modulation); }

 private:
  float run(float x, float modulation, float g, float loss) {
    const float z = tape.readAllpass(modulation);
    const float in = x + z * g;
    tape.write(in);
    return loss * z - in * g;
  }

  Tape tape;
  float feedback = 0, decay = 1;
};

class allpass2_f {
 public:
  void setsize(long size1, long size2) { one.setsize(size1); two.setsize(size2); }
  void mute() { one.mute(); two.mute(); }
  void setfeedback1(float v) { feedback1 = v; }
  void setfeedback2(float v) { feedback2 = v; }
  void setdecay1(float v) { decay1 = v; }
  void setdecay2(float v) { decay2 = v; }
  float _get_z1(long index) const { return one.read(index); }
  float _get_z2(long index) const { return two.read(index); }

  float _process(float x) {
    const float z2 = two.read(), z1 = one.read();
    x += feedback2 * z2;
    float out = decay2 * z2 - x * feedback2;
    UNDENORMAL(out);
    x += feedback1 * z1;
    float inner = decay1 * z1 - x * feedback1;
    UNDENORMAL(inner);
    two.write(inner);
    one.write(x);
    return out;
  }

 private:
  Tape one, two;
  float feedback1 = 0, feedback2 = 0, decay1 = 1, decay2 = 1;
};

class allpass3_f {
 public:
  void setsize(long size1, long mod1, long size2, long size3) { one.setsize(size1, mod1); two.setsize(size2); three.setsize(size3); }
  void mute() { one.mute(); two.mute(); three.mute(); }
  void setfeedback1(float v) { feedback1 = v; }
  void setfeedback2(float v) { feedback2 = v; }
  void setfeedback3(float v) { feedback3 = v; }
  void setdecay1(float v) { decay1 = v; }
  void setdecay2(float v) { decay2 = v; }
  void setdecay3(float v) { decay3 = v; }
  float _get_z1(long index) const { return one.readFromHead(index); }
  float _get_z2(long index) const { return two.read(index); }
  float _get_z3(long index) const { return three.read(index); }

  float _process(float x, float modulation) {
    const float z3 = three.read(), z2 = two.read(), z1 = one.readLinear(modulation);
    x += feedback3 * z3;
    float out = decay3 * z3 - feedback3 * x;
    UNDENORMAL(out);
    x += feedback2 * z2;
    float outer = decay2 * z2 - feedback2 * x;
    UNDENORMAL(outer);
    three.write(outer);
    x += feedback1 * z1;
    float inner = decay1 * z1 - feedback1 * x;
    UNDENORMAL(inner);
    two.write(inner);
    one.write(x);
    return out;
  }

 private:
  Tape one, two, three;
  float feedback1 = 0, feedback2 = 0, feedback3 = 0, decay1 = 1, decay2 = 1, decay3 = 1;
};

}  // namespace fv3
