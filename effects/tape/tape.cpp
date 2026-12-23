// The tape effect: the signal chain of ../../upstream/chow-tape/Plugin/Source/PluginProcessor.cpp
// and the processors in ../../upstream/chow-tape/Plugin/Source/Processors, without JUCE.
//
//   Copyright (c) 2019-2022 Jatin Chowdhury and contributors, GPL-3.0
//   The wow's random walk is "mostly lifted" (as he puts it) from Mark
//   Hampton's ZetaCarinaeModules, GPL-3.0.
//
// What differs from the original is listed in README.md.
#include "fx_api.hpp"
#include "hysteresis.hpp"

namespace tape {
namespace P = fx::P;

inline double gainOf(double db) { return db > -100 ? std::pow(10.0, db / 20) : 0; }
/** juce::dsp::FastMathApproximations::tan */
inline V2 padeTan(V2 x) {
  const V2 xx = x * x;
  return x * (-135135.0 + xx * (17325.0 + xx * (-378.0 + xx))) / (-135135.0 + xx * (62370.0 + xx * (-3150.0 + 28.0 * xx)));
}

/** What the user sets, as the sections want it. */
struct Settings {
  double v[P::count] = {};
  double operator[](int id) const { return v[id]; }
  bool on(int id) const { return v[id] >= 0.5; }
};

// ------------------------------------------------------- input filters
/** A fourth-order Linkwitz-Riley crossover. */
struct Crossover {
  static constexpr double R2 = 1.41421356237;
  double g = 0, h = 0;
  V2 z[4] = {};
  void setCutoff(double hz, double fs) { g = std::tan(kPi * hz / fs); h = 1 / (1 + R2 * g + g * g); }
  void operator()(V2 x, V2& low, V2& high) {
    const V2 yH = (x - (R2 + g) * z[0] - z[1]) * h, tB = g * yH, yB = tB + z[0];
    z[0] = tB + yB;
    const V2 tL = g * yB, yL = tL + z[1];
    z[1] = tL + yL;
    const V2 yH2 = (yL - (R2 + g) * z[2] - z[3]) * h, tB2 = g * yH2, yB2 = tB2 + z[2];
    z[2] = tB2 + yB2;
    const V2 tL2 = g * yB2, yL2 = tL2 + z[3];
    z[3] = tL2 + yL2;
    low = yL2;
    high = yL - R2 * yB + yH - yL2;
  }
};

struct InputFilters {
  double fs;
  Switch power;
  Line makeup;
  fx::Smooth lowHz, highHz;  // logarithms
  Crossover low, high;
  Delay delay{1024};
  V2 cut[128];

