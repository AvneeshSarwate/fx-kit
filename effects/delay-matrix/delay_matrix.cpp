// Delay Matrix: ChowMatrix's tree of delay lines, without JUCE.
//
// After ChowMatrix, Copyright (c) 2020, jatinchowdhury18 (BSD 3-Clause, see
// ../../upstream/chow-matrix/LICENSE): DelayNode, DelayProc, Diffusion, Distortion, Reverser,
// PitchShiftWrapper, VariableDelay, InsanityControl, TempoSyncUtils. After
// chowdsp_utils (GPL-3.0): PitchShifter, the delay lines' interpolation, the
// bucket-brigade lines, SineWave. After JUCE (GPL-3.0): SmoothedValue, Panner,
// first-order filters. The dilogarithm
// is Alexander Voigt's (Polylogarithm, LGPL-3.0).
#include <algorithm>
#include <vector>
#include "fx_api.hpp"

namespace {

constexpr int kNodes = 32;
constexpr int kControl = 128;
constexpr float kPi = 3.14159265358979f;
constexpr float kMaxDelayMs = 1500.0f, kMaxFeedback = 0.99f;

enum { DLY, PAN, FDBK, GAIN, LPF, HPF, PITCH, DIFF, DIST, REV, MOD_FREQ, MOD_DELAY, MOD_PAN, kParams };
enum { kMuted = 1, kLfoSync = 2, kHoldDelay = 4, kHoldPan = 8 };
enum { NoInterp, LinearInterp, ThirdInterp, FifthInterp, Sinc16, Sinc32, BBDShort, BBDLong, BBDAlien };

// What encodeData in def.js writes: a count, then these.
struct Wanted {
  uint32_t id;
  int32_t parent;  // 0: left input, 1: right input, 2 + i: node i, which is earlier in the list
  uint32_t flags;
  float p[kParams];
};
static_assert(sizeof(Wanted) == 64);

inline float limit(float lo, float hi, float x) { return std::min(hi, std::max(lo, x)); }
inline float fromDb(float db) { return std::pow(10.0f, 0.05f * db); }

// Where a value is on its original knob, 0 to 1 (JUCE's skewed ranges).
inline float delayTo01(float ms) { return std::pow(limit(0, 1, ms / kMaxDelayMs), 0.34400f); }
inline float delayFrom01(float u) { return kMaxDelayMs * std::pow(limit(0, 1, u), 1.0f / 0.34400f); }
inline float modFreqTo01(float hz) { return std::pow(limit(0, 1, hz / 5.0f), 0.75647f); }

constexpr double kRhythms[19] = {0.125, 0.125 * 1.5, 0.5 / 3.0, 0.25, 0.25 * 1.5, 1.0 / 3.0, 0.5, 0.5 * 1.5, 2.0 / 3.0, 1.0,
                                 1.5, 4.0 / 3.0, 2.0, 3.0, 8.0 / 3.0, 4.0, 6.0, 16.0 / 3.0, 8.0};
inline double rhythmSeconds(float u, double bpm) { return 60.0 / bpm * kRhythms[(int)(18 * std::pow(u, 1.5f))]; }

/// juce::SmoothedValue, linear.
struct Ramp {
  float now = 0, target = 0, step = 0;
  int left = 0, steps = 1;
  void time(double sr, double seconds) { steps = std::max(1, (int)(sr * seconds)); }
  void jump(float v) { now = target = v; left = 0; }
  void to(float v) {
    if (v == target) return;
    target = v;
    left = steps;
    step = (target - now) / (float)left;
  }
  bool moving() const { return left > 0; }
  float next() {
    if (left <= 0) return target;
    if (--left > 0) now += step; else now = target;
    return now;
  }
};
/// juce::SmoothedValue, multiplicative.
struct GeoRamp {
  float now = 1, target = 1, step = 1;
  int left = 0, steps = 1;
  void time(double sr, double seconds) { steps = std::max(1, (int)(sr * seconds)); }
  void jump(float v) { now = target = v; left = 0; }
  void to(float v) {
    if (v == target) return;
    target = v;
    left = steps;
    step = std::exp((std::log(target) - std::log(now)) / (float)left);
  }
  float next() {
    if (left <= 0) return target;
    if (--left > 0) now *= step; else now = target;
    return now;
  }
};

/// chowdsp::SineWave, the "magic circle".
struct Sine {
  float x1 = -1, x2 = 0, eps = 0, freq = 0;
  void set(float hz, float sr) { if (hz != freq) { freq = hz; eps = 2 * std::sin(kPi * hz / sr); } }
  void reset() { x1 = -1; x2 = 0; }
  float next() {
    const float y = x2;
    x1 += eps * x2;
    x2 -= eps * x1;
    return y;
  }
};

struct OnePole {
  float b0 = 1, b1 = 0, a1 = 0, z = 0;
  // Coefficients on their way to new ones, over a control block.
  float to[3] = {1, 0, 0}, step[3] = {};
  int left = 0;
  void set(float b0New, float b1New, float a1New, bool now) {
    to[0] = b0New; to[1] = b1New; to[2] = a1New;
    left = now ? 0 : kControl;
    if (now) { b0 = to[0]; b1 = to[1]; a1 = to[2]; return; }
    step[0] = (to[0] - b0) / kControl;
    step[1] = (to[1] - b1) / kControl;
    step[2] = (to[2] - a1) / kControl;
  }
  void run(float* x, int n) {
    int i = 0;
    for (; i < n && left > 0; ++i) {
      if (--left > 0) { b0 += step[0]; b1 += step[1]; a1 += step[2]; }
      else { b0 = to[0]; b1 = to[1]; a1 = to[2]; }
      x[i] = next(x[i]);
    }
    for (; i < n; ++i) x[i] = next(x[i]);
  }
  float next(float x) {
    const float y = z + x * b0;
    z = x * b1 - y * a1;
    return y;
  }
};

/// tanh with second-order antiderivative anti-aliasing. The original reads
/// three tables (22 MB); these are the functions themselves.
struct Adaa {
  double x1 = 0, x2 = 0, ad2x1 = 0, d2 = 0;
  static double ad1(double x) {
    const double u = std::fabs(x);
    return u - 0.6931471805599453 + std::log1p(std::exp(-2 * u));
  }
  /// 0.5 (Li2(-exp(-2x)) + x^2 - 2 x ln 2) + pi^2 / 24, which is odd.
  static double ad2(double x) {
    const double u = std::fabs(x), e = std::exp(-2 * u), l = std::log1p(e), y = e / (1 + e), z = y - 0.25;
    constexpr double P[] = {1.0706105563309304277e+0, -4.5353562730201404017e+0, 7.4819657596286408905e+0, -6.0516124315132409155e+0,
                            2.4733515209909815443e+0, -4.6937565143754629578e-1, 3.1608910440687221695e-2, -2.4630612614645039828e-4};
    constexpr double Q[] = {1.0000000000000000000e+0, -4.5355682121856044935e+0, 8.1790029773247428573e+0, -7.4634190853767468810e+0,
                            3.6245392503925290187e+0, -8.9936784740041174897e-1, 9.8554565816757007266e-2, -3.2116618742475189569e-3};
    double p = 0, q = 0;
    for (int i = 7; i >= 0; --i) { p = p * z + P[i]; q = q * z + Q[i]; }
    const double li2 = -0.5 * l * l - y * p / q;
    const double v = 0.5 * (li2 + u * u - 2 * 0.6931471805599453 * u) + 0.4112335167120566;
    return x < 0 ? -v : v;
  }
  void reset() { x1 = x2 = ad2x1 = d2 = 0; }
  double next(double x) {
    constexpr double tol = 1.0e-4;
    const double ad2x = ad2(x);
    const double d1 = std::fabs(x - x1) < tol ? ad1(0.5 * (x + x1)) : (ad2x - ad2x1) / (x - x1);
    ad2x1 = ad2x;
    double y;
    if (std::fabs(x - x2) < tol) {
      const double bar = 0.5 * (x + x2), delta = bar - x;
      y = std::fabs(delta) < tol ? std::tanh(0.5 * (bar + x)) : (2.0 / delta) * (ad1(bar) + (ad2x - ad2(bar)) / delta);
    } else {
      y = (2.0 / (x - x2)) * (d1 - d2);
    }
    d2 = d1;
    x2 = x1;
    x1 = x;
    return y;
  }
};

/// chowdsp::PitchShifter: two crossfaded readers on a ring of 4096.
struct Shifter {
  static constexpr int kSize = 4096, kOverlap = 256;
  std::vector<float> ring = std::vector<float>(2 * kSize);
  int write = 0;
  float read = 0, cross = 0, shift = 1;
  void reset() {
    write = 0;
    read = cross = 0;
    std::fill(ring.begin(), ring.end(), 0.0f);
  }
  float at(float where) const {
    int i = (int)where;
    float f = where - (float)i;
    if (i >= 1) { f += 1; i -= 1; }
    const float* v = &ring[i];
    const float d1 = f - 1, d2 = f - 2, d3 = f - 3;
    return v[0] * (-d1 * d2 * d3 / 6) + f * (v[1] * (d2 * d3 * 0.5f) + v[2] * (-d1 * d3 * 0.5f) + v[3] * (d1 * d2 / 6));
  }
  float next(float x) {
    ring[write] = ring[write + kSize] = x;
    const float read2 = read >= kSize / 2 ? read - kSize / 2 : read + kSize / 2;
    const float a = at(read), b = at(read2);
    if (kOverlap >= write - (int)read && write - read >= 0) cross = (write - read) / kOverlap;
    else if (write - (int)read == 0) cross = 0;
    if (kOverlap >= write - (int)read2 && write - read2 >= 0) cross = 1 - (write - read2) / kOverlap;
    else if (write - (int)read2 == 0) cross = 1;
    write = write + 1 >= kSize ? 0 : write + 1;
    read = (int)(read + shift) >= kSize ? 0 : read + shift;
    return a * cross + b * (1 - cross);
  }
};

// ---- the bucket-brigade delay line, after Holters and Parker, DAFx 2018
typedef float f4 __attribute__((vector_size(16)));
inline f4 all(float x) { return f4{x, x, x, x}; }
inline float sum(f4 x) { return x[0] + x[1] + x[2] + x[3]; }
struct C4 {
  f4 re{}, im{};
  C4 operator*(const C4& o) const { return {re * o.re - im * o.im, re * o.im + im * o.re}; }
  C4 operator*(float s) const { return {re * all(s), im * all(s)}; }
  void operator+=(const C4& o) { re += o.re; im += o.im; }
};
struct Bank {
  C4 x, g{all(1), all(0)}, gain, pole, turn;
  f4 size{}, angle{};
  void poles(const f4& re, const f4& im, float k) {
    for (int i = 0; i < 4; ++i) {
      size[i] = std::exp(re[i] * k);
      pole.re[i] = size[i] * std::cos(im[i] * k);
      pole.im[i] = size[i] * std::sin(im[i] * k);
      angle[i] = std::atan2(pole.im[i], pole.re[i]);
    }
  }
  void time(float t) {
    C4 p;
    for (int i = 0; i < 4; ++i) {
      const float r = std::pow(size[i], t);
      p.re[i] = r * std::cos(t * angle[i]);
      p.im[i] = r * std::sin(t * angle[i]);
    }
    g = gain * p;
  }
  /// The angles are a few thousandths of a radian at most.
  void delta(float d) {
    const f4 a = angle * all(d), aa = a * a;
    turn = {all(1) - aa * all(0.5f) + aa * aa * all(1 / 24.0f), a - a * aa * all(1 / 6.0f)};
  }
  void step() { g = turn * g; }
};
struct Brigade {
  int stages = 0;
  bool alien = false;
  std::vector<float> buckets;
  int at = 0;
  Bank in, out;
  float Ts = 1, tick = 1, h0 = 1, old = 0, tn = 0;
  bool even = true;
  void make(int n, bool isAlien, float hz, double sr) {
    stages = n;
    alien = isAlien;
    buckets.assign(n + 1, 0.0f);
    Ts = 1.0f / (float)sr;
    const float inHz = isAlien ? 9900.0f * 0.2f : hz, outHz = isAlien ? 9500.0f * 0.2f : hz;
    const f4 rootRe{-10329.2715f, -10329.2715f, 366.990557f, 366.990557f}, rootIm{-329.848f, 329.848f, -1811.4318f, 1811.4318f};
    in.poles({-55482, -55482, -26292, -26292}, {-25082, 25082, -59437, 59437}, inHz / 9900.0f * Ts);
    in.gain = C4{rootRe, rootIm} * (inHz / 9900.0f) * Ts;
    const f4 r{-11256, -11256, -13802, -13802}, i{-99566, 99566, -24606, 24606}, pr{-51468, -51468, -26276, -26276}, pi{-21437, 21437, -59699, 59699};
    const f4 m = pr * pr + pi * pi;
    const C4 coef{(r * pr + i * pi) / m, (i * pr - r * pi) / m};
    h0 = -sum(coef.re);
    out.poles(pr, pi, outHz / 9500.0f * Ts);
    out.gain = coef * out.pole;
    align();
  }
  void reset() {
    std::fill(buckets.begin(), buckets.end(), 0.0f);
    in.x = C4{};
    at = 0;
    old = tn = 0;
    even = true;
    align();
  }
  /// Lines the filters up with the clock: once a block, as the original does.
  void align() { in.time(tn); out.time(1 - tn); }
  void flush() {
    for (int i = 0; i < 4; ++i) {
      in.x.re[i] = fx::flush(in.x.re[i]); in.x.im[i] = fx::flush(in.x.im[i]);
    }
    old = fx::flush(old);
  }
  void setDelay(float seconds) {
    seconds = std::max(Ts, seconds - Ts);
    tick = std::max(Ts * 0.01f, 1.0f / ((2.0f * (float)stages) / seconds));
    in.delta(2 * tick);
    out.delta(-2 * tick);
  }
  float next(float u) {
    C4 acc;
    const float end = alien ? 1.0f : Ts, by = alien ? tick / Ts : tick;
    while (tn < end) {
      if (even) {
        in.step();
        buckets[at++] = sum(in.g.re * in.x.re - in.g.im * in.x.im);
        if (at > stages) at = 0;
      } else {
        const float y = buckets[at], d = y - old;
        old = y;
        out.step();
        acc += out.g * d;
      }
      even = !even;
      tn += by;
    }
    tn -= end;
    in.x = in.pole * in.x;
    in.x.re += all(u);
    // As in chowdsp: the sum is of what came in just now, where the paper has
    // the output filter's state. It is brighter so, and the levels suit it.
    return h0 * old + sum(acc.re);
  }
};

/// Shared by all nodes.
struct Tables {
  // Windowed sinc, 256 positions between samples, oldest tap first.
  std::vector<float> sinc16 = sinc(16), sinc32 = sinc(32), hann = std::vector<float>(8194);
  Tables() {
    for (int i = 0; i < 8194; ++i) hann[i] = 0.5f - 0.5f * std::cos(2 * kPi * (float)i / 8192.0f);
  }
  static std::vector<float> sinc(int n) {
    std::vector<float> t(257 * n);
    for (int j = 0; j <= 256; ++j) {
      for (int i = 0; i < n; ++i) {
        const double at = -i + n / 2 - 1 + j / 256.0, w = at - n / 2, c = 0.455 * at * M_PI;
        t[j * n + n - 1 - i] = (float)((0.42 - 0.5 * std::cos(2 * M_PI * w / n) + 0.08 * std::cos(4 * M_PI * w / n)) * 0.455 * (at == 0 ? 1 : std::sin(c) / c));
      }
    }
    return t;
  }
};

/// What is the same for all nodes in a block.
struct Global {
  float sr = 48000;
  double bpm = 120;
  bool sync = false;
  int type = ThirdInterp;
  float time = 1, feedback = 1, highCut = 0, lowCut = 20, pitch = 0, diffusion = 0, drive = 0, depth = 1, rate = 1, width = 1;
};

struct Node {
  bool active = false, dying = false;
  uint32_t id = 0, flags = 0;
  int parent = 0;    // 0, 1: an input; 2 + slot
  int place = -1;    // in the wanted list
  float p[kParams] = {};
  float level = 0, levelGain = 1;

