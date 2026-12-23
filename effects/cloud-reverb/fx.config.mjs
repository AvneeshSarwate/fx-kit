export default {
  sources: ["cloud_reverb.cpp"],
  license: "../../upstream/cloudseed-core/LICENSE",
  upstream: "cloudseed-core",
  // What the port was made from, and at which commit: compare these when updating.
  portedFrom: "deb21ded9eb7dad9b3ff94ce1ba96a963716594e",
  basedOn: ["DSP", "Parameters.h"],
};