  explicit InputFilters(double sampleRate) : fs(sampleRate) {
    makeup.setLength(512);
    lowHz.setTime(fs, 0.01);
    highHz.setTime(fs, 0.01);
  }
  void set(const Settings& s) {
    power.on = s.on(P::filtersOn);
    makeup.set(power.on && s.on(P::cutMakeup));
    lowHz.set(std::log(s[P::lowCut]));
    highHz.set(std::log(std::min(s[P::highCut], 0.48 * fs)));
  }
  void reset() {
    power.jump();
    makeup.jump(makeup.target);
    lowHz.jump(lowHz.target());
    highHz.jump(highHz.target());
    for (auto* f : {&low, &high}) std::fill(f->z, f->z + 4, V2{});
    delay.reset();
  }
  void process(V2* x, int n) {
    if (!power.running()) return;
    low.setCutoff(std::exp(lowHz.skip(n)), fs);
    high.setCutoff(std::exp(highHz.skip(n)), fs);
    for (int i = 0; i < n; ++i) {
      V2 below, above, y;
      low(x[i], below, y);
      high(y, y, above);
      cut[i] = below + above;
      x[i] = power.mix(x[i], y);
    }
    for (auto* f : {&low, &high}) for (auto& z : f->z) settle(z);
    if (!power.running()) reset();
  }
  /** Puts back what was cut, in time with what went through the tape. */
  void restore(V2* x, int n, double latency) {
    if (!power.running() && !makeup.moving()) return;
    for (int i = 0; i < n; ++i) {
      delay.push(power.running() ? cut[i] : V2{});
      const double g = makeup.next();
      if (g > 0) x[i] += g * delay.third(latency);
    }
  }
};

// ------------------------------------------------------- mid/side
struct MidSide {
  bool wanted = false, now = false;
  Line fade, before[2], after[2];
  explicit MidSide(double fs) {
    fade.setLength(0.04 * fs);
    fade.jump(1);
    for (int c : {0, 1}) for (auto* r : {&before[c], &after[c]}) { r->setLength(0.05 * fs); r->jump(1); }
  }
  void set(const Settings& s) {
    wanted = s.on(P::midSide);
    const double db = 6 * s[P::balance], undo = s.on(P::balanceMakeup) ? db : 0;
    before[0].set(gainOf(db));
    before[1].set(gainOf(-db));
    after[0].set(gainOf(-undo));
    after[1].set(gainOf(undo));
  }
  void reset() {
    now = wanted;
    fade.jump(1);
    for (int c : {0, 1}) { before[c].jump(before[c].target); after[c].jump(after[c].target); }
  }
  void encode(V2* x, int n) {
    const double g = gainOf(-3);
    for (int i = 0; i < n; ++i) {
      if (now) x[i] = V2{x[i][0] + x[i][1], x[i][0] - x[i][1]} * g;
      x[i] *= V2{before[0].next(), before[1].next()};
    }
  }
  void decode(V2* x, int n) {
    // Down, over to the other mode, and up again.
    if (wanted != now && !fade.moving()) fade.set(0);
    const double g = 0.5 * gainOf(3);
    for (int i = 0; i < n; ++i) {
      x[i] *= V2{after[0].next(), after[1].next()};
      if (now) x[i] = V2{x[i][0] + x[i][1], x[i][0] - x[i][1]} * g;
      if (fade.moving()) x[i] *= fade.next();
      else x[i] *= fade.now;
    }
    if (fade.now == 0 && !fade.moving()) {
      now = wanted;
      fade.set(1);
    }
  }
};

// ------------------------------------------------------- tone, before and after the tape
struct ToneStage {
  double fs, b0 = 1, b1 = 0, a1 = 0;
  Glide low, high, hz;
  V2 z{};
  explicit ToneStage(double sampleRate) : fs(sampleRate) {
    for (auto* r : {&low, &high, &hz}) r->setLength(0.05 * fs);
    hz.jump(500);
  }
  void set(double lowDb, double highDb, double freq) { low.set(gainOf(lowDb)); high.set(gainOf(highDb)); hz.set(freq); }
  void cook() {
    if (low.now == high.now) { b0 = low.now; b1 = a1 = 0; return; }
    const double r = 1 / std::sqrt(high.now / low.now), K = 1 / std::tan(kPi * hz.now / fs);
    const double a0 = r * K + 1;
    b0 = (high.now * r * K + low.now) / a0;
    b1 = (low.now - high.now * r * K) / a0;
    a1 = (1 - r * K) / a0;
  }
  void reset() { for (auto* r : {&low, &high, &hz}) r->jump(r->target); z = V2{}; cook(); }
  void process(V2* x, int n) {
    for (int i = 0; i < n; ++i) {
      if (low.moving() || high.moving() || hz.moving()) { low.next(); high.next(); hz.next(); cook(); }
      const V2 y = z + x[i] * b0;
      z = x[i] * b1 - y * a1;
      x[i] = y;
    }
    settle(z);
  }
};

// ------------------------------------------------------- compression
/** Smoothing that is one speed up and another down. */
struct Follower {
  double value = 0, up = 1, down = 1;
  bool rising = true;
  void set(double upMs, double downMs, double fs) {
    up = upMs < 1e-3 ? 0 : 1 - std::exp(-1000 / (fs * upMs));
    down = downMs < 1e-3 ? 0 : 1 - std::exp(-1000 / (fs * downMs));
  }
  double next(double x) {
    x = value + (rising ? up : down) * (x - value);
    rising = x > value;
    return value = x;
  }
};

/** Raises what is quiet by the amount, and what is loud not at all. */
struct Compressor {
  double fs;
  Switch power;
  Oversampler over;
  Line amount;
  Follower gain[2];
  double wait = 0, alpha = 0, boost = 0;
  V2 last{}, held{}, dry[128];

