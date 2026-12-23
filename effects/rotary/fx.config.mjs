export default {
  sources: ["rotary.cpp", "../../upstream/setbfree/b_whirl/eqcomp.c"],
  include: ["../../upstream/setbfree"],
  license: "../../upstream/setbfree/COPYING",
  upstream: "setbfree",
  // What the port was made from, and at which commit: compare these when updating.
  portedFrom: "39a2106444ed253912ccae10ee0e2ec1476f5863",
  basedOn: ["b_whirl", "b_overdrive"],
};