  // Insanity: where the walk has taken delay and pan.
  bool wandered = false;
  float walkDelay = 0, walkPan = 0;
  OnePole delayWalk, panWalk;

  Ramp gain, inGain, feedback, delaySlow, delay, depth, panL, panR, pitchSt, pitchMix;
  GeoRamp drive;
  float state = 0, driveMix = 0, gate = 0, modDepth = 0, delayMod = 0, panMod = 0;
  OnePole lpf, hpf;
  float lpfHz = 20000, hpfHz = 20, lpfNow = 0, hpfNow = 0;
  float z[101] = {}, b = 0;
  Adaa adaa;
  Shifter shifter;
  Sine lfo, panLfo;

  int window = 0, windowWant = 0, revFading = 0, revWrite = 0, revRead = 0, revFilled = 0;
  float revGate = 1;
  std::vector<float> reversed;

  std::vector<float> ring;
  int size = 0, at = 0, filled = 0;
  int type = ThirdInterp, from = ThirdInterp;
  float typeMix = 1;
  Brigade brigades[3];
  float out[kControl] = {};

  void make(double sr, int ringSize) {
    ring.assign(ringSize, 0.0f);
    size = ringSize;
    reversed.assign(2 * ((int)sr + 2), 0.0f);
    brigades[0].make(4096, false, 2000, sr);
    brigades[1].make(16384, false, 9000, sr);
    brigades[2].make(8192, true, 0, sr);
    for (Ramp* r : {&gain, &inGain, &feedback, &panL, &panR, &pitchSt, &pitchMix}) r->time(sr, 0.05);
    delaySlow.time(sr, 0.15);
    delay.time(sr, 0.1);
    depth.time(sr, 0.01);
    drive.time(sr, 0.05);
    const float rc = 1.0f / (2 * kPi * 200.0f), k = 2 * (float)sr;
    b = (rc * k - 1) / (rc * k + 1);
  }