  explicit Compressor(double sampleRate) : fs(sampleRate) {
    amount.setLength(0.05 * fs);
    // The original rounds its latency up to whole samples, with a delay of 0.618 to 1.618 of them.
    const double have = over.latency();
    wait = 1 - (have - std::floor(have));
    if (wait == 1) wait = 0;
    else if (wait < 0.618) wait += 1;
    alpha = (1 - wait) / (1 + wait);
  }
  double latency() const { return power.on ? over.latency() + wait : 0; }
  void set(const Settings& s) {
    power.on = s.on(P::compOn);
    amount.set(s[P::compAmount]);
    // It is the gain that is smoothed, and it falls when the level rises.
    for (auto& g : gain) g.set(s[P::compRelease], s[P::compAttack], fs);
  }
  void reset() {
    power.jump();
    amount.jump(amount.target);
    over.reset();
    for (auto& g : gain) { g.value = 1; g.rising = true; }
    last = held = V2{};
    boost = 0;
  }
  static double lift(double x, double amount, double most) {
    if (amount <= 0 || x < 1e-5) return most;
    const float db = 20 * std::log10(float(x)), window = 2 * float(amount);
    return db < -window ? most : std::pow(10.f, 0.05f * (std::log(db + window + 1) - float(amount) - db));
  }
  void process(V2* x, int n) {
    if (!power.running()) { boost = 0; return; }
    std::copy(x, x + n, dry);
    V2 y[256];
    std::copy(x, x + n, y);
    over.raise(y, n);
    double by = 0, most = 1;
    for (int i = 0; i < 2 * n; ++i) {
      if (i % 4 == 0) { by = amount.skip(4); most = gainOf(by); }
      const V2 level = absolute(y[i]);
      double g[2];
      for (int c : {0, 1}) {
        const double want = lift(level[c], by, most);
        g[c] = std::min(want, gain[c].next(want));
      }
      y[i] *= V2{g[0], g[1]};
    }
    boost = 20 * std::log10(std::max(1e-5, std::min(gain[0].value, gain[1].value)));
    over.lower(y, n);
    for (int i = 0; i < n; ++i) {
      if (wait > 0) {  // a first-order allpass
        held = last + alpha * (y[i] - held);
        last = y[i];
        y[i] = held;
      }
      x[i] = power.mix(dry[i], y[i]);
    }
    settle(held);
    if (!power.running()) reset();
  }
};

// ------------------------------------------------------- the tape itself
struct TapeStage {
  double fs;
  Switch power;
  Hysteresis model;
  Oversampler over;
  Line drive, width, sat, duck;
  Glide makeup;
  DCBlocker blocker;
  int solver = NR4, stages = 1, nextSolver = NR4, nextStages = 1;
  V2 x[128 * Oversampler::kFactor], dry[128];

  explicit TapeStage(double sampleRate) : fs(sampleRate) {
    for (auto* r : {&drive, &width, &sat}) r->setLength(500);
    makeup.setLength(500);
    duck.setLength(256);
    duck.jump(1);
    blocker.setUp(fs, 35);
  }
  /** The model's own delay is taken to be 1.4 samples. */
  double latency() const { return power.on ? over.latency() + 1.4 : 0; }
  void set(const Settings& s) {
    power.on = s.on(P::tapeOn);
    drive.set(s[P::drive]);
    sat.set(s[P::saturation]);
    width.set(1 - s[P::bias]);
    makeup.set((1 + 0.6 * width.target) / (0.5 + 1.5 * (1 - sat.target)));
    nextSolver = int(s[P::mode]);
    nextStages = int(s[P::oversampling]);
  }
  bool mustDuck() const { return nextStages != stages || (nextSolver == V1) != (solver == V1); }
  void change() {
    if (mustDuck()) {
      over.stages = stages = nextStages;
      over.reset();
      model.reset();
      model.setSampleRate(fs * (1 << stages));
    }
    solver = nextSolver;
    model.cook(drive.now, width.now, sat.now, solver == V1);
  }
  void reset() {
    power.jump();
    for (auto* r : {&drive, &width, &sat}) r->jump(r->target);
    makeup.jump(makeup.target);
    duck.jump(1);
    over.stages = stages = nextStages;
    over.reset();
    model.reset();
    model.setSampleRate(fs * (1 << stages));
    solver = nextSolver;
    model.cook(drive.now, width.now, sat.now, solver == V1);
    blocker.reset();
  }

  template <Solver which>
  void solve(int n) {
    constexpr bool v1 = which == V1;
    // The original adds a bias oscillator in V1 mode, but at half the sample
    // rate and starting from 0, where every one of its samples is 0.
    constexpr double in = v1 ? 10000 : 1, out = v1 ? 1.414 / 10000 : 1;
    constexpr Solver solver = v1 ? RK4 : which;
    Hysteresis h = model;
    int i = 0;
    for (; i < n && (drive.moving() || width.moving() || sat.moving()); ++i) {
      h.cook(drive.next(), width.next(), sat.next(), v1);
      x[i] = h.step<solver>(x[i] * in) * out;
    }
    for (; i < n; ++i) x[i] = h.step<solver>(x[i] * in) * out;
    h.settled();
    model = h;
    if constexpr (!v1) for (i = 0; i < n; ++i) x[i] *= makeup.next();
  }

