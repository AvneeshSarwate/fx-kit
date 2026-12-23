// Made by generate/make.mjs.
#pragma once
#include "dsp/ToTape9.hpp"
#include "dsp/ToTape6.hpp"
#include "dsp/TapeHack2.hpp"
#include "dsp/IronOxide5.hpp"
#include "dsp/Dubly3.hpp"
#include "dsp/Density3.hpp"
#include "dsp/Tube2.hpp"
#include "dsp/Spiral2.hpp"
#include "dsp/Weave.hpp"
#include "dsp/Mackity.hpp"
#include "dsp/Creature.hpp"
#include "dsp/Inflamer.hpp"
#include "dsp/SingleEndedTriode.hpp"
#include "dsp/Distortion.hpp"
#include "dsp/Hypersoft.hpp"
#include "dsp/HardVacuum.hpp"
#include "dsp/OneCornerClip.hpp"
#include "dsp/ChannelX.hpp"
#include "dsp/BussColors4.hpp"
#include "dsp/Desk4.hpp"
#include "dsp/Focus.hpp"
#include "dsp/Pressure6.hpp"
#include "dsp/ButterComp2.hpp"
#include "dsp/BeziComp.hpp"
#include "dsp/Pop3.hpp"
#include "dsp/Point.hpp"
#include "dsp/Gatelope.hpp"
#include "dsp/SmoothEQ3.hpp"
#include "dsp/Parametric.hpp"
#include "dsp/ToneSlant.hpp"
#include "dsp/Air4.hpp"
#include "dsp/Capacitor2.hpp"
#include "dsp/YLowpass.hpp"
#include "dsp/DeBess.hpp"
#include "dsp/DubSub2.hpp"
#include "dsp/DeRez5.hpp"
#include "dsp/Pockey2.hpp"
#include "dsp/DeBez.hpp"
#include "dsp/CrunchyGrooveWear.hpp"
#include "dsp/ToVinyl4.hpp"
#include "dsp/ClearCoat.hpp"
#include "dsp/VerbTiny.hpp"
#include "dsp/StarChild2.hpp"
#include "dsp/Melt.hpp"

#define AIRWINDOWS_ALL(X) \
  X(ToTape9) \
  X(ToTape6) \
  X(TapeHack2) \
  X(IronOxide5) \
  X(Dubly3) \
  X(Density3) \
  X(Tube2) \
  X(Spiral2) \
  X(Weave) \
  X(Mackity) \
  X(Creature) \
  X(Inflamer) \
  X(SingleEndedTriode) \
  X(Distortion) \
  X(Hypersoft) \
  X(HardVacuum) \
  X(OneCornerClip) \
  X(ChannelX) \
  X(BussColors4) \
  X(Desk4) \
  X(Focus) \
  X(Pressure6) \
  X(ButterComp2) \
  X(BeziComp) \
  X(Pop3) \
  X(Point) \
  X(Gatelope) \
  X(SmoothEQ3) \
  X(Parametric) \
  X(ToneSlant) \
  X(Air4) \
  X(Capacitor2) \
  X(YLowpass) \
  X(DeBess) \
  X(DubSub2) \
  X(DeRez5) \
  X(Pockey2) \
  X(DeBez) \
  X(CrunchyGrooveWear) \
  X(ToVinyl4) \
  X(ClearCoat) \
  X(VerbTiny) \
  X(StarChild2) \
  X(Melt)

namespace airwindows {
constexpr int kAlgorithms = 44;
constexpr int kParameters[kAlgorithms] = {9, 6, 3, 7, 4, 4, 2, 5, 3, 2, 3, 3, 4, 4, 4, 5, 5, 3, 4, 6, 5, 2, 3, 3, 8, 3, 5, 3, 10, 2, 4, 4, 6, 5, 3, 6, 3, 3, 2, 4, 2, 5, 3, 4};
/// A bit for each parameter that moves in steps, and so is not smoothed.
constexpr int kStepped[kAlgorithms] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 2, 0, 0, 0, 1, 1, 0, 4, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 16, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0};
}
