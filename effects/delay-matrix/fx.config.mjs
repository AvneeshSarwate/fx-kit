export default {
  sources: ["delay_matrix.cpp"],
  license: "COPYING",
  upstream: "chow-matrix",
  // What the port was made from, and at which commit: compare these when updating.
  portedFrom: "40d8e0ef1f752a6843099ff3dfc3d99132b332eb",
  basedOn: ["src", "res"],
  files: ["NOTICE"],
  initialMemory: 43 * 2 ** 20,
};
