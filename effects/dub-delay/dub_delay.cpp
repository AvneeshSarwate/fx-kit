// MDA DubDelay without its plugin wrapper, after ../../upstream/mda-lv2/src/mdaDubDelay.cpp:
//
//   Copyright 2008-2011 David Robillard <http://drobilla.net>
//   Copyright 1999-2000 Paul Kellett (Maxim Digital Audio)
//   GPL-3.0-or-later
//
// Different from it:
// - the delay time and LFO move every 100 samples whatever the block size
//   (they restarted with each block, so small blocks ran the LFO fast);
// - 7.5 s of delay at any sample rate, not only at 48 kHz;
// - an output of 0 dB passes the dry signal at its own level (it was 6 dB up);
// - mix and output are smoothed.
#include <vector>
#include "fx_api.hpp"

namespace {
using namespace fx;

class DubDelay {
 public:
  explicit DubDelay(double sampleRate) : rate(float(sampleRate)), size(int(7.5 * sampleRate)), buffer(size + 2) {
    wet.setTime(sampleRate, 0.02);
    dry.setTime(sampleRate, 0.02);
  }

  void setParam(int id, double value) { values[id] = float(value); }

  void paramsChanged() {
    delay = values[P::time] * 0.001f * rate;
    depth = 0.049f * values[P::lfoDepth] * delay;
    step = 628.31853f * values[P::lfoRate] / rate;  // each 100 samples

    // One control moves the crossover and what is kept of each side of it.
    float tone = (values[P::tone] + 100.f) / 200.f;
    if (tone > 0.5f) {
      tone = 0.5f * tone - 0.25f;
      low = -2.f * tone;
      high = 1.f;
    } else {
      high = 2.f * tone;
      low = 1.f - high;
    }
    filter = std::exp(-6.2831853f * std::pow(10.f, 2.2f + 4.5f * tone) / rate);

    feedback = std::fabs(values[P::feedback]) * 0.01f;
    release = values[P::feedback] > 0.f ? 0.9997f : 0.8f;  // limit, or clip

    const float mix = values[P::mix], gain = std::pow(10.f, values[P::output] / 20.f);
    wet.set(0.5f * gain * (1.f - (1.f - mix) * (1.f - mix)));
    dry.set(gain * (1.f - mix * mix));
  }

  void process(const float* const* in, float* const* out, int n) {
    for (int i = 0; i < n; ++i) {
      if (countdown == 0) {
        const float next = at + 0.01f * (delay - at - depth - depth * std::sin(phase));
        slope = 0.01f * (next - at);
        phase += step;
        if (phase > 6.2831853f) phase -= 6.2831853f;
        countdown = 100;
      }
      --countdown;
      at += slope;

      if (--write < 0) write = size;
      int read = int(at);
      const float between = at - float(read);
      read += write;
      if (read > size) read -= size + 1;
      float echo = buffer[read];
      if (++read > size) read = 0;
      echo += between * (buffer[read] - echo);

      float x = in[0][i] + feedback * echo;  // the left input only, as in the original
      lowpassed = filter * (lowpassed - x) + x;
      x = low * lowpassed + high * x;
      envelope = std::fmax(envelope * release, std::fabs(x));
      if (envelope > 1.f) x /= envelope;
      buffer[write] = flush(x);

      const float w = float(wet.next()) * echo, d = float(dry.next());
      out[0][i] = d * in[0][i] + w;
      out[1][i] = d * in[1][i] + w;
    }
    lowpassed = flush(lowpassed);
    envelope = flush(envelope);
  }

  void reset() {
    std::fill(buffer.begin(), buffer.end(), 0.f);
    lowpassed = envelope = phase = slope = 0.f;
    countdown = 0;
    at = delay - depth;
    wet.jump(wet.target());
    dry.jump(dry.target());
  }

 private:
  float rate;
  int size;
  std::vector<float> buffer;
  float values[P::count] = {};
  float delay = 0, depth = 0, step = 0, filter = 0, low = 0, high = 1, feedback = 0, release = 0;
  Smooth wet, dry;
  int write = 0, countdown = 0;
  float at = 0, slope = 0, phase = 0, lowpassed = 0, envelope = 0;
};
}  // namespace

FX_EXPORT(DubDelay);
