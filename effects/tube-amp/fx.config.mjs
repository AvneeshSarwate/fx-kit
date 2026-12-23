export default {
  sources: ["tube_amp.cpp"],
  license: "../../upstream/guitarix/trunk/COPYING",
  upstream: "guitarix",
  // What the port was made from, and at which commit: compare these when updating.
  portedFrom: "c18479644306d148985196336f1c291bcfaac632",
  basedOn: ["trunk/src/faust", "trunk/src/LV2/gx_amp.lv2", "trunk/src/LV2/DSP/cab_data.cc", "trunk/src/gx_head/engine/tabels"],
  files: ["models.js", "curves.js"],
};
