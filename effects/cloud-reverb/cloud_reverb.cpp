// The Cloud Seed reverb, after ../../upstream/cloudseed-core/DSP and ../../upstream/cloudseed-core/Parameters.h:
//
//   Copyright (c) 2024 Ghost Note Engineering Ltd
//   MIT; the full text is in ../../upstream/cloudseed-core/LICENSE
//
// The structure, random series, gains and laws are the original's, worked in
// blocks with SIMD and with only the memory the ranges need. What differs is
// listed in README.md.
#include <algorithm>
#include <vector>
#include "fx_api.hpp"

namespace {
using namespace fx;

constexpr int kLines = 12, kEarlyStages = 12, kLateStages = 8, kTaps = 256;
constexpr int kStep = 8;            // modulation moves once in 8 samples
constexpr float kTiny = 1e-15f;
constexpr double kPi = 3.14159265358979323846;

typedef float v4 __attribute__((vector_size(16)));
typedef int32_t i4 __attribute__((vector_size(16)));
inline v4 load(const float* p) { v4 v; std::memcpy(&v, p, 16); return v; }
inline void store(float* p, v4 v) { std::memcpy(p, &v, 16); }
inline v4 flush4(v4 x) { return (v4)((i4)x & ((x > kTiny) | (x < -kTiny))); }

/// sin(2 pi p) for p from 0 to 1.
inline float sine(float p) {
  float x = p - 0.5f;
  if (x > 0.25f) x = 0.5f - x;
  if (x < -0.25f) x = -0.5f - x;
  x *= 6.2831853f;
  const float s = x * x;
  return -x * (1.f + s * (-1.f / 6 + s * (1.f / 120 + s * (-1.f / 5040 + s * (1.f / 362880)))));
}

inline float decibels(float db) { return std::pow(10.f, db * 0.05f); }

/// RandomBuffer: the series of `seed` mixed with that of ~seed.
void series(uint32_t seed, float cross, float* to, int count) {
  uint32_t a = seed, b = ~seed;
  for (int i = 0; i < count; ++i) {
    a = 22695477u * a + 1u;
    b = 22695477u * b + 1u;
    const float fa = float(a) / 4294967295.f, fb = float(b) / 4294967295.f;
    to[i] = fa * (1 - cross) + fb * cross;
  }
}

/// A value that moves in a straight line over each block, towards its target.
struct Ramp {
  float now = 0, step = 0, target = 0;
  void block(float k, int n) {
    if (now == target) { step = 0; return; }
    float to = now + (target - now) * k;
    if (std::fabs(target - to) < 1e-5f * (1.f + std::fabs(target))) to = target;
    step = (to - now) / n;
    end_ = to;
  }
  void done() { if (step != 0) now = end_; step = 0; }
  void jump() { now = end_ = target; step = 0; }
  float after(int n) const { return now + step * n; }
  bool off() const { return now == 0 && target == 0; }
 private:
  float end_ = 0;
};

struct Ring {
  float* data = nullptr;
  int size = 0, w = 0;
  void clear() { std::memset(data, 0, sizeof(float) * size); }

  /// Eight samples from `delay` ago on, all of them written already.
  void read8(int delay, float fraction, float* to) const {
    int a = w - delay;
    if (a < 0) a += size;
    int b = a - 1;
    if (b < 0) b += size;
    const float ga = 1 - fraction;
    if (a + 8 <= size && b + 8 <= size) {
      store(to, load(data + a) * ga + load(data + b) * fraction);
      store(to + 4, load(data + a + 4) * ga + load(data + b + 4) * fraction);
      return;
    }
    for (int i = 0; i < 8; ++i) {
      to[i] = data[a] * ga + data[b] * fraction;
      if (++a == size) a = 0;
      if (++b == size) b = 0;
    }
  }
  float read(int delay, float fraction) const {
    int a = w - delay;
    if (a < 0) a += size;
    const int b = a == 0 ? size - 1 : a - 1;
    return data[a] * (1 - fraction) + data[b] * fraction;
  }
  void write8(const float* from) {
    if (w + 8 <= size) {
      std::memcpy(data + w, from, 32);
      if ((w += 8) == size) w = 0;
      return;
    }
    for (int i = 0; i < 8; ++i) push(from[i]);
  }
  void push(float x) {
    data[w] = x;
    if (++w == size) w = 0;
  }
};

/// The sine that moves a delay.
struct Wobble {
  float phase = 0, value = 0;
  void next(float rate) {
    phase += rate * kStep;
    if (phase > 1) phase -= std::floor(phase);
    value = sine(phase);
  }
};

struct Place { int delay; float fraction; };

/// ModulatedAllpass
struct Allpass {
  Ring ring;
  Wobble wobble;
  int delay = 100, before = 100;  // a change crossfades over one block
  bool dirty = false;

