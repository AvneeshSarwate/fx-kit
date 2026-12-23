// The rotary speaker and tube preamp of setBfree without their plugin
// wrappers, after ../../upstream/setbfree/b_whirl/whirl.c and ../../upstream/setbfree/b_whirl/lv2.c:
//
//   Copyright (C) 2003-2004 Fredrik Kilander <fk@dsv.su.se>
//   Copyright (C) 2008-2018 Robin Gareus <robin@gareus.org>
//   Copyright (C) 2010 Ken Restivo <ken@restivo.org>
//   Copyright (C) 2012 Will Panther <pantherb@setbfree.org>
//   GPL-2.0-or-later
//
// What differs from them is listed in README.md.
#include <algorithm>
#include "fx_api.hpp"
#include "horn_colour.hpp"
#include "preamp.hpp"
extern "C" {
#include "b_whirl/eqcomp.h"
}

namespace rotary {
using namespace fx;

constexpr int kChunk = 64;  // samples between control updates, as upstream's
constexpr int kBuffer = 1 << 12, kBufferMask = kBuffer - 1;
constexpr double kPi = 3.14159265358979323846;

double wrap(double turns) { return turns - std::floor(turns); }
double gainOf(double db, double off) { return db <= off ? 0.0 : std::pow(10.0, 0.05 * db); }

/// One of upstream's equaliser stages; gliding to where its controls are.
struct Filter {
  struct Coefs { double b0 = 0, b1 = 0, b2 = 0, a1 = 0, a2 = 0; };
  struct State {
    double z1 = 0, z2 = 0;
    double run(const Coefs& c, double x) {
      const double y = c.b0 * x + z1;
      z1 = c.b1 * x - c.a1 * y + z2;
      z2 = c.b2 * x - c.a2 * y;
      return y;
    }
  };

  double rate = 48000;
  int type = 0, wantedType = 0;
  double f = 1000, q = 1, g = 0, wantedF = 1000, wantedQ = 1, wantedG = 0;
  bool moving = false;
  Coefs now, step, next, old;
  State state[2], oldState[2];
  int fade = 0, fadeLength = 1;

  void want(double type_, double f_, double q_, double g_) {
    wantedType = int(type_);
    wantedF = std::min(f_, 0.4998 * rate);
    wantedQ = q_;
    wantedG = g_;
  }

  Coefs compute() const {
    double c[6];
    eqCompute(type, f, q, g, c, rate);
    return {c[EQC_B0], c[EQC_B1], c[EQC_B2], c[EQC_A1], c[EQC_A2]};
  }

  void jump() {
    type = wantedType;
    f = wantedF;
    q = wantedQ;
    g = wantedG;
    now = next = compute();
    moving = false;
  }

  void clear() {
    jump();
    fade = 0;
    for (State& s : state) s = {};
  }

  /// Every chunk.
  void update() {
    if (moving) now = next;
    moving = false;
    for (State& s : state) s = {flush(s.z1), flush(s.z2)};
    if (type != wantedType) {
      if (fade) return;
      old = now;
      std::copy(state, state + 2, oldState);
      for (State& s : state) s = {};
      jump();
      fade = fadeLength;
      return;
    }
    if (f == wantedF && q == wantedQ && g == wantedG) return;
    // Limit large jumps, then approach.
    const double a = 2000.0 / rate, b = 880.0 / rate;
    f += a * std::clamp(wantedF - f, -0.02 * rate, 0.02 * rate);
    g += a * std::clamp(wantedG - g, -10.0, 10.0);
    q += b * (wantedQ - q);
    if (std::fabs(g - wantedG) < 1e-3) g = wantedG;
    if (std::fabs(f - wantedF) < 1e-2) f = wantedF;
    if (std::fabs(q - wantedQ) < 1e-3) q = wantedQ;
    next = compute();
    step = {(next.b0 - now.b0) / kChunk, (next.b1 - now.b1) / kChunk, (next.b2 - now.b2) / kChunk, (next.a1 - now.a1) / kChunk, (next.a2 - now.a2) / kChunk};
    moving = true;
  }