  /// Forgets all sound. The big buffers need no clearing: `filled` says how
  /// much of them is this node's.
  void silence() {
    at = filled = 0;
    revWrite = revFilled = revRead = 0;
    state = level = 0;
    lpf.z = hpf.z = 0;
    std::fill(z, z + 101, 0.0f);
    adaa.reset();
    shifter.reset();
    if (type >= BBDShort) brigades[type - BBDShort].reset();
  }

  /// After `silence` while playing: the sound comes in over 50 ms, for its
  /// start to have no click in the echoes.
  void comeIn() {
    const float to = inGain.target;
    inGain.jump(0);
    inGain.to(to);
  }

  static void lowpass(OnePole& f, float hz, float sr, bool now) {
    const float n = std::tan(kPi * std::min(hz, 0.49f * sr) / sr);
    f.set(n / (n + 1), n / (n + 1), (n - 1) / (n + 1), now);
  }
  static void highpass(OnePole& f, float hz, float sr, bool now) {
    const float n = std::tan(kPi * hz / sr);
    f.set(1 / (n + 1), -1 / (n + 1), (n - 1) / (n + 1), now);
  }
  void setPan(float pan) {
    const float u = 0.5f * (limit(-1, 1, pan) + 1);
    panL.to(std::sqrt(2 * (1 - u)));
    panR.to(std::sqrt(2 * u));
  }

