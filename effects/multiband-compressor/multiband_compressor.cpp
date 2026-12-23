// The sound of Multiband Ravager 0.14, translated by hand from
// ../../upstream/saike-jsfx/Ravager/Ravager_MB.jsfx, with the script's names:
//
//   Copyright (c) 2022 Joep Vanlier. MIT License (../../upstream/saike-jsfx/LICENSE)
//
// Compressor after Giannoulis et al, "Digital Dynamic Range Compressor Design -
// A Tutorial and Analysis". Different from the script: see README.md.
#include <algorithm>
#include "fx_api.hpp"

namespace {
using namespace fx;

constexpr double kDb = 0.11512925464970228420089957273422;
constexpr double kPi = 3.14159265358979323846;
constexpr int maxCuts = 4, Slice = 16;
constexpr double eps = 0.000000000001;
constexpr double Ceiling = 8;  // +18 dBFS

struct Compressor {
  double yL = 0, ya = 0;

  static double calcGain(double xG, double thresh, double iratio, double bidi) {
    const double diff = xG - thresh;
    // Above the threshold the script has xG - diff * iratio * bidi, which turns down less the higher the ratio.
    return xG < thresh ? thresh + diff * iratio : xG - diff * (1 - iratio) * bidi;
  }

  /// The gain to take away, in dB (below 0: to add). The attack is instant.
  double compressor_gain(double x, double thresh, double iratio, double bidi, double rt) {
    const double xG = 20 * std::log10(std::fabs(x) + eps);
    const double xL = xG - calcGain(xG, thresh, iratio, bidi);
    if (xL > yL) {
      yL = xL;
    } else {
      ya = std::max(xL, rt * ya + (1.0 - rt) * xL);
      yL = ya;
    }
    return yL;
  }
};

/// Very flat 6-pole Butterworth high-pass, a cascade of Cytomic's SVF.
struct HP6 {
  double g = 0, a1[3] = {}, a2[3] = {}, ic[6] = {};
  static constexpr double k[3] = {1.93185165257814, 1.41421356474619, 0.517638090205042};

  void init_HP6(double freq) {
    g = std::tan(kPi * freq);
    for (int i = 0; i < 3; ++i) {
      a1[i] = 1 / (1 + g * (g + k[i]));
      a2[i] = g * a1[i];
    }
  }

  double eval_HP6(double hp) {
    for (int i = 0; i < 3; ++i) {
      double &ic1eq = ic[2 * i], &ic2eq = ic[2 * i + 1];
      const double v1 = a1[i] * ic1eq + a2[i] * (hp - ic2eq);
      const double v2 = ic2eq + g * v1;
      ic1eq = 2 * v1 - ic1eq;
      ic2eq = 2 * v2 - ic2eq;
      hp = hp - k[i] * v1 - v2;
    }
    return hp;
  }
};

/// Linkwitz-Riley crossover: two bands that add up to an allpass.
struct LR2 {
  double k = std::sqrt(2.0), a1 = 0, a2 = 0, a3 = 0;

  void init_LR2(double omega) {
    const double ct = std::cos(omega), st = std::sin(omega);
    const double div = 1.0 / (1.0 + k * st * ct);
    a1 = ct * ct * div;
    a2 = st * ct * div;
    a3 = st * st * div;
  }
};

struct Svf {
  double ic1eq = 0, ic2eq = 0, v1 = 0, v2 = 0;
  void eval(const LR2& c, double v0) {
    const double v3 = v0 - ic2eq;
    v1 = c.a1 * ic1eq + c.a2 * v3;
    v2 = ic2eq + c.a2 * ic1eq + c.a3 * v3;
    ic1eq = 2 * v1 - ic1eq;
    ic2eq = 2 * v2 - ic2eq;
  }
  double eval_LRAP(const LR2& c, double v0) {
    eval(c, v0);
    return v0 - 2 * c.k * v1;
  }
  void tidy() { ic1eq = flush(ic1eq), ic2eq = flush(ic2eq); }
};

/// One channel's crossovers, and the allpasses that keep the bands in phase.
struct Splitter {
  Svf F[maxCuts], LP[maxCuts], AP[maxCuts][maxCuts];  // AP[band][cut]

  void splitBands(const LR2* c, int cuts, double s, double* in) {
    for (int i = 0; i < cuts; ++i) {
      F[i].eval(c[i], s);
      const double all = s - 2 * c[i].k * F[i].v1;
      LP[i].eval(c[i], F[i].v2);
      double lp = LP[i].v2;
      s = all - lp;
      for (int j = i + 1; j < cuts; ++j) lp = AP[i][j].eval_LRAP(c[j], lp);
      in[i] = lp;
    }
    in[cuts] = s;
  }

  void tidy() {
    for (int i = 0; i < maxCuts; ++i) {
      F[i].tidy();
      LP[i].tidy();
      for (Svf& a : AP[i]) a.tidy();
    }
  }
};

double clip(double x) { return std::max(-1.0, std::min(1.0, x)); }

/// Hard clipping with less aliasing (antiderivatives).
struct ClipAA {
  double xnm1 = 0, xnm2 = 0, F0_xnm1 = 0, F0_xnm2 = 0, F1_xnm1 = 0, F1_xnm2 = 0;
  static double F0_rect(double x) { return std::fabs(x) > 1 ? std::fabs(x) - 0.5 : 0.5 * x * x; }
  static double F1_rect(double x) { return std::fabs(x) > 1 ? std::copysign(0.5 * x * x - 1.0 / 6, x) : x * x * x / 3; }

