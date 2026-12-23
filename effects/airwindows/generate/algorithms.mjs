// The algorithms this port offers, by hand: what they are and how their knobs
// are labelled. make.mjs takes the rest (values, texts, code) from the
// sources. Saved patches hold an algorithm by its place here: add at the end
// of the list, and give `category` its place in the menu.
//
// params: [name, help, { unit, def, names, mid }] in the order of the source;
// `def` only where the source's own default is a mistake for a first sound,
// `mid` where 0.5 does nothing and the sides are opposites.
const wet = ["Dry/Wet"];
const invWet = ["Inv/Wet", "0.50 is dry, 1.00 the effect; below 0.50 the effect is subtracted from the dry sound", { mid: true }];
const out = ["Output"];
const input = ["Input", "how hard the sound is pushed into it"];

export const CATEGORIES = ["Tape", "Saturation", "Distortion", "Desk", "Dynamics", "EQ & Filter", "Lo-Fi", "Ambience"];

export const ALGORITHMS = [
  { id: "ToTape9", category: "Tape", line: "The newest tape: brightness compression, flutter, bias, head bump, and a loud, deep output clip.",
    params: [input, ["Tilt", "brighter or darker, through the balance of encoding and decoding", { mid: true }], ["Shape", "from old-school and sonorous to a chilled, big-studio sound", { mid: true }],
      ["Flutter", "how far the speed wavers"], ["Flutter Speed"], ["Bias", "0.50 is well set; under-biased splatters, over-biased softens the highs"],
      ["Head Bump", "resonant lows of the playback head"], ["Bump Freq"], ["Output", "0.50 just touches the final clipper; more drives it"]] },
  { id: "ToTape6", category: "Tape", line: "Warm, forgiving tape with a deep head bump and gentle flutter.",
    params: [input, ["Soften", "rounds off digital highs"], ["Head Bump", "very deep lows; careful above the middle"], ["Flutter", "a slight wavering of speed"], out, wet] },
  { id: "TapeHack2", category: "Tape", line: "Tape compression as one curve, with highs that soften the harder they are hit.", params: [input, out, wet] },
  { id: "IronOxide5", category: "Tape", line: "Old-school coloured tape: separate speeds for highs and lows make it a drivable band.",
    params: [["Input"], ["Tape High", "tape speed for the highs: slower is darker"], ["Tape Low", "tape speed for the lows: faster is thinner"], ["Flutter"],
      ["Noise", "a noise that blurs fast changes"], ["Output"], ["Inv/Wet", "0 is dry; below 0 the driven band is taken out of the dry sound, leaving punch"]] },
  { id: "Dubly3", category: "Tape", line: "Noise-reduction encode and decode as a gloss: silky compressed highs.",
    params: [input, ["Tilt", "more encoding (bright) or more decoding (dark)", { mid: true }], ["Shape", "moves the range it works on"], out] },

  { id: "Density3", category: "Saturation", line: "Smooth sine saturation that can spare the bass; below 0 it thins and gates instead.",
    params: [["Density", "0 is clean, up to 4 fattens and distorts; below 0 quiet parts dry up", { def: 0.2 }], ["Highpass", "keeps lows out of the saturation"], out, wet] },
  { id: "Tube2", category: "Saturation", line: "Tube warmth and size, topping out cleanly at full level.", params: [["Input", "0.50 is about level"], ["Tube", "how much tube"]] },
  { id: "Spiral2", category: "Saturation", line: "Lean, clear saturation that leaves quiet sound untouched, with presence.",
    params: [input, ["Highpass"], ["Presence", "brings out the attack of the saturation"], out, wet] },
  { id: "Weave", category: "Saturation", line: "A full but not tubby overdrive, with brittle highs held back.", params: [input, ["Smooth", "holds back the very highest frequencies"], out] },
  { id: "Mackity", category: "Saturation", line: "The spongy, roaring overload of a cheap little mixer's input.", params: [["In Trim", "turn it up to overload it"], ["Out Pad"]] },
  { id: "Creature", category: "Saturation", line: "Stacked slew saturators: roars with enormous bass, neither filter nor distortion.",
    params: [["Drive"], ["Depth", "how many stages are stacked"], invWet] },
  { id: "Inflamer", category: "Saturation", line: "Loudness and presence from two simple curves, without compression.",
    params: [["Drive", "moves in steps of exact halvings"], ["Curve", "between second-harmonic fullness and clean loudness"], ["Effect", "dry to wet"]] },
  { id: "SingleEndedTriode", category: "Saturation", line: "Asymmetric triode sweetness, and the crossover dirt of class AB and B.",
    params: [["Triode", "second harmonic; a little goes far"], ["Class AB", "soft crossover distortion: grit on quiet sound"], ["Class B", "hard crossover distortion: quiet sound cuts out"], ["Dry/Wet", undefined, { def: 1 }]] },

  { id: "Distortion", category: "Distortion", line: "Dark, analog-like distortion with five characters.", params: [["Input"], ["Mode"], ["Output"], wet] },
  { id: "Hypersoft", category: "Distortion", line: "Folded soft clipping: grunge that grows from subtle texture to a dirt factory.",
    params: [input, ["Depth", "how many folds"], ["Bright"], out] },
  { id: "HardVacuum", category: "Distortion", line: "Tube-like drive with even harmonics and searing, slanted tops.",
    params: [["Drive"], ["Warmth", "second harmonic; extreme when high"], ["Aura", "sparkle and hot overtones that follow the slope of the wave"], out, wet] },
  { id: "OneCornerClip", category: "Distortion", line: "A big, dirty clipper that keeps the tonal balance of what is smashed into it.",
    params: [["Input", undefined, { unit: "dB" }], ["Pos Thresh", "where the upper half clips", { unit: "dB" }], ["Neg Thresh", "where the lower half clips", { unit: "dB" }],
      ["Voicing", "how gradually it meets the ceiling: low is bassier, high is sharper"], wet] },

  { id: "ChannelX", category: "Desk", line: "One mixer channel: five colours of highpass and speed, with a drive from subtle to thick.",
    params: [["Type", "the first three are large desks, the last two small ones, slower and duller", { names: ["Classic", "Punchy", "Open", "Small", "Budget"] }], ["Drive", "100 % is lean saturation, 200 % thick"], out] },
  { id: "BussColors4", category: "Desk", line: "Eight sampled bus colours, sagging and shifting with level.", params: [["Colour"], ["Input"], ["Output"], wet] },
  { id: "Desk4", category: "Desk", line: "Soft, rich analog dirt with choked treble and a sagging power supply.",
    params: [["Overdrive"], ["Treble Choke", "conditions the highs; breaks up when high"], ["Power Sag", "loud sound starves itself"], ["Sag Freq", "higher reaches lower, slower sag"], ["Output"], wet] },
  { id: "Focus", category: "Desk", line: "Drives only the midrange the ear hears best, leaving lows and highs clean.",
    params: [["Boost", "drive of the mids"], ["Focus", "from a broad overdrive to a narrow band of mids"], ["Mode"], ["Output", "level of the driven mids"], wet] },

  { id: "Pressure6", category: "Dynamics", line: "Springy glue compression that lets attacks leap forward.", params: [["Compress"], ["Ratio", "how much of it"]] },
  { id: "ButterComp2", category: "Dynamics", line: "The gentlest glue: each half of the wave is compressed by itself.", params: [["Compress"], out, wet] },
  { id: "BeziComp", category: "Dynamics", line: "A curve instead of attack and release: from clean levelling to wild pumping that ducks to silence.",
    params: [["Compress", "too much turns loud sound into silence"], ["Speed", "low follows slowly, high reaches into the audio"], wet] },
  { id: "Pop3", category: "Dynamics", line: "Compressor and gate, each with its own threshold and speeds.",
    params: [["Threshold", "of the compressor: turn it down to squeeze"], ["Ratio", "dry to compressed"], ["Attack"], ["Release"],
      ["Gate", "threshold of the gate, which hears the uncompressed sound"], ["Gate Ratio", "dry to gated"], ["Sustain", "how long the gate holds on"], ["Gate Release"]] },
  { id: "Point", category: "Dynamics", line: "An explosive transient shaper: rounds or spikes attacks. Extremes get very loud.",
    params: [["Input"], ["Point", "below 0 softens attacks and lifts the rest, above 0 spikes them"], ["Speed", "0.14 to 0.30 suits drums"]] },
  { id: "Gatelope", category: "Dynamics", line: "A gate that closes like two filters, so lows or highs may ring on.",
    params: [["Threshold"], ["Treble Sust", "how long the highs last"], ["Bass Sust", "how long the lows last"], ["Attack"], wet] },

  { id: "SmoothEQ3", category: "EQ & Filter", line: "Three bands that always sound natural.", params: [["High", "0.50 is flat", { mid: true }], ["Mid", "0.50 is flat", { mid: true }], ["Bass", "0.50 is flat", { mid: true }]] },
  { id: "Parametric", category: "EQ & Filter", line: "Three sweepable bands with a big-desk feel.",
    params: [["Treble Freq"], ["Treble", "0.50 is flat", { mid: true }], ["Treble Reso", "left is narrower"], ["High Mid Freq"], ["High Mid", "0.50 is flat", { mid: true }], ["High Mid Reso", "left is narrower"], ["Low Mid Freq", "reaches into the bass"], ["Low Mid", "0.50 is flat", { mid: true }], ["Low Mid Reso", "left is narrower"], wet] },
  { id: "ToneSlant", category: "EQ & Filter", line: "A tilt so gentle that it does not sound like EQ.",
    params: [["Corner", "samples averaged: more reaches lower"], ["Highs", "cut to the left, boost to the right", { def: 0.5 }]] },
  { id: "Air4", category: "EQ & Filter", line: "Lifts only the airiest highs, and can hold them back when they spike.",
    params: [["Air", "the glitter alone; 0.50 is flat", { mid: true }], ["Ground", "all the rest; 0.50 is flat", { mid: true }], ["Dark Filter", "lower holds fast highs back more"], ["Dark Ratio", "how much of the limiting is used"]] },
  { id: "Capacitor2", category: "EQ & Filter", line: "Lowpass and highpass whose cutoffs shift with the signal, for lively, coloured transients.",
    params: [["Lowpass"], ["Highpass"], ["Nonlinear", "how far the signal moves the cutoffs"], wet] },
  { id: "YLowpass", category: "EQ & Filter", line: "A resonant lowpass from warm synth to glitching circuit.",
    params: [["Gain"], ["Freq"], ["Resonance"], ["Reso Edge", "0.10 is normal; less is warmer, more is aggressive and glitchy"], out, wet] },
  { id: "DeBess", category: "EQ & Filter", line: "A de-esser that touches nothing but the ess.",
    params: [["Intensity"], ["Sharpness", "how strictly it tells an ess from other highs"], ["Depth", "the most it takes away"], ["Filter", "how dark an ess becomes"], ["Listen", "the voice, or only what is taken away", { names: ["Voice", "Ess"] }]] },
  { id: "DubSub2", category: "EQ & Filter", line: "The resonant low end of a tape head by itself: weight with a notch above it.",
    params: [["Head Bump"], ["Bump Freq"], wet] },

  { id: "DeRez5", category: "Lo-Fi", line: "Sample-rate crushing that bends from smooth curves to hard squares.",
    params: [["Rate", "lower is a lower sample rate"], ["Trim", "lets turns in the sound break the steady rate: grungier, less pitched"], ["Square", "from sloping lines to flat steps"], ["Bright", "lower rounds the corners"], ["Bass Filter", "takes lows out"], out] },
  { id: "Pockey2", category: "Lo-Fi", line: "Dusty sampler grit from 4 to 16 companded bits.", params: [["Rate Crush"], ["Bits", undefined, { unit: "bit" }], wet] },
  { id: "DeBez", category: "Lo-Fi", line: "Curved undersampling and bit crushing with overtones of its own.",
    params: [["Rate Crush", "0.50 is off; right rings with an overtone, left snaps to whole steps like an old sampler", { mid: true }], ["Bit Crush", "0.50 is off; right squashes the noise up, left gates it", { mid: true }], invWet] },
  { id: "CrunchyGrooveWear", category: "Lo-Fi", line: "A stylus with inertia: worn grooves with distorted zing on top.",
    params: [["Wear", "how heavy the stylus is"], ["Apply", "adds up to four stages; keenest at each quarter"]] },
  { id: "ToVinyl4", category: "Lo-Fi", line: "Cut to a record: tightened bass, limited highs, a little groove wear.",
    params: [["Mid Highpass"], ["Side Highpass", "makes the lows mono"], ["High Limit", "zaps highs a cutting head could not follow"], ["Groove Wear"]] },

  { id: "ClearCoat", category: "Ambience", line: "Seventeen small bright rooms that stay close to the sound.", params: [["Room"], wet] },
  { id: "VerbTiny", category: "Ambience", line: "The naive hiss of an early digital reverb, to merge with a sound rather than place it.",
    params: [["Sustain"], ["Rate", "lower is a lower sample rate"], ["Filter", "lower is darker"], ["Wider", "from narrow to split wide"], wet] },
  { id: "StarChild2", category: "Ambience", line: "Sputtering prime-number echoes: strange rooms and stretched textures.",
    params: [["Sustain"], ["Grain", "how far apart the echoes are"], wet] },
  { id: "Melt", category: "Ambience", line: "Wobbling, smeared taps between chorus and blur.", params: [["Depth"], ["Range"], out, wet] },
];