  void process(V2* io, int n) {
    if (!power.running()) { if (nextSolver != solver || nextStages != stages) reset(); return; }
    if (mustDuck()) {
      if (duck.target != 0) duck.set(0);
      else if (!duck.moving()) { change(); duck.set(1); }
    } else {
      if (duck.target == 0) duck.set(1);
      if (nextSolver != solver) change();
    }
    // Far enough out, the solvers do not hold.
    const V2 most = both(solver == RK2 ? 8 : solver == RK4 || solver == V1 ? 10 : solver == STN ? 20 : 12.5);
    for (int i = 0; i < n; ++i) {
      dry[i] = io[i];
      x[i] = withSign(least(absolute(io[i]), most), io[i]);
    }
    over.raise(x, n);
    const int m = n << stages;
    switch (solver) {
      case RK2: solve<RK2>(m); break;
      case RK4: solve<RK4>(m); break;
      case NR4: solve<NR4>(m); break;
      case NR8: solve<NR8>(m); break;
      case STN: solve<STN>(m); break;
      default: solve<V1>(m);
    }
    over.lower(x, n);
    for (int i = 0; i < n; ++i) io[i] = power.mix(dry[i], blocker(x[i]) * duck.next());
    blocker.settled();
    if (!power.running()) reset();
  }
};

// ------------------------------------------------------- chew and degrade
/** A first-order low pass, of its own frequency on each side. */
struct Muffle {
  double fs;
  Glide hz[2];
  V2 b = both(1), a{}, z{};
  Muffle(double sampleRate, double steps, double start) : fs(sampleRate) {
    for (auto& r : hz) { r.setLength(steps); r.jump(start); }
    cook();
  }
  void set(double l, double r) { hz[0].set(l); hz[1].set(r); }
  void cook() {
    const V2 c = 1.0 / padeTan(V2{hz[0].now, hz[1].now} * (kPi / fs));
    b = 1.0 / (c + 1.0);
    a = (1.0 - c) * b;
  }
  void reset() { for (auto& r : hz) r.jump(r.target); z = V2{}; cook(); }
  V2 operator()(V2 x) {
    if (hz[0].moving() || hz[1].moving()) { hz[0].next(); hz[1].next(); cook(); }
    const V2 y = z + x * b;
    z = x * b - y * a;
    return y;
  }
};

/** Now and then the tape was chewed: quiet passages drop out and the highs go. */
struct Chew {
  static constexpr int kStep = 64;
  double fs, open;
  Switch power;
  double depth = 0, freq = 0, variance = 0;
  Line mix, power1;
  Muffle filter;
  Random random;
  int until = 0, counter = 0, phase = 0;
  bool crinkled = false;
  double amount = 0, hurt = 0;