  /// Takes up the parameters: once a block; at once if `force`.
  void cook(const Global& g, bool force) {
    const float sr = g.sr;
    double ms = wandered ? delayFrom01(walkDelay) : p[DLY];
    if (g.sync) ms = 1000 * rhythmSeconds(wandered ? walkDelay : delayTo01(p[DLY]), g.bpm);
    ms *= g.time;
    // Longer than there is room for, a synced delay goes to half the time.
    const double room = 1000.0 * (size - 64) / sr;
    while (g.sync && ms > room) ms *= 0.5;
    const float samples = (float)std::min(ms, room) * 0.001f * sr;

    const bool frozen = p[FDBK] >= kMaxFeedback;
    const float fb = limit(0, 0.95f, p[FDBK] * g.feedback);
    const float d = limit(0, 1, p[DIST] + g.drive);
    const float st = limit(-24, 24, p[PITCH] + g.pitch);
    const float gainNow = fromDb(p[GAIN]);
    levelGain = gainNow * (1 + (frozen ? kMaxFeedback : fb));
    const auto set = [force](auto& ramp, float v) { if (force) ramp.jump(v); else ramp.to(v); };
    set(gain, gainNow);
    set(inGain, frozen ? 0.0f : 1.0f);
    set(feedback, frozen ? 1.0f : std::pow(fb, 0.9f));
    set(delaySlow, samples);
    if (force) delay.jump(samples);
    set(depth, limit(0, 1, p[DIFF] + g.diffusion));
    set(drive, 19.5f * d * d + 0.5f);
    if (force) driveMix = drive.target >= 0.6f ? 1 : 0;

    float rate = p[MOD_FREQ];
    if (flags & kLfoSync) rate = (float)(1.0 / rhythmSeconds(modFreqTo01(rate), g.bpm));
    rate *= g.rate;
    lfo.set(rate, sr);
    panLfo.set(rate, sr);
    modDepth = 0.25f * sr * std::pow(limit(0, 1, p[MOD_DELAY] * g.depth), 2.5f);

    // The cutoffs glide: 30 ms.
    lpfHz = limit(200, 20000, p[LPF] * std::exp2(g.highCut));
    hpfHz = std::max(p[HPF], g.lowCut);
    const float glide = force ? 1.0f : 1 - std::exp(-kControl / (0.03f * sr));
    const auto cutoff = [&](float& now, float want, OnePole& f, auto make) {
      if (now == want && !force) return;
      now = force ? want : now * std::pow(want / now, glide);
      if (std::fabs(now / want - 1) < 1e-3f) now = want;
      make(f, now, sr, force);
    };
    cutoff(lpfNow, lpfHz, lpf, lowpass);
    cutoff(hpfNow, hpfHz, hpf, highpass);

    if (force) {
      pitchSt.jump(st);
      pitchMix.jump(st != 0 ? 1 : 0);
      shifter.shift = std::exp2(st / 12);
    } else {
      if (st != 0 && pitchMix.target == 0 && !pitchMix.moving()) shifter.reset();
      pitchSt.to(st);
      pitchMix.to(st != 0 ? 1 : 0);
    }

    int w = (int)(p[REV] * sr / 1000);
    w += w & 1;
    windowWant = w > 0 ? std::max(w, 8) : 0;
    if (force) { startWindow(); revGate = 1; revFading = 0; }

    const float pan = limit(-1, 1, (wandered ? walkPan : p[PAN]) * g.width);
    const float panDepth = limit(-1, 1, p[MOD_PAN] * g.depth);
    if (panDepth == 0 || rate == 0) {
      panLfo.reset();
      panMod = 0;
      setPan(pan);
    } else {
      panMod = 0.33f * panDepth * panLfo.x2;
      setPan(pan + panMod);
    }
    if (force) { panL.jump(panL.target); panR.jump(panR.target); }

    if (force) { type = from = g.type; typeMix = 1; }
    else if (g.type != type && typeMix >= 1) {
      from = type;
      type = g.type;
      typeMix = 0;
      if (type >= BBDShort) brigades[type - BBDShort].reset();
    }
    for (int t : {type, from}) if (t >= BBDShort) {
      Brigade& line = brigades[t - BBDShort];
      line.flush();
      if (t != BBDAlien) line.align();
      line.setDelay(delay.now / sr);
      if (type == from) break;
    }
  }

