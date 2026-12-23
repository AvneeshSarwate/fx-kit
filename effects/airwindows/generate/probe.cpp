// The original plugins on this machine: `probe texts` prints every parameter's
// texts as JSON; `probe run <Name> <rate> <seed> <p1,p2...>` puts stereo float32
// from stdin through one, for test.mjs.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <set>
#include <string>
#include <vector>

static uint32_t state = 1;
static int seeded() {  // as Algorithm::random()
  state = state * 1664525u + 1013904223u;
  return int(state >> 1);
}
#define rand seeded
#include "sources.inc"

using Plugin = std::unique_ptr<AirwinConsolidatedBase>;
static Plugin make(const std::string& name, int& count) {
#define X(N) if (name == #N) { count = airwinconsolidated::N::kNumParameters; return Plugin(new airwinconsolidated::N::N(0)); }
#include "list.inc"
#undef X
  std::exit(1);
}

int main(int argc, char** argv) {
  AirwinConsolidatedBase::defaultSampleRate = 44100;
  if (std::string(argv[1]) == "texts") {
    const char* names[] = {
#define X(N) #N,
#include "list.inc"
    };
    const char* comma = "";
    printf("{");
    for (auto name : names) {
      int count = 0;
      Plugin p = make(name, count);
      printf("%s\n\"%s\":[", comma, name);
      comma = ",";
      for (int i = 0; i < count; ++i) {
        char text[128] = {};
        const float def = p->getParameter(i);
        p->getParameterName(i, text);
        printf("%s{\"name\":\"%s\",\"def\":%.9g,", i ? "," : "", text, def);
        p->getParameterLabel(i, text);
        printf("\"label\":\"%s\",\"texts\":[", text);
        for (int k = 0; k <= 2000; ++k) {
          p->setParameter(i, float(k / 2000.0));
          p->getParameterDisplay(i, text);
          printf("%s\"%s\"", k ? "," : "", text);
        }
        p->setParameter(i, def);
        printf("]}");
      }
      printf("]");
    }
    printf("}\n");
    return 0;
  }
  AirwinConsolidatedBase::defaultSampleRate = std::atof(argv[3]);
  state = std::strtoul(argv[4], nullptr, 10);
  int count = 0;
  Plugin p = make(argv[2], count);
  char* at = argc > 5 ? argv[5] : nullptr;
  for (int i = 0; at && i < count; ++i) {
    p->setParameter(i, std::strtof(at, &at));
    if (*at == ',') ++at;
  }
  float block[256], l[128], r[128], outL[128], outR[128];
  while (fread(block, sizeof(float), 256, stdin) == 256) {
    for (int i = 0; i < 128; ++i) l[i] = block[2 * i], r[i] = block[2 * i + 1];
    float *in[2] = {l, r}, *out[2] = {outL, outR};
    p->processReplacing(in, out, 128);
    for (int i = 0; i < 128; ++i) block[2 * i] = outL[i], block[2 * i + 1] = outR[i];
    fwrite(block, sizeof(float), 256, stdout);
  }
}