  double clip_linear_aa(double xn) {
    const double F0_xn = F0_rect(xn), F1_xn = F1_rect(xn);
    const double diff1 = xn - xnm1, diff2 = xnm2 - xnm1, small = .002;
    const double term1 = std::fabs(diff1) > small ? (xn * (F0_xn - F0_xnm1) - (F1_xn - F1_xnm1)) / (diff1 * diff1) : .5 * clip((xn + 2 * xnm1) / 3);
    const double term2 = std::fabs(diff2) > small ? (xnm2 * (F0_xnm2 - F0_xnm1) - (F1_xnm2 - F1_xnm1)) / (diff2 * diff2) : .5 * clip((xnm2 + 2 * xnm1) / 3);
    F1_xnm2 = F1_xnm1;
    F1_xnm1 = F1_xn;
    F0_xnm2 = F0_xnm1;
    F0_xnm1 = F0_xn;
    xnm2 = xnm1;
    xnm1 = xn;
    return term1 + term2;
  }
};

class MultibandCompressor {
 public:
  explicit MultibandCompressor(double sampleRate) : srate(sampleRate) {
    for (HP6& h : dc) h.init_HP6(20 / srate);
    // All of the script's smoothing: 50 ms.
    for (Smooth* s : {&input_gain, &distortion_gain, &output_gain, &mix, &thresh, &iratio, &bidi}) s->setTime(srate, 0.05);
    for (int b = 0; b <= maxCuts; ++b) cDrive[b].setTime(srate, 0.05), heard[b].setTime(srate, 0.05);
    for (int i = 0; i < maxCuts; ++i) logFreq[i].setTime(srate, 0.02);
    gate_fall = std::pow(.999, 48000 / srate);
    gate_close = std::pow(.995, 48000 / srate);
    peakFall = float(std::exp(-1 / (0.2 * srate)));
    changeFall = std::exp(-1 / (0.15 * srate));
  }

  void setParam(int id, double value) { values[id] = value; }

  void paramsChanged() {
    const int newCuts = int(values[P::bands] + 0.5) - 1;
    if (newCuts != cuts) {
      cuts = newCuts;
      stale = true;
      resetFilters();
    }
    double least = 0;
    for (int i = 0; i < maxCuts; ++i) {
      least = std::max(least, values[P::freq1 + i]);
      logFreq[i].set(std::log(std::min(least, 0.45 * srate)));
    }
    bool solo = false;
    for (int b = 0; b <= cuts; ++b) solo |= band(P::solo1, b) > 0.5;
    for (int b = 0; b <= maxCuts; ++b) {
      const bool play = solo ? band(P::solo1, b) > 0.5 : band(P::mute1, b) < 0.5;
      cDrive[b].set(band(P::drive1, b) - (play ? 0 : 200));
      heard[b].set(play);
    }
    thresh.set(values[P::threshold]);
    iratio.set(1 / values[P::ratio]);
    bidi.set(values[P::bidirectional]);
    rt = std::exp(-1 / (.5 * .001 * values[P::release] * srate));
    input_gain.set(values[P::input]);
    distortion_gain.set(values[P::distortion]);
    output_gain.set(values[P::output]);
    mix.set(values[P::mix]);
    lbnd = values[P::gate] > -119.9 ? std::pow(10, values[P::gate] / 20) : 0;
  }

