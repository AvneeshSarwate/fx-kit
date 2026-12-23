import { copyFileSync } from "node:fs";

// The editor code both reverbs use; a package has to hold its own.
copyFileSync(new URL("../_dragonfly/reverb-editor.js", import.meta.url), new URL("./reverb-editor.js", import.meta.url));

const freeverb = ["revbase", "progenitor", "progenitor2", "efilter", "biquad", "utils"];

export default {
  sources: ["room.cpp", ...freeverb.map((name) => `../../upstream/dragonfly-reverb/common/freeverb/${name}.cpp`)],
  // ../_dragonfly comes first: its delay lines take the place of freeverb3's.
  include: ["../_dragonfly", "../../upstream/dragonfly-reverb/common"],
  define: ["LIBFV3_FLOAT", "LIBSRATE1"], // floats only
  cxxflags: ["-Wno-dynamic-exception-spec", "-Wno-deprecated-dynamic-exception-spec"],
  files: ["reverb-editor.js"],
  license: "../../upstream/dragonfly-reverb/LICENSE",
  upstream: "dragonfly-reverb",
  // What the port was made from, and at which commit: compare these when updating.
  portedFrom: "faf0322e8d3d44cdf998e19a037aacba25231dcc",
  basedOn: ["plugins/dragonfly-room-reverb", "common/freeverb"],
};