  static Place place(int delay, float amount, float wave) {
    if (amount >= delay) amount = float(delay - 1);
    float total = delay + amount * wave;
    if (total < 1) total = 1;
    const int whole = int(total);
    return {whole, total - whole};
  }

  void run(float* x, int n, int clock, const Ramp& feedback, float amount, float rate, bool smooth) {
    dirty = true;
    float g = feedback.now;
    const bool fading = delay != before;
    for (int i = 0; i < n;) {
      const int at = (clock + i) & (kStep - 1), count = std::min(kStep - at, n - i);
      if (at == 0 && amount > 0) wobble.next(rate);
      Place p = place(delay, amount, wobble.value), q = fading ? place(before, amount, wobble.value) : p;
      if (!smooth) p.fraction = q.fraction = 0;
      if (count == 8 && p.delay >= 8 && q.delay >= 8) {
        float d[8], in[8];
        ring.read8(p.delay, p.fraction, d);
        if (fading) {
          float old[8];
          ring.read8(q.delay, q.fraction, old);
          for (int k = 0; k < 8; ++k) d[k] = old[k] + (d[k] - old[k]) * float(i + k) / n;
        }
        for (int k = 0; k < 8; k += 4) {
          const v4 out = load(d + k), sum = flush4(load(x + i + k) + out * g);
          store(in + k, sum);
          store(x + i + k, out - sum * g);
        }
        ring.write8(in);
      } else {
        for (int k = i; k < i + count; ++k) {
          float d = ring.read(p.delay, p.fraction);
          if (fading) {
            const float old = ring.read(q.delay, q.fraction);
            d = old + (d - old) * float(k) / n;
          }
          const float sum = flush(x[k] + d * g);
          ring.push(sum);
          x[k] = d - sum * g;
        }
      }
      g += feedback.step * count;
      i += count;
    }
    before = delay;
  }

  void clear() {
    if (dirty) ring.clear();
    dirty = false;
  }
};

/// ModulatedDelay
struct Delay {
  Ring ring;
  Wobble wobble;
  int delay = 0, before = 0;

  static Place place(int delay, float amount, float wave) {
    const float total = std::max(0.f, delay + amount * wave);
    const int whole = int(total);
    return {whole, total - whole};
  }

  void run(float* x, int n, int clock, float amount, float rate) {
    const bool fading = delay != before;
    for (int i = 0; i < n;) {
      const int at = (clock + i) & (kStep - 1), count = std::min(kStep - at, n - i);
      if (at == 0 && amount > 0) wobble.next(rate);
      const Place p = place(delay, amount, wobble.value), q = place(before, amount, wobble.value);
      if (count == 8 && !fading) {
        Ring from = ring;
        ring.write8(x + i);
        from.read8(p.delay, p.fraction, x + i);
      } else {
        for (int k = i; k < i + count; ++k) {
          const int w = ring.w;
          ring.push(x[k]);
          Ring from = ring;
          from.w = w;
          const float now = from.read(p.delay, p.fraction);
          x[k] = fading ? now * k / n + from.read(q.delay, q.fraction) * (n - k) / n : now;
        }
      }
      i += count;
    }
    before = delay;
  }
};

/// AllpassDiffuser. Off is no stages.
template <int N>
struct Diffuser {
  Allpass stages[N];
  double lengths[N] = {};
  float amounts[N] = {}, rates[N] = {};
  int on = 0, wanted = 0;