  void startWindow() {
    window = windowWant;
    revWrite = revFilled = revRead = 0;
  }

  inline float reverse(float x, const float* hann) {
    if (window) {
      const auto grain = [&](int i, int phase) {
        if (i >= revFilled) return 0.0f;
        const float where = (float)phase * (8192.0f / (float)(window - 1));
        const int j = (int)where;
        return reversed[i] * (hann[j] + (where - (float)j) * (hann[j + 1] - hann[j]));
      };
      // Two grains, half a window apart, each starting at what was heard just
      // now. The original's second one is a quarter off, so that the write
      // pointer crosses it at half its height, a click in every grain.
      const int half = window / 2, phase = revRead >= window ? revRead - window : revRead;
      float y = grain(revRead, phase);
      if (revFilled >= half) y += grain(revRead >= window ? revRead - window : revRead + window, phase >= half ? phase - half : phase + half);
      if (--revRead < 0) revRead = 2 * window - 1;
      reversed[revWrite] = revFading > 0 ? x * revGate : x;
      if (++revWrite >= 2 * window) revWrite = 0;
      if (revFilled < 2 * window) ++revFilled;
      x = y;
    }
    // A new length starts over, so the sound dips to silence for it.
    if (revFading) {
      revGate += (float)revFading * (1 / 256.0f);
      if (revGate <= 0) { revGate = 0; startWindow(); revFading = 1; }
      else if (revGate >= 1) { revGate = 1; revFading = 0; }
      x *= revGate;
    } else if (window != windowWant) revFading = -1;
    return x;
  }

  inline float allpass(float x, float& state) const {
    const float y = state + b * x;
    state = b * y - x;
    return y;
  }

  /// Eight of the allpasses over a run of samples: each lane is one stage
  /// further, one sample earlier. The same arithmetic as one after another.
  void allpass8(float* x, int n, float* s) const {
    typedef float f8 __attribute__((vector_size(32)));
    for (int j = 0; j < 7; ++j) for (int k = 0; k < 7 - j; ++k) x[j] = allpass(x[j], s[k]);
    f8 state, in{x[7], x[6], x[5], x[4], x[3], x[2], x[1], x[0]}, y;
    const f8 bb{b, b, b, b, b, b, b, b};
    std::memcpy(&state, s, 32);
    for (int t = 7;;) {
      y = state + bb * in;
      state = bb * y - in;
      x[t - 7] = y[7];
      if (++t >= n) break;
      const f8 next{x[t]};
      in = __builtin_shufflevector(next, y, 0, 8, 9, 10, 11, 12, 13, 14);
    }
    std::memcpy(s, &state, 32);
    for (int k = 6; k >= 0; --k) {
      float v = y[k];
      for (int stage = k + 1; stage < 8; ++stage) v = allpass(v, s[stage]);
      x[n - 1 - k] = v;
    }
  }

  void diffuse(float* x, int n) {
    int i = 0;
    for (; i < n && depth.moving(); ++i) x[i] = diffused(x[i], depth.next() * 100);
    const float stages = depth.target * 100;
    if (stages <= 0) return;
    int s = 0;
    if (n - i >= 16) for (; s + 8 <= (int)stages; s += 8) allpass8(x + i, n - i, z + s);
    for (; i < n; ++i) x[i] = diffused(x[i], stages, s);
  }
  inline float diffused(float x, float stages, int s = 0) {
    const int n = (int)stages;
    for (; s < n; ++s) x = allpass(x, z[s]);
    const float y = allpass(x, z[n]), f = stages - (float)n;
    return f * y + (1 - f) * x;
  }

  inline float distort(float x, float fade) {
    const float g = drive.next();
    const bool on = g >= 0.6f;
    if (!on && driveMix <= 0) return x;
    if (driveMix <= 0) { adaa.x1 = adaa.x2 = (double)(g * x); adaa.ad2x1 = Adaa::ad2(adaa.x1); adaa.d2 = Adaa::ad1(adaa.x1); }
    driveMix = on ? std::min(1.0f, driveMix + fade) : std::max(0.0f, driveMix - fade);
    const float y = (float)adaa.next((double)(g * x)) / g;
    return x + driveMix * (y - x);
  }

  inline float pitched(float x) {
    if (pitchMix.target == 0 && !pitchMix.moving()) { pitchSt.jump(0); return x; }
    if (pitchSt.moving()) shifter.shift = std::exp2(pitchSt.next() / 12);
    // What goes in comes up slowly too, or its start would click.
    const float mix = pitchMix.next(), y = shifter.next(pitchMix.target > 0 ? mix * x : x);
    return mix * y + (1 - mix) * x;
  }

  /// `N` samples ending `d` back, oldest first, as seen `ahead` samples from now.
  template <int N>
  const float* taps(int d, float* room, int ahead) const {
    const int here = at + ahead, first = here - d - (N - 1);
    if (first >= 0 && here < size && d + N <= filled) return &ring[first];
    for (int k = 0; k < N; ++k) {
      const int age = d + N - 1 - k;
      int i = here - age;
      if (i < 0) i += size;
      if (i >= size) i -= size;
      room[k] = age < filled + ahead ? ring[i] : 0.0f;
    }
    return room;
  }