  /// Before the channels of each sample.
  void advance() {
    if (moving) {
      now.b0 += step.b0;
      now.b1 += step.b1;
      now.b2 += step.b2;
      now.a1 += step.a1;
      now.a2 += step.a2;
    }
    if (fade) --fade;
  }

  float run(int channel, float x) {
    double y = state[channel].run(now, x);
    if (fade) y += (oldState[channel].run(old, x) - y) * fade / fadeLength;
    return float(y);
  }
};

/// What turns the horn or the drum: whirlProc2's speeds and brake.
struct Motor {
  double rate = 48000;
  double hardstop = 10, brakeSpeed = 60;  // rpm
  double angle = 0, speed = 0, target = 0;  // turns; turns per sample
  double accelerate = 1, decelerate = 1;    // seconds
  bool brake = false;                       // stop at a place
  double place = 0;
  int changing = 0;
  bool creeping = false;

  double perSample(double rpm) const { return rpm / (60.0 * rate); }

  void setTarget(double rpm) {
    const double to = perSample(rpm);
    if (to == target) return;
    target = to;
    if (speed < target) changing = 1;
    else if (target < speed) changing = -1;
  }

  bool there() const {
    const double d = std::fabs(angle - place);
    return std::min(d, 1.0 - d) < 2.0 / kAngles;
  }

  /// Every chunk.
  void update() {
    if (creeping) speed = 0;
    creeping = false;
    const double toGo = wrap(place - angle) / kChunk;
    if (changing) {
      bool flywheel = false;  // no deceleration, to reach the stop position smoothly
      if (brake && target == 0 && speed > 0 && speed < perSample(hardstop)) {
        if (there()) {
          angle = place;
          speed = 0;
        } else {
          // At most the speed that gets there in this chunk, at least 3 rpm.
          if (speed > toGo) speed = toGo;
          else if (speed < perSample(3)) speed = perSample(3);
          flywheel = true;
        }
      }
      if (!flywheel) speed += (1 - std::exp(-kChunk / (rate * (changing > 0 ? accelerate : decelerate)))) * (target - speed);
      if (std::fabs(target - speed) < perSample(0.05)) {
        changing = 0;
        speed = target;
      }
    }
    // Stopped somewhere else: turn on to the stop position.
    if (brake && !changing && speed == 0 && angle != place) {
      if (there()) angle = place;
      else {
        creeping = true;
        speed = std::min(toGo, perSample(brakeSpeed));
      }
    }
  }

  void settle() {
    speed = target;
    angle = brake && target == 0 ? place : 0;
    changing = 0;
    creeping = false;
  }

  void turn() {
    angle += speed;
    if (angle >= 1) angle -= 1;
  }
};

class Rotary {
 public:
  explicit Rotary(double sampleRate) : rate(sampleRate) {
    makeColours(colours);
    for (int i = 0; i < kAngles; ++i) cosine[i] = float(std::cos(2 * kPi * i / kAngles));
    for (Filter* f : {&hornA, &hornB, &drumFilter}) {
      f->rate = rate;
      f->fadeLength = int(0.02 * rate);
    }
    horn.rate = drum.rate = rate;
    drum.hardstop = 8;
    drum.brakeSpeed = 100;
    preamp.prepare(rate);
    // Spacing between reflections in samples, normalized for 22.1k.
    const double hornAt[6] = {12, 18, 53, 50, 106, 116}, drumAt[6] = {36, 39, 79, 86, 123, 116};
    for (int i = 0; i < 6; ++i) {
      hornSpacing[i] = float(hornAt[i] * rate / 22100 + 1);
      drumSpacing[i] = float(drumAt[i] * rate / 22100 + 1);
    }
  }

  void setParam(int id, double value) { v[id] = value; }

