// The few things of JUCE that Squeezer's side chain and filters use, so that
// they compile as they are. Written for this port; GPL-3.0-or-later.
#pragma once
#include <cmath>
#include <vector>

#define jassert(condition)
#define DBG(text)
#define JUCE_LEAK_DETECTOR(Class)

template <class... T> inline void ignoreUnused(T&&...) {}

template <class T>
struct Array {
  void add(T value) { items.push_back(value); }
  void set(int i, T value) {
    if (i < int(items.size())) items[i] = value;
    else items.push_back(value);
  }
  T operator[](int i) const { return items[i]; }
  T& getReference(int i) { return items[i]; }
  std::vector<T> items;
};

template <class T>
struct AudioBuffer {
  AudioBuffer(int channels, int samples) : samples(samples), items(channels, std::vector<T>(samples)) {}
  int getNumChannels() const { return int(items.size()); }
  int getNumSamples() const { return samples; }
  T getSample(int channel, int i) const { return items[channel][i]; }
  void setSample(int channel, int i, T value) { items[channel][i] = value; }
  int samples;
  std::vector<std::vector<T>> items;
};
