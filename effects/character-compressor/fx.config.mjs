export default {
  sources: ["character_compressor.cpp", "../../upstream/squeezer/Source/side_chain.cpp", "../../upstream/squeezer/Source/gain_stage_fet.cpp", "../../upstream/squeezer/Source/gain_stage_optical.cpp"],
  include: ["juce", "../../upstream/squeezer/Source"],
  license: "../../upstream/squeezer/LICENSE",
  upstream: "squeezer",
  // What the port was made from, and at which commit: compare these when updating.
  portedFrom: "632f2bb96c2e5135d28573b8697ccedbc06aa16c",
  basedOn: ["Source"],
};