  void seed(uint32_t seed, float cross) {
    float r[36];
    series(seed, cross, r, 36);
    for (int i = 0; i < N; ++i) {
      lengths[i] = std::pow(10.0, double(r[i])) * 0.1;  // 0.1 to 1
      amounts[i] = 0.85f + 0.3f * r[12 + i];
      rates[i] = 0.85f + 0.3f * r[24 + i];
    }
  }
  void setDelay(int samples) {
    for (int i = 0; i < N; ++i) stages[i].delay = int(samples * lengths[i]);
  }

  void run(float* x, int n, int clock, const Ramp& feedback, float amount, float rate, bool smooth) {
    // A change of stages crossfades over one block; new ones must be empty.
    int next = std::min(wanted, on);
    while (next < wanted && !(next >= on && stages[next].dirty)) ++next;
    const int low = std::min(on, next), high = std::max(on, next);
    float kept[kBlock];
    for (int i = 0; i < high; ++i) {
      if (i == low) std::memcpy(kept, x, sizeof(float) * n);
      stages[i].run(x, n, clock, feedback, amount * amounts[i], rate * rates[i], smooth);
    }
    if (low != high) {
      for (int i = 0; i < n; ++i) {
        const float t = float(i) / n, toHigh = next == high ? t : 1 - t;
        x[i] = kept[i] + (x[i] - kept[i]) * toHigh;
      }
    }
    on = next;
  }

  /// Empties what is not in use, until `budget` samples are spent.
  void tidy(int& budget, int from) {
    for (int i = from; i < N && budget > 0; ++i) {
      if (!stages[i].dirty) continue;
      stages[i].clear();
      budget -= stages[i].ring.size;
    }
  }
  bool clean() const {
    for (const Allpass& a : stages) if (a.dirty) return false;
    return true;
  }
  /// Once the memory has been zeroed.
  void reset() {
    for (Allpass& a : stages) { a.dirty = false; a.before = a.delay; }
    on = wanted;
  }
};

/// Biquad's shelves, by coefficient; the lines share them.
struct Shelf {
  float b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
  void set(bool high, float hz, float db, float rate) {
    const double k = std::tan(kPi * std::min(hz, 0.49f * rate) / rate), v = std::pow(10.0, std::fabs(db) / 20.0);
    const double flat0 = 1 + std::sqrt(2.0) * k + k * k, flat1 = 2 * (k * k - 1), flat2 = 1 - std::sqrt(2.0) * k + k * k;
    double s0, s1, s2;
    if (high) {
      s0 = v + std::sqrt(2 * v) * k + k * k; s1 = 2 * (k * k - v); s2 = v - std::sqrt(2 * v) * k + k * k;
    } else {
      s0 = 1 + std::sqrt(2 * v) * k + v * k * k; s1 = 2 * (v * k * k - 1); s2 = 1 - std::sqrt(2 * v) * k + v * k * k;
    }
    // The gains are 0 dB or less.
    b0 = float(flat0 / s0); b1 = float(flat1 / s0); b2 = float(flat2 / s0);
    a1 = float(s1 / s0); a2 = float(s2 / s0);
  }
};

struct ShelfState {
  float x1 = 0, x2 = 0, y1 = 0, y2 = 0;
  void run(const Shelf& c, float* x, int n) {
    for (int i = 0; i < n; ++i) {
      const float y = c.b0 * x[i] + c.b1 * x1 + c.b2 * x2 - c.a1 * y1 - c.a2 * y2;
      x2 = x1; x1 = x[i];
      y2 = y1; y1 = y;
      x[i] = y;
    }
    y1 = flush(y1);
    y2 = flush(y2);
  }
};

/// Lp1's coefficient: what is kept of the last output.
float onePole(float hz, float rate) {
  const double c = 2.0 - std::cos(2 * kPi * std::min(hz, 0.499f * rate) / rate);
  return float(c - std::sqrt(c * c - 1));
}

/// DelayLine
struct Line {
  Delay delay;
  Diffuser<kLateStages> diffuser;
  ShelfState low, high;
  float damped = 0;
  Ring loop;  // the original's feedback waits one host block; this is that block
  Ramp feedback, gain;
  float amount = 0, rate = 0;
  bool dirty = false;
};

/// MultitapDelay, its taps worked out in advance.
struct Multitap {
  struct Set { int count = 0; int offset[kTaps] = {}; float gain[kTaps] = {}; };
  Ring ring;
  Set sets[2];
  int now = 0;
  bool changed = false, dirty = false;
  float level[kTaps] = {}, position[kTaps] = {};

