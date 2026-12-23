export default {
  sources: ["vibe.cpp"],
  license: "../../upstream/guitarix/trunk/COPYING",
  upstream: "guitarix",
  // What the port was made from, and at which commit: compare these when updating.
  portedFrom: "c18479644306d148985196336f1c291bcfaac632",
  basedOn: ["trunk/src/plugins/vibe.cc", "trunk/src/faust/vibe_lfo_sine.dsp"],
};