  explicit Chew(double sampleRate) : fs(sampleRate), open(std::min(22000.0, 0.49 * fs)), filter(fs, 0.02 * fs, open) {
    mix.setLength(0.01 * fs);
    power1.setLength(0.005 * fs);
    power1.jump(1);
  }
  void set(const Settings& s) {
    power.on = s.on(P::chewOn);
    depth = s[P::chewDepth];
    freq = s[P::chewFreq];
    variance = s[P::chewVar];
    if (power.on && power.wet == 0) until = dryTime();
  }
  int dryTime() {
    const double t = std::pow(freq, 0.1), v = std::pow(random.unit() * 2.0, variance);
    return random.between(int((1 - t) * fs * v), int((2 - 1.99 * t) * fs * v));
  }
  int wetTime() {
    const double t = std::pow(freq, 0.1), start = 0.2 + 0.8 * depth, end = start - (0.001 + 0.01 * depth);
    const double v = std::pow(random.unit() * 2.0, variance);
    return random.between(int((1 - t) * fs * v), int((1 - t + start - end * t) * fs * v));
  }
  void reset() {
    power.jump();
    crinkled = false;
    until = dryTime();
    counter = phase = 0;
    amount = hurt = 0;
    mix.jump(0);
    power1.jump(1);
    filter.set(open, open);
    filter.reset();
  }
  void control() {
    const double muffled = open - (open - 5000) * depth;
    if (freq == 0) {
      hurt = 0;
      filter.set(open, open);
    } else if (freq == 1) {
      hurt = 1;
      amount = 3 * depth;
      filter.set(muffled, muffled);
    } else if (counter >= until) {
      counter = 0;
      crinkled = !crinkled;
      hurt = crinkled ? 1 : 0;
      if (crinkled) {
        amount = (1 + 2 * random.unit()) * depth;
        filter.set(muffled, muffled);
        until = wetTime();
      } else {
        filter.set(open, open);
        until = dryTime();
      }
    } else {
      amount = (1 + 2 * random.unit()) * depth;
      if (crinkled) filter.set(muffled, muffled);
    }
    mix.set(hurt);
    power1.set(1 + amount);
    counter += kStep;
  }
  void process(V2* x, int n) {
    if (!power.running()) return;
    for (int i = 0; i < n; ++i) {
      if (phase == 0) control();
      phase = (phase + 1) % kStep;
      const V2 dry = x[i];
      V2 y = dry;
      if (mix.target != 0 || mix.moving()) {
        const double m = mix.next(), p = power1.next();
        const V2 s = absolute(y);
        const V2 worn = withSign(V2{std::pow(float(s[0]), float(p)), std::pow(float(s[1]), float(p))}, y);
        y += m * (worn - y);
      }
      x[i] = power.mix(dry, filter(y));
    }
    settle(filter.z);
    if (!power.running()) reset();
  }
};

/** Noise, lost highs and an unsteady level. */
struct Degrade {
  static constexpr int kStep = 2048;
  double fs;
  Switch power;
  double depth = 0, amount = 0, variance = 0, envelope = 0;
  int counter = kStep;
  Muffle filter;
  Line noise, gain;
  Follower level;
  Random random, left, right;

  explicit Degrade(double sampleRate) : fs(sampleRate), filter(fs, 20, std::min(20000.0, 0.49 * fs)) {
    noise.setLength(512);
    gain.setLength(512);
    gain.jump(1);
  }
  void set(const Settings& s) {
    power.on = s.on(P::degradeOn);
    depth = s[P::degradeDepth] * (s.on(P::degradeTenth) ? 0.1 : 1);
    amount = s[P::degradeAmount];
    variance = s[P::degradeVar];
    envelope = s[P::degradeEnv];
    if (power.on && power.wet == 0) restart();
  }
  void control() {
    const double hz = 200 * std::pow(100.0, 1 - amount);
    const auto wander = [&] { return std::min(hz + variance * (hz / 0.6) * (random.unit() - 0.5), 0.49 * fs); };
    const double l = wander(), r = wander();
    filter.set(l, r);
    noise.set(0.5 * depth * amount);
    level.set(10, 20 * std::pow(250.0, 1 - std::pow(envelope, 0.8)), fs);
    gain.set(gainOf(std::min(-24 * depth + variance * 36 * (random.unit() - 0.5), 3.0)));
  }
  void reset() { power.jump(); restart(); }
  void restart() {
    control();
    counter = 0;
    filter.reset();
    noise.jump(noise.target);
    gain.jump(gain.target);
    level.value = 0;
    level.rising = true;
  }
  void process(V2* x, int n) {
    if (!power.running()) return;
    const bool follows = envelope > 0;
    for (int i = 0; i < n; ++i) {
      if (++counter >= kStep) { control(); counter = 0; }
      const V2 s = absolute(x[i]);
      const double loud = level.next(0.5 * (s[0] + s[1])), hiss = noise.next() * (follows ? loud : 1);
      const V2 y = x[i] + hiss * V2{left.unit() - 0.5, right.unit() - 0.5};
      x[i] = power.mix(x[i], filter(y) * gain.next());
    }
    settle(filter.z);
    level.value = fx::flush(level.value);
    if (!power.running()) reset();
  }
};

// ------------------------------------------------------- wow and flutter
struct Wobble {
  static constexpr double kRest = 0.001;  // the depth below which it is off
  static constexpr int kStep = 512, kLongest = 8000;
  double fs;
  Switch power;
  bool wanted = false;
  Glide wowDepth, flutterDepth;
  double wowHz = 0, drift = 0, variance = 0, wowStep = 0, flutterStep = 0;
  double wow = 0, flutter[3] = {};
  double walk = 0, low1 = 0, low2 = 0, lowG, lowH;  // an Ornstein-Uhlenbeck process and its low pass
  double length = 0;
  int phase = 0;
  Random random, driftRandom;
  Delay delay{8192};
  DCBlocker blocker;

