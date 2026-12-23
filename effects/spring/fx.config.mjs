const libs = "../../upstream/lib";
const common = "../../upstream/surge/src/common/dsp";

export default {
  sources: ["spring.cpp", "SpringReverbProc.cpp", `${common}/effects/chowdsp/shared/StateVariableFilter.cpp`],
  include: ["shim", `${common}/effects/chowdsp/shared`, common, `${libs}/sst/sst-basic-blocks/include`, `${libs}/simde`],
  flags: ["-Wno-deprecated-pragma"],
  license: "../../upstream/surge/LICENSE",
  libs: ["sst/sst-basic-blocks", "simde"],
  upstream: "surge",
  // What the port was made from, and at which commit: compare these when updating.
  portedFrom: "d333d637b74ed76c4b69ae8789136d240ed07c11",
  basedOn: ["src/common/dsp/effects/chowdsp/spring_reverb", "src/common/dsp/effects/chowdsp/shared"],
};
