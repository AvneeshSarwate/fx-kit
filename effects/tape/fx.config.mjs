export default {
  sources: ["tape.cpp"],
  files: ["presets.js"],
  license: "../../upstream/chow-tape/LICENSE",
  upstream: "chow-tape",
  // What the port was made from, and at which commit: compare these when updating.
  portedFrom: "604372e4ffd9690c3e283362e4598cb43edbb475",
  basedOn: ["Plugin/Source/Processors", "Plugin/Source/PluginProcessor.cpp", "Plugin/Source/Presets"],
};