  void paramsChanged() {
    static constexpr int order[3] = {1, 0, 2};  // slow, stop, fast to stop, slow, fast
    const int both = order[int(v[P::speed])];
    const auto rpm = [&](int own, double slow, double fast) {
      const int s = own == 0 ? both : own - 1;
      return s == 0 ? 0.0 : s == 1 ? slow : fast;
    };
    horn.setTarget(rpm(int(v[P::hornMotor]), v[P::hornSlow], v[P::hornFast]));
    drum.setTarget(rpm(int(v[P::drumMotor]), v[P::drumSlow], v[P::drumFast]));
    horn.accelerate = 0.001 * v[P::hornAccel];
    horn.decelerate = 0.001 * v[P::hornDecel];
    drum.accelerate = 0.001 * v[P::drumAccel];
    drum.decelerate = 0.001 * v[P::drumDecel];
    horn.brake = v[P::hornBrake] > 0;
    drum.brake = v[P::drumBrake] > 0;
    horn.place = wrap(1.25 - v[P::hornBrake] / 360);
    drum.place = wrap(0.75 + v[P::drumBrake] / 360);

    hornA.want(v[P::aType], v[P::aFreq], v[P::aQ], v[P::aGain]);
    hornB.want(v[P::bType], v[P::bFreq], v[P::bQ], v[P::bGain]);
    drumFilter.want(v[P::dType], v[P::dFreq], v[P::dQ], v[P::dGain]);

    const double samples = rate / 100 / 340;  // a centimetre, at the speed of sound
    wanted[HornRadius] = float(v[P::hornRadius] * samples);
    wanted[DrumRadius] = float(v[P::drumRadius] * samples);
    wanted[MicDistance] = float(v[P::micDist] * samples);
    wanted[HornX] = float(v[P::hornX] * samples);
    wanted[HornZ] = float(v[P::hornZ] * samples);
    wanted[MicAngle] = float(0.25 * (1 - v[P::micAngle] / 180));

    const double hornLevel = 0.7 * gainOf(v[P::hornLevel], -48), drumLevel = gainOf(v[P::drumLevel], -48);
    const double wet = gainOf(v[P::output], -200) * v[P::mix], dry = gainOf(v[P::output], -200) * (1 - v[P::mix]);
    wanted[Leak] = float(gainOf(v[P::leak], -60));
    mics(HornLL, 0.01 * v[P::hornMics], hornLevel * wet);
    mics(DrumLL, 0.01 * v[P::drumMics], drumLevel * wet);
    wanted[Dry] = float(dry);

    Preamp::Settings s;
    s.inputGain = std::pow(10.0, 0.05 * v[P::drive]);
    s.outputGain = std::pow(10.0, 0.05 * v[P::driveLevel]);
    s.bias = 0.7 * v[P::driveBias] * v[P::driveBias];
    s.sagToBias = 0.05 * v[P::driveSag];
    s.global = v[P::driveFeedback];
    // One control for the bass before and after the curve (ctl_biased_fat).
    const double c = v[P::driveBass], lo = 0.5821, hi = 0.999;
    s.before = c < 0.25 ? lo : c < 0.5 ? lo + (hi - lo) * (4 * c - 1) : hi;
    s.after = c < 0.25 ? hi + (lo - hi) * 4 * c : c < 0.5 ? lo : lo + (hi - lo) * (2 * c - 1);
    preamp.set(s);
  }

  void process(const float* const* input, float* const* output, int n) {
    for (int i = 0; i < n;) {
      if (left == 0) {
        update();
        left = kChunk;
      }
      const int m = std::min(left, n - i);
      run(input[0] + i, input[1] + i, output[0] + i, output[1] + i, m);
      left -= m;
      i += m;
    }
  }

  void reset() {
    for (auto* b : {&hornLeft, &hornRight, &drumLeft, &drumRight}) std::fill(std::begin(*b), std::end(*b), 0.f);
    for (auto* h : {&past0, &past1, &past2}) std::fill(std::begin(*h), std::end(*h), 0.f);
    std::fill(std::begin(z), std::end(z), 0.f);
    hornA.clear();
    hornB.clear();
    drumFilter.clear();
    horn.settle();
    drum.settle();
    std::copy(wanted, wanted + Glides, smooth);
    std::copy(wanted, wanted + Glides, now);
    std::fill(step, step + Glides, 0.f);
    driven = v[P::driveOn] >= 0.5 ? 1.f : 0.f;
    preamp.clear();
    left = write = past = 0;
  }

