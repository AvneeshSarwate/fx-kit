export default {
  sources: ["airwindows.cpp"],
  files: ["algorithms.js", "help.js"],
  cxxflags: ["-Wno-unused-value", "-Wno-parentheses"],
  license: "../../upstream/airwin2rack/LICENSE.md",
  upstream: "airwin2rack",
  // What the port was made from, and at which commit: compare these when updating.
  portedFrom: "5f121f31dff3d8a47d3def65b463ca46ff270e3e",
  basedOn: ["src/autogen_airwin", "src/airwin_consolidated_base.h", "res/awpdoc"],
};