  float readRing(int how, float d, const Tables& t, int ahead = 0) const {
    float room[32];
    d = limit(0, (float)(size - 40), d);
    int i = (int)d;
    float f = d - (float)i;
    switch (how) {
      case NoInterp: return *taps<1>(i, room, ahead);
      case LinearInterp: {
        const float* v = taps<2>(i, room, ahead);
        return v[1] + f * (v[0] - v[1]);
      }
      case FifthInterp: {
        if (i >= 2) { f += 2; i -= 2; }
        const float* v = taps<6>(i, room, ahead);
        const float d1 = f - 1, d2 = f - 2, d3 = f - 3, d4 = f - 4, d5 = f - 5;
        return v[5] * (-d1 * d2 * d3 * d4 * d5 / 120)
             + f * (v[4] * (d2 * d3 * d4 * d5 / 24) + v[3] * (-d1 * d3 * d4 * d5 / 12) + v[2] * (d1 * d2 * d4 * d5 / 12)
                    + v[1] * (-d1 * d2 * d3 * d5 / 24) + v[0] * (d1 * d2 * d3 * d4 / 120));
      }
      case Sinc16: return convolve<16>(i, f, t.sinc16.data(), room, ahead);
      case Sinc32: return convolve<32>(i, f, t.sinc32.data(), room, ahead);
      default: {
        if (i >= 1) { f += 1; i -= 1; }
        const float* v = taps<4>(i, room, ahead);
        const float d1 = f - 1, d2 = f - 2, d3 = f - 3;
        return v[3] * (-d1 * d2 * d3 / 6) + f * (v[2] * (d2 * d3 * 0.5f) + v[1] * (-d1 * d3 * 0.5f) + v[0] * (d1 * d2 / 6));
      }
    }
  }
  template <int N>
  float convolve(int i, float f, const float* table, float* room, int ahead) const {
    const float* v = taps<N>(std::max(0, i - (N / 2 - 1)), room, ahead);
    const float* c = table + (int)(f * 256) * N;
    f4 acc{};
    for (int k = 0; k < N; k += 4) {
      f4 a, b4;
      std::memcpy(&a, v + k, 16);
      std::memcpy(&b4, c + k, 16);
      acc += a * b4;
    }
    return sum(acc);
  }
  inline float brigade(int how, float x, float d, bool moving, float sr) {
    constexpr float makeup[3] = {0.85f, 0.65f, 1.0f};
    Brigade& line = brigades[how - BBDShort];
    if (moving) line.setDelay(d / sr);
    return makeup[how - BBDShort] * line.next(x);
  }

  void process(const float* in, float* const* wet, int n, const Global& g, const Tables& t) {
    const float fade = 1 / (0.005f * g.sr);
    const bool moving = delay.moving() || delaySlow.moving() || lfo.freq > 0;
    float d[kControl], x[kControl], shortest = delay.now;
    if (moving) {
      for (int i = 0; i < n; ++i) {
        delayMod = modDepth * lfo.next();
        delay.to(std::max(0.0f, delaySlow.next() + delayMod));
        d[i] = delay.next();
        shortest = std::min(shortest, d[i]);
      }
    } else {
      lfo.reset();
      delayMod = 0;
      std::fill(d, d + n, delay.now);
    }
    // With a delay longer than the block, what comes out of it is known
    // before what goes in, and everything can go block by block.
    const bool ahead = type < BBDShort && from < BBDShort && shortest > (float)(n + 40);
    const int run = ahead ? n : 1;
    for (int at0 = 0; at0 < n; at0 += run) {
      const auto read = [&](int i, int later) {
        float y = type < BBDShort ? readRing(type, d[i], t, later) : brigade(type, x[i] * typeMix, d[i], moving, g.sr);
        if (typeMix < 1) {
          y = typeMix * y + (1 - typeMix) * (from < BBDShort ? readRing(from, d[i], t, later) : brigade(from, x[i], d[i], moving, g.sr));
          typeMix += fade * 0.5f;
          if (typeMix >= 1) { typeMix = 1; from = type; }
        }
        out[i] = y;
      };
      if (ahead) for (int i = 0; i < n; ++i) read(i, i + 1);
      for (int i = at0; i < at0 + run; ++i) {
        x[i] = fx::flush(inGain.next() * (gain.next() * in[i]) + state);
        if (ahead) state = out[i] * feedback.next();
      }
      lpf.run(x + at0, run);
      hpf.run(x + at0, run);
      diffuse(x + at0, run);
      for (int i = at0; i < at0 + run; ++i) {
        x[i] = pitched(reverse(distort(x[i], fade), t.hann.data()));
        if (++at >= size) at = 0;
        ring[at] = x[i];
      }
      filled = std::min(size, filled + run);
      if (!ahead) { read(at0, 0); state = out[at0] * feedback.next(); }
    }
    float peak = 0;
    const float gateStep = (dying || (flags & kMuted)) ? -1 / 256.0f : 1 / 256.0f;
    for (int i = 0; i < n; ++i) {
      gate = limit(0, 1, gate + gateStep);
      const float shown = out[i] * gate;
      wet[0][i] += shown * panL.next();
      wet[1][i] += shown * panR.next();
      peak = std::max(peak, std::fabs(shown));
      panLfo.next();
    }
    level = std::max(peak, level * 0.965f);
    lpf.z = fx::flush(lpf.z);
    hpf.z = fx::flush(hpf.z);
    for (float& s : z) s = std::fabs(s) < 1e-15f ? 0.0f : s;
    if (std::fabs(adaa.x1) < 1e-15 && std::fabs(adaa.x2) < 1e-15) adaa.reset();
  }
};

class DelayMatrix {
 public:
  explicit DelayMatrix(double sampleRate) : nodes_(kNodes) {
    g_.sr = (float)sampleRate;
    // Two whole notes at 120 bpm and the deepest modulation, up to 62 kHz; above that, less.
    const int ring = std::min((int)(4.25 * sampleRate) + 64, 264000);
    for (auto& n : nodes_) n.make(sampleRate, ring);
    for (Ramp* r : {&dry_, &wet_}) r->time(sampleRate, 0.05);
    for (int ch = 0; ch < 2; ++ch) want_[ch] = {1u + (uint32_t)ch, ch, 0, {200, 0, 0, 0, 20000, 20, 0, 0, 0, 0, 0, 0, 0}};
    wanted_ = 2;
  }