  /// Angles are turns clockwise from the front, seen from above.
  void meters(float* m) const {
    m[P::meter_hornAngle] = float(wrap(1.25 - horn.angle));
    m[P::meter_drumAngle] = float(wrap(drum.angle + 0.25));
    m[P::meter_hornRpm] = float(horn.speed * 60 * rate);
    m[P::meter_drumRpm] = float(drum.speed * 60 * rate);
  }

 private:
  // What moves smoothly. The four gains of a rotor are from its left and right
  // microphone to the left output, then to the right.
  enum { HornRadius, DrumRadius, MicDistance, HornX, HornZ, MicAngle, Leak, HornLL, HornLR, HornRL, HornRR, DrumLL, DrumLR, DrumRL, DrumRR, Dry, Glides };

  void mics(int first, double width, double level) {
    const double right = std::max(0.0, width), left_ = std::max(0.0, -width);
    wanted[first] = float(level * std::sqrt(1 - right));
    wanted[first + 1] = float(level * std::sqrt(right));
    wanted[first + 2] = float(level * std::sqrt(left_));
    wanted[first + 3] = float(level * std::sqrt(1 - left_));
  }

  void update() {
    horn.update();
    drum.update();
    hornA.update();
    hornB.update();
    drumFilter.update();
    const float fast = float(2000 / rate), slow = float(500 / rate);
    for (int i = 0; i < Glides; ++i) {
      now[i] = smooth[i];
      smooth[i] += (i <= MicAngle ? slow : fast) * (wanted[i] - smooth[i]);
      if (std::fabs(wanted[i] - smooth[i]) < 1e-5f) smooth[i] = wanted[i];
      step[i] = (smooth[i] - now[i]) / kChunk;
    }
    for (float& x : z) x = flush(x);
    preamp.tidy();
  }

  /// A sample into a delay line at a place between two samples.
  void put(float* line, float delay, float x) {
    const float t = delay + float(write), r = std::floor(t), q = x * (t - r);
    const int n = int(r);
    line[n & kBufferMask] += x - q;
    line[(n + 1) & kBufferMask] += q;
  }

  /// From a point on a rotor to a microphone, in samples. The right one's
  /// angles run the other way.
  float distance(float at, bool right, float radius, float x, float z0) const {
    const int i = int(at);
    const float f = at - float(i);
    const float c = lookup(i + right, f), s = lookup(i + right - kAngles / 4, f);
    const float a = now[MicDistance] - radius * c, b = z0 + radius * (right ? -s : s);
    return std::sqrt(a * a + b * b) + (right ? -x : x);
  }
  float lookup(int i, float f) const {
    const float a = cosine[i & kAngleMask];
    return a + f * (cosine[(i + 1) & kAngleMask] - a);
  }

  void hornMotion(int p, float* line, bool right, const float* history, float x, float angle) {
    static constexpr int phase[6] = {0, kAngles / 2, kAngles * 2 / 6, kAngles * 5 / 6, kAngles / 6, kAngles * 4 / 6};
    const float at = angle * kAngles + phase[p];
    // Upstream's bbw is bfw backwards; the left primary and what follows it use that.
    const int k = int(at + 0.5f) & kAngleMask;
    const float* b = colours[right ? k : kAngleMask - k].b;
    const float y = b[0] * x + b[1] * history[past & 7] + b[2] * history[(past + 1) & 7] + b[3] * history[(past + 2) & 7] + b[4] * history[(past + 3) & 7];
    put(line, hornSpacing[p] + now[HornRadius] + distance(at, right, now[HornRadius], now[HornX], now[HornZ]), y);
  }

