const libs = "../../upstream/lib";

export default {
  sources: ["surge_flanger.cpp"],
  include: ["../_sst", "../../upstream/sst-effects/include", `${libs}/sst/sst-basic-blocks/include`, `${libs}/sst/sst-filters/include`, `${libs}/simde`, `${libs}/fmt/include`],
  define: ["FMT_HEADER_ONLY"],
  flags: ["-Wno-deprecated-pragma"],
  // The parameter descriptions (not used here) throw and catch.
  cxxflags: ["-Xclang", "-fcxx-exceptions", "-frtti"],
  license: "../../upstream/sst-effects/LICENSE.md",
  libs: ["sst/sst-basic-blocks", "sst/sst-filters", "simde", "fmt"],
  upstream: "sst-effects",
  // What the port was made from, and at which commit: compare these when updating.
  portedFrom: "13c48279948c7942be738baa4fa63c9576933709",
  basedOn: ["include/sst/effects/Flanger.h"],
};