  void setParam(int id, double value) {
    const float v = (float)value;
    switch (id) {
      case fx::P::dry: dryGain_ = v <= -60 ? 0 : fromDb(v); break;
      case fx::P::wet: wetGain_ = v <= -60 ? 0 : fromDb(v); break;
      case fx::P::comp: comp_ = v >= 0.5f; break;
      case fx::P::type: g_.type = (int)v; break;
      case fx::P::sync: g_.sync = v >= 0.5f; break;
      case fx::P::insanity: setInsanity(v); break;
      case fx::P::after: return_ = v >= 0.5f; if (return_ && insanity_ == 0) goHome(true); break;
      case fx::P::clear: if (v >= 0.5f && !clearHeld_) clearing_ = true; clearHeld_ = v >= 0.5f; break;
      case fx::P::time: g_.time = v; break;
      case fx::P::feedback: g_.feedback = v; break;
      case fx::P::highCut: g_.highCut = v; break;
      case fx::P::lowCut: g_.lowCut = v; break;
      case fx::P::pitch: g_.pitch = v; break;
      case fx::P::diffusion: g_.diffusion = v; break;
      case fx::P::drive: g_.drive = v; break;
      case fx::P::modDepth: g_.depth = v; break;
      case fx::P::modRate: g_.rate = v; break;
      case fx::P::width: g_.width = v; break;
    }
  }
  void setTempo(double bpm) { g_.bpm = bpm > 10 ? bpm : 120; }
  void seed(uint32_t s) { random_ = s * 2654435761u + 1; }

  void message(const uint8_t* bytes, int size) {
    uint32_t count = 0;
    if (size < 4) return;
    std::memcpy(&count, bytes, 4);
    count = std::min(count, (uint32_t)std::min(kNodes, (size - 4) / (int)sizeof(Wanted)));
    std::memcpy(want_, bytes + 4, count * sizeof(Wanted));
    for (uint32_t i = 0; i < count; ++i) if (want_[i].parent < 0 || want_[i].parent >= (int)i + 2) want_[i].parent = 0;
    wanted_ = (int)count;
    settle();
  }

  void reset() {
    for (auto& n : nodes_) if (n.dying) n.active = n.dying = false;
    settle();
    for (auto& n : nodes_) if (n.dying) n.active = n.dying = false;
    settle();
    for (auto& n : nodes_) {
      if (!n.active) continue;
      n.cook(g_, true);
      n.silence();
      n.lfo.reset();
      n.panLfo.reset();
      n.gate = n.flags & kMuted ? 0 : 1;
      std::fill(n.out, n.out + kControl, 0.0f);
    }
    counter_ = 0;
    clearing_ = false;
    fade_ = 1;
    levels();
    dry_.jump(dry_.target);
    wet_.jump(wet_.target);
  }

  void process(const float* const* in, float* const* out, int n) {
    for (int done = 0; done < n;) {
      if (counter_ == 0) control();
      const int m = std::min(n - done, kControl - counter_);
      float acc[2][kControl] = {};
      float* wet[2] = {acc[0], acc[1]};
      for (int k = 0; k < orders_; ++k) {
        Node& node = nodes_[order_[k]];
        node.process(node.parent < 2 ? in[node.parent] + done : nodes_[node.parent - 2].out, wet, m, g_, tables_);
      }
      for (int i = 0; i < m; ++i) {
        if (clearing_) {
          fade_ -= 1 / 256.0f;
          if (fade_ <= 0) {
            fade_ = 0;
            clearing_ = false;
            for (auto& node : nodes_) if (node.active) { node.silence(); node.comeIn(); }
          }
        } else if (fade_ < 1) fade_ = std::min(1.0f, fade_ + 1 / 256.0f);
        const float d = dry_.next(), w = wet_.next() * fade_;
        out[0][done + i] = d * in[0][done + i] + w * acc[0][i];
        out[1][done + i] = d * in[1][done + i] + w * acc[1][i];
      }
      done += m;
      counter_ = (counter_ + m) % kControl;
    }
  }

  /// For each node, in the order of the tree: how far the walk has taken delay
  /// (ms) and pan from where they are set, the modulation of both, the level.
  void meters(float* m) const {
    for (int i = 0; i < kNodes * 5; ++i) m[i] = 0;
    for (const auto& n : nodes_) {
      if (!n.active || n.dying || n.place < 0) continue;
      float* at = m + 5 * n.place;
      const float ms = n.wandered ? delayFrom01(n.walkDelay) : n.p[DLY];
      at[0] = ms - n.p[DLY];
      at[1] = n.wandered ? n.walkPan - n.p[PAN] : 0;
      at[2] = 1000 * n.delayMod / g_.sr;
      at[3] = n.panMod;
      at[4] = n.level;
    }
  }