  void drumMotion(int p, float* line, bool right, float x) {
    static constexpr int phase[6] = {0, kAngles / 2, kAngles * 2 / 6, kAngles * 5 / 6, kAngles / 6, kAngles * 4 / 6};
    put(line, drumSpacing[p] + now[DrumRadius] + distance(float(drum.angle) * kAngles + phase[p], right, now[DrumRadius], 0, 0), x);
  }

  /// This is just a bum filter to take some high-end off.
  float dull(float x, int i) {
    const float y = 0.4f * x + 0.4f * z[i];
    z[i] = x;
    return y;
  }

  void run(const float* inL, const float* inR, float* outL, float* outR, int n) {
    const bool drive = v[P::driveOn] >= 0.5;
    const float driveStep = float(1 / (0.01 * rate));
    for (int i = 0; i < n; ++i) {
      for (int g = 0; g < Glides; ++g) now[g] += step[g];
      hornA.advance();
      hornB.advance();
      drumFilter.advance();

      const float dryL = inL[i], dryR = inR[i];
      float input = 0.5f * (dryL + dryR);
      if (drive || driven > 0) {
        if (driven == 0) preamp.clear();
        driven = drive ? std::min(1.f, driven + driveStep) : std::max(0.f, driven - driveStep);
        input += driven * (preamp.process(input) - input);
      }

      float x = hornB.run(0, hornA.run(0, input));
      const float leak = now[Leak] * x;

      const float toLeft = float(horn.angle) + 1.f - now[MicAngle], toRight = float(horn.angle) + now[MicAngle];
      const int before = (past - 1) & 7;
      hornMotion(0, hornLeft, false, past0, x, toLeft);
      hornMotion(1, hornRight, true, past0, x, toRight);
      past0[before] = x;
      x = dull(x, 0);
      hornMotion(2, hornLeft, true, past1, x, toLeft);
      hornMotion(3, hornRight, false, past1, x, toRight);
      past1[before] = x;
      x = dull(x, 1);
      hornMotion(4, hornLeft, false, past2, x, toLeft);
      hornMotion(5, hornRight, true, past2, x, toRight);
      past2[before] = x;
      past = before;

      x = input;
      drumMotion(0, drumLeft, false, x);
      drumMotion(1, drumRight, true, x);
      x = dull(x, 2);
      drumMotion(2, drumLeft, true, x);
      drumMotion(3, drumRight, false, x);
      x = dull(x, 3);
      drumMotion(4, drumLeft, false, x);
      drumMotion(5, drumRight, true, x);

      const float hl = hornLeft[write] + leak, hr = hornRight[write] + leak;
      const float dl = drumFilter.run(0, drumLeft[write]), dr = drumFilter.run(1, drumRight[write]);
      hornLeft[write] = hornRight[write] = drumLeft[write] = drumRight[write] = 0;
      outL[i] = hl * now[HornLL] + hr * now[HornLR] + dl * now[DrumLL] + dr * now[DrumLR] + now[Dry] * dryL;
      outR[i] = hl * now[HornRL] + hr * now[HornRR] + dl * now[DrumRL] + dr * now[DrumRR] + now[Dry] * dryR;

      write = (write + 1) & kBufferMask;
      horn.turn();
      drum.turn();
    }
  }

  double rate;
  double v[P::count] = {};
  Motor horn, drum;
  Filter hornA, hornB, drumFilter;
  Preamp preamp;
  float driven = 0;
  float wanted[Glides] = {}, smooth[Glides] = {}, now[Glides] = {}, step[Glides] = {};
  float hornSpacing[6], drumSpacing[6];
  float z[4] = {}, past0[8] = {}, past1[8] = {}, past2[8] = {};
  int left = 0, write = 0, past = 0;
  float hornLeft[kBuffer] = {}, hornRight[kBuffer] = {}, drumLeft[kBuffer] = {}, drumRight[kBuffer] = {};
  float cosine[kAngles];
  Colour colours[kAngles];
};
}  // namespace rotary

FX_EXPORT(rotary::Rotary);