  void seed(uint32_t seed, float cross) {
    float r[kTaps * 3];
    series(seed, cross, r, kTaps * 3);
    for (int i = 0, s = 0; i < kTaps; ++i) {
      const float sign = r[s++] < 0.5f ? 1.f : -1.f;
      level[i] = decibels(-20 + r[s++] * 20) * sign;
      position[i] = i + r[s++];
    }
  }

  void set(int count, float length, float decay) {
    // One change a block at most: the last one is still unheard, or faded in.
    Set& s = sets[1 - now];
    s.count = count;
    const float spacing = length / float(count), total = 3.f / std::sqrt(1.f + count) * (1 + decay * 2);
    for (int i = 0; i < count; ++i) {
      const float offset = position[i] * spacing;
      s.offset[i] = int(offset);
      s.gain[i] = level[i] * (std::exp(-offset / length * 3.3f) * decay + (1 - decay)) * total;
    }
    changed = true;
  }

  void sum(const Set& s, int start, int n, float* to) const {
    v4 acc[kBlock / 4 + 1] = {};
    for (int t = 0; t < s.count; ++t) {
      int r = start - s.offset[t];
      if (r < 0) r += ring.size;
      const float g = s.gain[t];
      if (r + n + 3 <= ring.size) {
        for (int i = 0, k = 0; i < n; i += 4, ++k) acc[k] += load(ring.data + r + i) * g;
      } else {
        float* a = reinterpret_cast<float*>(acc);
        for (int i = 0; i < n; ++i) {
          a[i] += ring.data[r] * g;
          if (++r == ring.size) r = 0;
        }
      }
    }
    std::memcpy(to, acc, sizeof(float) * n);
  }

  void run(const float* in, float* out, int n) {
    dirty = true;
    const int start = ring.w;
    for (int i = 0; i < n; ++i) ring.push(in[i]);
    sum(sets[now], start, n, out);
    if (!changed) return;
    changed = false;
    now = 1 - now;
    float next[kBlock];
    sum(sets[now], start, n, next);
    for (int i = 0; i < n; ++i) out[i] += (next[i] - out[i]) * float(i) / n;
  }

  void clear() {
    if (dirty) ring.clear();
    dirty = false;
  }
};

/// ReverbChannel
struct Channel {
  Delay preDelay;
  Multitap taps;
  Diffuser<kEarlyStages> early;
  Line lines[kLines];
  float lineSeeds[kLines * 3] = {};
  float lowState = 0, highState = 0;
};

class CloudReverb {
 public:
  explicit CloudReverb(double sampleRate) : rate(float(sampleRate)) {
    const int stage = int(0.1 * sampleRate + 0.0025 * 1.15 * sampleRate) + 16;
    const int line = int(1.5025 * sampleRate) + 24, pre = int(0.5 * sampleRate) + 24, tap = int(sampleRate) + 2 * kBlock;
    const int loop = int(std::lround(512 * sampleRate / 48000));
    pool.assign(2 * size_t(pre + tap + kEarlyStages * stage + kLines * (line + loop + kLateStages * stage)), 0.f);
    float* next = pool.data();
    auto give = [&](Ring& r, int size) { r.data = next; r.size = size; next += size; };
    for (Channel& c : channels) {
      give(c.preDelay.ring, pre);
      give(c.taps.ring, tap);
      for (Allpass& a : c.early.stages) give(a.ring, stage);
      for (Line& l : c.lines) {
        give(l.delay.ring, line);
        give(l.loop, loop);
        for (Allpass& a : l.diffuser.stages) give(a.ring, stage);
      }
    }
    for (int i = 0; i < P::count; ++i) values[i] = float(P::defaults[i]);
    blockPull = 1 - std::exp(-kBlock / (0.02f * rate));
    seed(1);
    paramsChanged();
    reset();
  }

