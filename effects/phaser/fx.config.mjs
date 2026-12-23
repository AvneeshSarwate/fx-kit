export default {
  sources: ["phaser.cpp"],
  files: ["response.js"],
  include: ["shim"],
  license: "../../upstream/chow-phaser/LICENSE",
  upstream: "chow-phaser",
  // What the port was made from, and at which commit: compare these when updating.
  portedFrom: "31eac4df747e9a778a6efe53d461f526343cb61d",
  basedOn: ["src"],
};