  explicit Wobble(double sampleRate) : fs(sampleRate) {
    for (auto* r : {&wowDepth, &flutterDepth}) { r->setLength(0.05 * fs); r->jump(kRest); }
    lowG = std::tan(kPi * 10 / fs);
    lowH = 1 / (1 + lowG * (lowG + std::sqrt(2.0)));
    blocker.setUp(fs, 15);
  }
  void set(const Settings& s) {
    const double w = std::max(kRest, std::pow(s[P::wowDepth], 3.0)), f = std::max(kRest, std::sqrt(std::pow(s[P::flutterDepth], 3.0) * 81 / 625));
    wowDepth.set(w);
    flutterDepth.set(f);
    wowHz = s[P::wowRate];
    drift = s[P::wowDrift];
    variance = std::pow(s[P::wowVar], 1.25);
    flutterStep = kTwoPi * s[P::flutterRate] / fs;
    power.on = s.on(P::wobbleOn) && (w > kRest || f > kRest);
  }
  void reset() {
    power.jump();
    wowDepth.jump(wowDepth.target);
    flutterDepth.jump(flutterDepth.target);
    wow = flutter[0] = flutter[1] = flutter[2] = 0;
    walk = low2 = variance;
    low1 = 0;
    length = 0;
    phase = 0;
    delay.reset();
    blocker.reset();
  }
  static void turn(double& angle, double by) { angle += by; while (angle >= kTwoPi) angle -= kTwoPi; }
  double wander() {
    if (variance > 0) {
      const float r = std::sqrt(-2 * std::log(1 - random.unit())), t = float(kTwoPi) * random.unit();
      walk += r * std::sin(t) * (1 / 1.41421356f / 2.33f) * variance / std::sqrt(fs);
    }
    walk += (variance * 20 + 1) * (variance - walk) / fs;
    const double v3 = walk - low2, v1 = lowH * (low1 + lowG * v3), v2 = low2 + lowG * v1;
    low1 = 2 * v1 - low1;
    low2 = 2 * v2 - low2;
    return v2;
  }
  void process(V2* x, int n) {
    const bool running = power.running();
    for (int i = 0; i < n; ++i) {
      if (phase == 0) wowStep = kTwoPi * wowHz * (1 + std::pow(driftRandom.unit(), 1.25f) * drift) / fs;
      phase = (phase + 1) % kStep;
      turn(wow, wowStep);
      for (int k = 0; k < 3; ++k) turn(flutter[k], (k + 1) * flutterStep);
      delay.push(x[i]);
      if (!running) continue;
      const double w = 1000 * wowDepth.next(), f = flutterDepth.next();
      length = w * (std::cos(float(wow)) + wander()) + w + 350
             + f * (-230 * std::cos(float(flutter[0])) - 80 * std::cos(float(flutter[1] + 13 * kPi / 4)) - 99 * std::cos(float(flutter[2] - kPi / 10)));
      length = std::clamp(length, 0.0, double(kLongest));
      x[i] = power.mix(x[i], blocker(delay.third(length)));
    }
    low1 = fx::flush(low1);
    low2 = fx::flush(low2);
    walk = fx::flush(walk);
    blocker.settled();
    if (!running) length = 0;
  }
};

// ------------------------------------------------------- loss
struct Loss {
  static constexpr int kFade = 1024;
  double fs;
  int order;
  Switch power;
  double speed = 0, spacing = 0, thickness = 0, gap = 0;
  double have[4] = {-1, -1, -1, -1};
  std::vector<double> cosines, wanted;
  std::vector<double> taps[2];
  Biquad bump[2];
  int active = 0, fade = 0;
  std::vector<V2> past;  // twice over, so that any stretch of it is in one piece
  int at = 0;
  Delay lag{4096};
  Line lags[2];