  void seed(uint32_t s) {
    auto phase = [&] { s = 1664525u * s + 1013904223u; return 0.01f + 0.98f * float(s >> 8) / 16777216.f; };
    for (Channel& c : channels) {
      for (Allpass& a : c.early.stages) a.wobble.phase = phase();
      for (Line& l : c.lines) {
        l.delay.wobble.phase = phase();
        for (Allpass& a : l.diffuser.stages) a.wobble.phase = phase();
      }
    }
  }

  void setParam(int id, double v) {
    if (values[id] == float(v)) return;
    values[id] = float(v);
    if (id == P::seedTap || id == P::seedEarly || id == P::seedLines || id == P::seedLate || id == P::width) seedsMoved = true;
    if (id == P::tapCount || id == P::tapLength || id == P::tapDecay) tapsMoved = true;
  }

  void paramsChanged() {
    const float* v = values;
    auto level = [](float db) { return db <= -30 ? 0.f : decibels(db); };
    dry.target = level(v[P::dry]);
    earlyOut.target = level(v[P::early]);
    lateOut.target = level(v[P::late]);
    cross.target = 0.5f * v[P::inputMix];
    lowCut.target = v[P::lowCutOn] > 0.5f ? 1.f : 0.f;
    lowCutKeep.target = onePole(v[P::lowCut], rate);
    highCutKeep.target = v[P::highCutOn] > 0.5f ? onePole(v[P::highCut], rate) : 0.f;
    tapMix.target = v[P::tapOn] > 0.5f ? 1.f : 0.f;
    post.target = v[P::lateMode];
    earlyFeedback.target = v[P::earlyFeedback];
    lateFeedback.target = v[P::lateFeedback];
    earlyAmount.target = samples(v[P::earlyModDepth]);
    lateAmount.target = samples(v[P::lateModDepth]);
    lineAmount.target = samples(v[P::lineModDepth]);
    lowGain.target = v[P::lowShelfOn] > 0.5f ? v[P::lowGain] : 0.f;
    highGain.target = v[P::highShelfOn] > 0.5f ? v[P::highGain] : 0.f;
    lowFrequency.target = std::log(v[P::lowFreq]);
    highFrequency.target = std::log(v[P::highFreq]);
    dampKeep.target = v[P::dampOn] > 0.5f ? onePole(v[P::damp], rate) : 0.f;
    const int count = int(v[P::lines] + 0.5f);
    perLine.target = 1.f / std::sqrt(float(count));

    const float lineSize = samples(v[P::size]), decay = samples(v[P::decay] * 1000);
    const float amount = samples(v[P::lineModDepth]), lineRate = v[P::lineModRate] / rate;
    for (int side = 0; side < 2; ++side) {
      Channel& c = channels[side];
      if (seedsMoved) {
        const float mixed = side == 1 ? 0.5f * (1 - v[P::width]) : 1 - 0.5f * (1 - v[P::width]);
        c.taps.seed(uint32_t(v[P::seedTap]), mixed);
        c.early.seed(uint32_t(v[P::seedEarly]), mixed);
        series(uint32_t(v[P::seedLines]), mixed, c.lineSeeds, kLines * 3);
        for (int i = 0; i < kLines; ++i) c.lines[i].diffuser.seed(uint32_t(v[P::seedLate]) * (i + 1), mixed);
      }
      if (seedsMoved || tapsMoved) c.taps.set(int(v[P::tapCount] + 0.5f), std::max(10.f, std::floor(samples(v[P::tapLength]))), v[P::tapDecay]);
      c.preDelay.delay = int(samples(v[P::preDelay]));
      c.early.wanted = v[P::earlyOn] > 0.5f ? int(v[P::earlyStages] + 0.5f) : 0;
      c.early.setDelay(int(samples(v[P::earlyDelay])));
      for (int i = 0; i < kLines; ++i) {
        Line& l = c.lines[i];
        l.amount = 0.7f + 0.3f * c.lineSeeds[i];
        l.rate = lineRate * (0.7f + 0.3f * c.lineSeeds[kLines + i]);
        const double length = std::max((0.5 + c.lineSeeds[2 * kLines + i]) * int(lineSize), double(amount * l.amount) + 2);
        l.delay.delay = int(length);
        l.feedback.target = decibels(float(length / decay * -60));
        l.gain.target = i < count ? 1.f : 0.f;
        l.diffuser.wanted = v[P::lateDiffOn] > 0.5f ? int(v[P::lateStages] + 0.5f) : 0;
        l.diffuser.setDelay(int(samples(v[P::lateDelay])));
      }
    }
    seedsMoved = tapsMoved = false;
  }