  void process(const float* const* in, float* const* out, int n) {
    const bool coupled = values[P::coupled] > 0.5, fixdc = values[P::dcFilter] > 0.5;
    const int output_squash = int(values[P::limit]);
    const double boost = values[P::maxBoost] > 119.9 ? 1000 : values[P::maxBoost];
    for (int i = 0; i < n; ++i) {
      if (countdown == 0) control();
      --countdown;

      double spl[2] = {in[0][i], in[1][i]}, dry[2] = {}, wet[2] = {};
      gate = std::max(std::max(std::fabs(spl[0]), std::fabs(spl[1])), gate_fall * gate);
      for (int c = 0; c < 2; ++c) split[c].splitBands(cut, cuts, spl[c] * g_factor, bandIn[c]);

      for (int b = 0; b <= cuts; ++b) {
        const double drive = cDrive[b].next(), l = bandIn[0][b], r = bandIn[1][b];
        const double on = heard[b].next();
        dry[0] += on * l;
        dry[1] += on * r;
        shown[b] = std::max(float(std::max(std::fabs(l), std::fabs(r))), shown[b] * peakFall);
        double state = 0;
        if (drive > -120) {
          double gainL, gainR;
          if (band(P::bypass1, b) > 0.5) {
            gainL = gainR = std::exp(kDb * drive);
          } else if (coupled) {
            state = std::max(-boost, comp[0][b].compressor_gain(std::max(std::fabs(l), std::fabs(r)), T, iR, B, rt));
            gainL = gainR = std::exp(kDb * (drive - state));
          } else {
            const double sl = std::max(-boost, comp[0][b].compressor_gain(l, T, iR, B, rt));
            const double sr = std::max(-boost, comp[1][b].compressor_gain(r, T, iR, B, rt));
            gainL = std::exp(kDb * (drive - sl));
            gainR = std::exp(kDb * (drive - sr));
            state = 0.5 * (sl + sr);
          }
          wet[0] += gainL * l;
          wet[1] += gainR * r;
        }
        // Shown: the gain at the wave's peaks. Between them it rises, as in the script.
        change[b] = std::min(-state, -state + (change[b] + state) * changeFall);
      }

      gate_level = gate < lbnd ? gate_level * gate_close : 1;
      const double w = mix.next();
      for (int c = 0; c < 2; ++c) {
        double x = wet[c];
        if (fixdc) x = dc[c].eval_HP6(x);
        x *= gdist_factor;
        if (output_squash == 1) x = clip(x);
        else if (output_squash == 2) x = std::tanh(x);
        else if (output_squash == 3) x = aa[c].clip_linear_aa(x);
        x *= gate_level * gout_factor;
        out[c][i] = float(std::max(-Ceiling, std::min(Ceiling, w * x + (1 - w) * dry[c])));
        peak[c] = std::max(std::fabs(in[c][i]), peak[c] * peakFall);
        peak[2 + c] = std::max(std::fabs(out[c][i]), peak[2 + c] * peakFall);
      }
    }
    for (Splitter& s : split) s.tidy();
    for (HP6& h : dc) for (double& x : h.ic) x = flush(x);
    for (auto& side : comp) for (Compressor& c : side) c.ya = flush(c.ya), c.yL = flush(c.yL);
    for (float& x : shown) x = flush(x);
    for (float& x : peak) x = flush(x);
    gate = flush(gate);
    gate_level = flush(gate_level);
  }

  void meters(float* m) const {
    const auto dB = [](float x) { return 20 * std::log10(std::max(x, 1e-6f)); };
    for (int b = 0; b <= maxCuts; ++b) {
      m[P::meter_level1 + b] = b <= cuts ? dB(shown[b]) : -120;
      m[P::meter_change1 + b] = b <= cuts ? float(change[b]) : 0;
    }
    for (int c = 0; c < 4; ++c) m[P::meter_inL + c] = dB(peak[c]);
  }

  void reset() {
    resetFilters();
    for (auto& side : comp) for (Compressor& c : side) c = {};
    for (HP6& h : dc) for (double& x : h.ic) x = 0;
    for (ClipAA& a : aa) a = {};
    for (Smooth* s : {&input_gain, &distortion_gain, &output_gain, &mix, &thresh, &iratio, &bidi}) s->jump(s->target());
    for (Smooth& s : cDrive) s.jump(s.target());
    for (Smooth& s : heard) s.jump(s.target());
    for (Smooth& s : logFreq) s.jump(s.target());
    for (float& x : shown) x = 0;
    for (float& x : peak) x = 0;
    for (double& x : change) x = 0;
    gate = 0;
    gate_level = 1;
    countdown = 0;
    stale = true;
  }

 private:
  double band(int first, int b) const { return values[first + b]; }

  void resetFilters() { split[0] = split[1] = {}; }

  /// What moves slowly, every 16 samples.
  void control() {
    countdown = Slice;
    g_factor = std::exp(kDb * input_gain.skip(Slice));
    gdist_factor = std::exp(kDb * distortion_gain.skip(Slice));
    gout_factor = std::exp(kDb * output_gain.skip(Slice));
    T = thresh.skip(Slice);
    iR = iratio.skip(Slice);
    B = bidi.skip(Slice);
    for (int i = 0; i < cuts; ++i) {
      if (!stale && std::fabs(logFreq[i].target() - logFreq[i].value()) < 1e-6) continue;
      cut[i].init_LR2(kPi * std::exp(logFreq[i].skip(Slice)) / srate);
    }
    stale = false;
  }

  double srate;
  double values[P::count] = {};
  int cuts = -1, countdown = 0;
  bool stale = true;  // the crossovers' coefficients
  Smooth input_gain, distortion_gain, output_gain, mix, thresh, iratio, bidi, cDrive[maxCuts + 1], heard[maxCuts + 1], logFreq[maxCuts];
  double g_factor = 1, gdist_factor = 1, gout_factor = 1, T = 0, iR = 1, B = 0, rt = 0;
  LR2 cut[maxCuts];
  Splitter split[2];
  Compressor comp[2][maxCuts + 1];
  HP6 dc[2];
  ClipAA aa[2];
  double bandIn[2][maxCuts + 1] = {};
  double gate = 0, gate_level = 1, gate_fall = 0, gate_close = 0, lbnd = 0;
  float shown[maxCuts + 1] = {}, peak[4] = {}, peakFall = 0;
  double change[maxCuts + 1] = {}, changeFall = 0;
};
}  // namespace

FX_EXPORT(MultibandCompressor);