  explicit Loss(double sampleRate)
      : fs(sampleRate), order(int(64 * fs / 44100)), cosines(order), wanted(order), past(2 * order) {
    for (auto& t : taps) t.assign(order, 0);
    for (int i = 0; i < order; ++i) cosines[i] = std::cos(kTwoPi * i / order);
    for (auto& r : lags) r.setLength(0.05 * fs);
  }
  double latency() const { return power.on ? order / 2 : 0; }
  void set(const Settings& s) {
    power.on = s.on(P::lossOn);
    speed = s[P::speed];
    spacing = s[P::spacing];
    thickness = s[P::thickness];
    gap = s[P::gap];
    // The right side lags when the angle is negative, the left when it is not.
    const double lagged = 0.25 / 39.370078740157 * std::sin(std::fabs(s[P::azimuth]) * kPi / 180) * (speed / 39.370078740157) * fs;
    const int side = s[P::azimuth] < 0 ? 1 : 0;
    lags[side].set(lagged);
    lags[1 - side].set(0);
  }
  bool moved() const { return speed != have[0] || spacing != have[1] || thickness != have[2] || gap != have[3]; }
  void cook(int which) {
    have[0] = speed; have[1] = spacing; have[2] = thickness; have[3] = gap;
    std::fill(wanted.begin(), wanted.end(), 0.0);
    for (int k = 0; k < order / 2; ++k) {
      const double wave = kTwoPi * std::max(k * fs / order, 20.0) / (speed * 0.0254);
      const double thick = wave * thickness * 1e-6, halfGap = wave * gap * 1e-6 / 2;
      wanted[k] = wanted[order - k - 1] = std::exp(-wave * spacing * 1e-6) * (1 - std::exp(-thick)) / thick * std::sin(halfGap) / halfGap;
    }
    auto& h = taps[which];
    for (int n = 0; n < order / 2; ++n) {
      double sum = 0;
      for (int k = 0, turn = 0; k < order; ++k) {
        sum += wanted[k] * cosines[turn];
        turn += n;
        if (turn >= order) turn -= order;
      }
      h[order / 2 + n] = h[order / 2 - n] = sum / order;
    }
    // The head bump
    const double hz = speed * 0.0254 / (gap * 1e-6 * 500);
    const double A = std::sqrt(std::max(1.5 * (1000 - std::fabs(hz - 100)) / 1000, 1.0));
    const double w = kTwoPi * std::max(hz, 2.0) / fs, alpha = std::sin(w) / 4, a0 = 1 + alpha / A;
    Biquad& b = bump[which];
    b.b0 = (1 + alpha * A) / a0;
    b.b1 = b.a1 = -2 * std::cos(w) / a0;
    b.b2 = (1 - alpha * A) / a0;
    b.a2 = (1 - alpha / A) / a0;
    b.reset();
  }
  void reset() {
    power.jump();
    fade = 0;
    cook(active);
    bump[active].reset();
    std::fill(past.begin(), past.end(), V2{});
    at = 0;
    lag.reset();
    for (auto& r : lags) r.jump(r.target);
  }
  V2 filtered(int which) const {
    const double* h = taps[which].data();
    const V2* z = past.data() + at;
    V2 y{}, y2{};
    int i = 1;  // the first is 0
    for (; i + 1 < order; i += 2) { y += z[i] * h[i]; y2 += z[i + 1] * h[i + 1]; }
    if (i < order) y += z[i] * h[i];
    return y + y2;
  }
  void process(V2* x, int n) {
    if (!power.running()) return;
    if (fade == 0 && moved()) { cook(1 - active); fade = kFade; }
    for (int i = 0; i < n; ++i) {
      at = at == 0 ? order - 1 : at - 1;
      past[at] = past[at + order] = x[i];
      V2 y = bump[active](filtered(active));
      if (fade > 0) {
        const V2 next = bump[1 - active](filtered(1 - active));
        --fade;
        y = next + double(fade) / kFade * (y - next);
        if (fade == 0) active = 1 - active;
      }
      lag.push(y);
      if (lags[0].moving() || lags[1].moving() || lags[0].now > 0 || lags[1].now > 0) y = V2{lag.third(lags[0].next())[0], lag.third(lags[1].next())[1]};
      x[i] = power.mix(x[i], y);
    }
    for (auto& b : bump) b.settled();
    if (!power.running()) reset();
  }
};

// ------------------------------------------------------- all of it
class Tape {
 public:
  explicit Tape(double sampleRate)
      : fs(sampleRate), filters(fs), midSide(fs), toneIn(fs), toneOut(fs), compressor(fs), tape(fs), chew(fs), degrade(fs), wobble(fs), loss(fs) {
    for (auto* r : {&inGain, &outGain, &mix, &wait}) r->setLength(512);
    fall = std::exp(-1 / (0.15 * fs));
    seed(1);
  }