  void process(const float* const* in, float* const* out, int n) {
    const float k = n == kBlock ? blockPull : 1 - std::exp(-n / (0.02f * rate));
    for (Ramp* r : ramps) r->block(k, n);
    if (lowGain.step != 0 || lowFrequency.step != 0 || highGain.step != 0 || highFrequency.step != 0) setShelves(n);

    float x[2][kBlock];
    float mix = cross.now;
    for (int i = 0; i < n; ++i, mix += cross.step) {
      x[0][i] = in[0][i] * (1 - mix) + in[1][i] * mix;
      x[1][i] = in[1][i] * (1 - mix) + in[0][i] * mix;
    }
    for (int side = 0; side < 2; ++side) {
      Channel& c = channels[side];
      float g = dry.now;
      for (int i = 0; i < n; ++i, g += dry.step) out[side][i] = g * x[side][i];
      channel(c, x[side], out[side], n, k);
    }

    for (Ramp* r : ramps) r->done();
    clock = (clock + n) & (kStep - 1);
    tidy();
  }

  void reset() {
    for (Ramp* r : ramps) r->jump();
    std::fill(pool.begin(), pool.end(), 0.f);
    for (Channel& c : channels) {
      c.preDelay.before = c.preDelay.delay;
      if (c.taps.changed) c.taps.now = 1 - c.taps.now;
      c.taps.changed = c.taps.dirty = false;
      c.lowState = c.highState = 0;
      c.early.reset();
      for (Line& l : c.lines) {
        l.delay.before = l.delay.delay;
        l.feedback.jump();
        l.gain.jump();
        l.low = l.high = {};
        l.damped = 0;
        l.dirty = false;
        l.diffuser.reset();
      }
    }
    setShelves(0);
    clock = 0;
  }

 private:
  float samples(float ms) const { return ms / 1000.f * rate; }

  void setShelves(int n) {
    lowShelf.set(false, std::exp(lowFrequency.after(n)), lowGain.after(n), rate);
    highShelf.set(true, std::exp(highFrequency.after(n)), highGain.after(n), rate);
  }

  void channel(Channel& c, float* x, float* out, int n, float k) {
    if (!lowCut.off()) {
      const float a = lowCutKeep.now;
      float g = lowCut.now;
      for (int i = 0; i < n; ++i, g += lowCut.step) {
        c.lowState = (1 - a) * x[i] + a * c.lowState;
        x[i] -= g * c.lowState;
      }
      c.lowState = flush(c.lowState);
    } else {
      c.lowState = 0;
    }
    if (highCutKeep.now != 0 || highCutKeep.target != 0) {
      float a = highCutKeep.now;
      for (int i = 0; i < n; ++i, a += highCutKeep.step) x[i] = c.highState = (1 - a) * x[i] + a * c.highState;
      c.highState = flush(c.highState);
    } else {
      c.highState = 0;
    }
    for (int i = 0; i < n; ++i) if (x[i] * x[i] < 0.000000001f) x[i] = 0;

    c.preDelay.run(x, n, clock, 0, 0);
    if (!tapMix.off()) {
      float tapped[kBlock];
      c.taps.run(x, tapped, n);
      float g = tapMix.now;
      for (int i = 0; i < n; ++i, g += tapMix.step) x[i] += (tapped[i] - x[i]) * g;
    } else if (c.taps.changed) {
      c.taps.now = 1 - c.taps.now;
      c.taps.changed = false;
    }
    c.early.run(x, n, clock, earlyFeedback, earlyAmount.now, values[P::earlyModRate] / rate, true);

    float sum[kBlock] = {};
    for (Line& l : c.lines) line(l, x, sum, n, k);

    float ge = earlyOut.now, gl = lateOut.now, gp = perLine.now;
    for (int i = 0; i < n; ++i) {
      out[i] += ge * x[i] + gl * gp * sum[i];
      ge += earlyOut.step;
      gl += lateOut.step;
      gp += perLine.step;
    }
  }