 private:
  /// Brings the nodes there are towards the nodes that are wanted. A node that
  /// stays keeps its sound; others fade out, and their places are used again.
  void settle() {
    int slotOf[kNodes];
    bool kept[kNodes] = {};
    for (int i = 0; i < wanted_; ++i) {
      const Wanted& w = want_[i];
      slotOf[i] = -1;
      if (w.parent >= 2 && slotOf[w.parent - 2] < 0) continue;  // when its parent is there
      const int parent = w.parent < 2 ? w.parent : 2 + slotOf[w.parent - 2];
      int slot = -1;
      for (int s = 0; s < kNodes; ++s) if (nodes_[s].active && !kept[s] && nodes_[s].id == w.id && nodes_[s].parent == parent) slot = s;
      const bool fresh = slot < 0;
      if (fresh) for (int s = 0; s < kNodes && slot < 0; ++s) if (!nodes_[s].active && !kept[s]) slot = s;
      if (slot < 0) continue;  // when a dying one has gone
      Node& n = nodes_[slot];
      if (!fresh && n.wandered) {
        if (w.p[DLY] != n.p[DLY]) n.walkDelay = delayTo01(w.p[DLY]);
        if (w.p[PAN] != n.p[PAN]) n.walkPan = w.p[PAN];
      }
      n.active = true;
      n.dying = false;
      n.id = w.id;
      n.parent = parent;
      n.flags = w.flags;
      n.place = i;
      std::copy(w.p, w.p + kParams, n.p);
      if (fresh) {
        n.wandered = false;
        n.delayWalk.z = n.panWalk.z = 0;
        n.gate = 0;
        n.lfo.reset();
        n.panLfo.reset();
        n.cook(g_, true);
        n.silence();
        n.comeIn();
        if (insanity_ > 0) wander(n);
      }
      kept[slot] = true;
      slotOf[i] = slot;
    }
    waiting_ = false;
    for (int i = 0; i < wanted_; ++i) if (slotOf[i] < 0) waiting_ = true;
    for (int s = 0; s < kNodes; ++s) if (nodes_[s].active && !kept[s]) nodes_[s].dying = true;
    sort();
  }

  /// Parents before children.
  void sort() {
    bool placed[kNodes] = {};
    orders_ = 0;
    for (bool more = true; more;) {
      more = false;
      for (int s = 0; s < kNodes; ++s) {
        const Node& n = nodes_[s];
        if (!n.active || placed[s] || (n.parent >= 2 && !placed[n.parent - 2])) continue;
        placed[s] = more = true;
        order_[orders_++] = s;
      }
    }
  }

  void control() {
    // The faded ones go, children first.
    bool gone = false;
    for (int k = orders_ - 1; k >= 0; --k) {
      Node& n = nodes_[order_[k]];
      if (!n.dying || n.gate > 0) continue;
      bool parent = false;
      for (const auto& c : nodes_) parent |= c.active && c.parent == 2 + order_[k];
      if (parent) continue;
      n.active = n.dying = false;
      n.place = -1;
      gone = true;
    }
    if (gone) { if (waiting_) settle(); else sort(); }
    if (insanity_ > 0 && --untilWalk_ <= 0) walk();
    for (int k = 0; k < orders_; ++k) nodes_[order_[k]].cook(g_, false);
    levels();
  }

  void levels() {
    float sum = 0, reach[kNodes] = {};
    for (int k = 0; k < orders_; ++k) {
      const Node& n = nodes_[order_[k]];
      if (n.dying) continue;
      reach[order_[k]] = (n.parent < 2 ? 1.0f : reach[n.parent - 2]) * n.levelGain;
      sum += reach[order_[k]];
    }
    dry_.to(dryGain_);
    wet_.to(comp_ && sum > 0 ? wetGain_ / sum : wetGain_);
  }

  // ---- insanity: a random walk of every node's delay and pan
  void setInsanity(float v) {
    if (v == insanity_) return;
    const bool began = insanity_ == 0;
    insanity_ = v;
    walkHz_ = (float)(int)std::pow(10.0f, 1.0f + 0.65f * std::sqrt(v));
    if (v == 0) goHome(return_);
    else if (began) for (auto& n : nodes_) if (n.active && !n.wandered) wander(n);
    for (auto& n : nodes_) {
      Node::lowpass(n.delayWalk, 2.0f, walkHz_, true);
      Node::lowpass(n.panWalk, 2.0f, walkHz_, true);
      if (v == 0) n.delayWalk.z = n.panWalk.z = 0;
    }
  }
  static void wander(Node& n) {
    n.wandered = true;
    n.walkDelay = delayTo01(n.p[DLY]);
    n.walkPan = n.p[PAN];
  }
  void goHome(bool go) { if (go) for (auto& n : nodes_) n.wandered = false; }
  float dice() {
    random_ ^= random_ << 13;
    random_ ^= random_ >> 17;
    random_ ^= random_ << 5;
    return (float)random_ * (2.0f / 4294967296.0f) - 1;
  }
  void walk() {
    untilWalk_ = std::max(1, (int)std::lround(g_.sr / walkHz_ / kControl));
    const float scale = 0.5f * insanity_ * insanity_;
    for (int k = 0; k < orders_; ++k) {
      Node& n = nodes_[order_[k]];
      if (!n.wandered) wander(n);
      const float d = n.delayWalk.next(0.05f * dice() * scale), p = n.panWalk.next(0.1f * dice() * scale);
      if (!(n.flags & kHoldDelay)) n.walkDelay = limit(0, 1, n.walkDelay + d);
      if (!(n.flags & kHoldPan)) n.walkPan = limit(-1, 1, n.walkPan + p);
    }
  }

  Global g_;
  Tables tables_;
  std::vector<Node> nodes_;
  Wanted want_[kNodes] = {};
  int wanted_ = 0, order_[kNodes] = {}, orders_ = 0, counter_ = 0, untilWalk_ = 0;
  bool waiting_ = false, comp_ = false, return_ = false, clearing_ = false, clearHeld_ = false;
  float dryGain_ = 0.25f, wetGain_ = 0.25f, insanity_ = 0, walkHz_ = 10, fade_ = 1;
  uint32_t random_ = 1;
  Ramp dry_, wet_;
};

}  // namespace

FX_EXPORT(DelayMatrix);