  void seed(uint32_t s) {
    uint64_t next = s;
    for (Random* r : {&chew.random, &degrade.random, &degrade.left, &degrade.right, &wobble.random, &wobble.driftRandom}) {
      next = next * 6364136223846793005ull + 1442695040888963407ull;
      r->seed = next >> 16;
    }
  }

  void setParam(int id, double value) { s.v[id] = value; }

  void paramsChanged() {
    inGain.set(gainOf(s[P::inGain]));
    outGain.set(gainOf(s[P::outGain]));
    mix.set(s[P::mix]);
    filters.set(s);
    midSide.set(s);
    const double bass = s.on(P::toneOn) ? s[P::bass] : 0, treble = s.on(P::toneOn) ? s[P::treble] : 0;
    toneIn.set(bass, treble, s[P::toneFreq]);
    toneOut.set(-bass, -treble, s[P::toneFreq]);
    compressor.set(s);
    tape.set(s);
    chew.set(s);
    degrade.set(s);
    wobble.set(s);
    loss.set(s);
  }

  void reset() {
    fresh = false;
    for (auto* r : {&inGain, &outGain, &mix}) r->jump(r->target);
    filters.reset();
    midSide.reset();
    toneIn.reset();
    toneOut.reset();
    compressor.reset();
    tape.reset();
    chew.reset();
    degrade.reset();
    wobble.reset();
    loss.reset();
    dry.reset();
    wait.jump(exactLatency());
    for (V2* p : {&inPeak, &outPeak}) *p = V2{};
  }

  double exactLatency() const { return loss.latency() + tape.latency() + compressor.latency(); }
  int latency() const { return int(std::lround(exactLatency())); }

  void process(const float* const* in, float* const* out, int n) {
    if (fresh) reset();
    V2 x[128];
    for (int i = 0; i < n; ++i) {
      const V2 clean{in[0][i], in[1][i]};
      dry.push(clean);
      x[i] = clean * inGain.next();
      inPeak = peak(inPeak, x[i]);
    }
    filters.process(x, n);
    midSide.encode(x, n);
    toneIn.process(x, n);
    compressor.process(x, n);
    tape.process(x, n);
    toneOut.process(x, n);
    chew.process(x, n);
    degrade.process(x, n);
    wobble.process(x, n);
    loss.process(x, n);

    // Whole samples for a mix that is mostly dry: interpolation costs highs.
    const double exact = exactLatency();
    wait.set(mix.target < 0.15 ? std::round(exact) : exact);
    midSide.decode(x, n);
    filters.restore(x, n, exact);
    bool bad = false;
    for (int i = 0; i < n; ++i) {
      const double wet = mix.next(), later = wait.next();
      V2 y = x[i] * (outGain.next() * wet);
      if (wet < 1) y += (1 - wet) * dry.fifth(later + (n - 1 - i));  // the whole block is in it
      bad |= !(std::fabs(y[0]) < 100 && std::fabs(y[1]) < 100);
      outPeak = peak(outPeak, y);
      out[0][i] = float(y[0]);
      out[1][i] = float(y[1]);
    }
    settle(inPeak);
    settle(outPeak);
    if (bad) {
      for (int c : {0, 1}) std::fill(out[c], out[c] + n, 0.f);
      reset();
    }
  }

  void meters(float* m) const {
    const auto db = [](double x) { return float(20 * std::log10(std::max(x, 1e-5))); };
    m[P::meter_inL] = db(inPeak[0]);
    m[P::meter_inR] = db(inPeak[1]);
    m[P::meter_outL] = db(outPeak[0]);
    m[P::meter_outR] = db(outPeak[1]);
    m[P::meter_boost] = float(compressor.boost);
    m[P::meter_delay] = float(wobble.length / fs * 1000);
    m[P::meter_chewed] = float(chew.power.on ? chew.mix.now : 0);
  }

 private:
  V2 peak(V2 before, V2 x) const { return -least(-before * fall, -absolute(x)); }

  double fs, fall;
  bool fresh = true;
  Settings s;
  Line inGain, outGain, mix, wait;
  InputFilters filters;
  MidSide midSide;
  ToneStage toneIn, toneOut;
  Compressor compressor;
  TapeStage tape;
  Chew chew;
  Degrade degrade;
  Wobble wobble;
  Loss loss;
  Delay dry{2048};
  V2 inPeak{}, outPeak{};
};
}  // namespace tape

using TapeEffect = tape::Tape;
FX_EXPORT(TapeEffect);