  void line(Line& l, const float* in, float* sum, int n, float k) {
    if (l.gain.now == 0 && (l.gain.target == 0 || l.dirty)) return;
    l.gain.block(k, n);
    l.feedback.block(k, n);

    float x[kBlock];
    float g = l.feedback.now;
    Ring& loop = l.loop;
    for (int i = 0, r = loop.w; i < n; ++i, g += l.feedback.step) {
      x[i] = flush(in[i] + g * loop.data[r]);
      if (++r == loop.size) r = 0;
    }
    l.delay.run(x, n, clock, lineAmount.now * l.amount, l.rate);
    if (post.now < 1 || post.step != 0) mixIn(l, x, sum, n, 1 - post.now, -post.step);
    l.diffuser.run(x, n, clock, lateFeedback, lateAmount.now, values[P::lateModRate] / rate, values[P::interpolate] > 0.5f);
    if (!lowGain.off()) l.low.run(lowShelf, x, n); else l.low = {};
    if (!highGain.off()) l.high.run(highShelf, x, n); else l.high = {};
    if (!dampKeep.off()) {
      float a = dampKeep.now;
      for (int i = 0; i < n; ++i, a += dampKeep.step) x[i] = l.damped = (1 - a) * x[i] + a * l.damped;
      l.damped = flush(l.damped);
    } else {
      l.damped = 0;
    }
    for (int i = 0; i < n; ++i) loop.push(x[i]);
    if (post.now > 0 || post.step != 0) mixIn(l, x, sum, n, post.now, post.step);

    l.feedback.done();
    l.gain.done();
    if (l.gain.now == 0) l.dirty = true;
  }

  static void mixIn(const Line& l, const float* x, float* sum, int n, float g, float step) {
    float line = l.gain.now;
    for (int i = 0; i < n; ++i) {
      sum[i] += x[i] * g * line;
      g += step;
      line += l.gain.step;
    }
  }

  /// Empties what has been switched off, a little in every block: all of it at
  /// once would take longer than a block lasts.
  void tidy() {
    int budget = 60000;
    for (Channel& c : channels) {
      if (tapMix.off() && c.taps.dirty) {
        c.taps.clear();
        budget -= c.taps.ring.size;
      }
      c.early.tidy(budget, c.early.on);
      for (Line& l : c.lines) {
        if (budget <= 0) return;
        if (!l.dirty) {
          l.diffuser.tidy(budget, l.diffuser.on);
          continue;
        }
        l.diffuser.tidy(budget, 0);
        if (budget <= 0 || !l.diffuser.clean()) return;
        l.delay.ring.clear();
        l.loop.clear();
        budget -= l.delay.ring.size;
        l.low = l.high = {};
        l.damped = 0;
        l.dirty = false;
      }
    }
  }

  float rate, blockPull = 0;
  std::vector<float> pool;
  Channel channels[2];
  float values[P::count] = {};
  bool seedsMoved = true, tapsMoved = true;
  int clock = 0;
  Shelf lowShelf, highShelf;
  Ramp dry, earlyOut, lateOut, cross, lowCut, lowCutKeep, highCutKeep, tapMix, post, earlyFeedback, lateFeedback, earlyAmount, lateAmount, lineAmount,
      lowGain, highGain, lowFrequency, highFrequency, dampKeep, perLine;
  Ramp* ramps[20] = {&dry, &earlyOut, &lateOut, &cross, &lowCut, &lowCutKeep, &highCutKeep, &tapMix, &post, &earlyFeedback, &lateFeedback, &earlyAmount,
      &lateAmount, &lineAmount, &lowGain, &highGain, &lowFrequency, &highFrequency, &dampKeep, &perLine};
};
}  // namespace

FX_EXPORT(CloudReverb);
