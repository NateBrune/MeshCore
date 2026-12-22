// The same as mapview.wasm, compiled for the PC with its own libc and libm: check.sh compares the frames of both.
//
//   native MAP_FILE SCENARIOS OUTDIR     writes OUTDIR/<name>.bin for each line of SCENARIOS (see scenarios.txt)
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include "harness.h"

using webpreview::Harness;

static std::vector<uint32_t> map_data;   // 4-byte aligned, as in flash

int main(int argc, char** argv) {
  if (argc != 4) { fprintf(stderr, "usage: native MAP_FILE SCENARIOS OUTDIR\n"); return 2; }
  FILE* f = fopen(argv[1], "rb");
  if (!f) { perror(argv[1]); return 1; }
  fseek(f, 0, SEEK_END);
  long size = ftell(f);
  fseek(f, 0, SEEK_SET);
  map_data.assign((size + 3) / 4, 0);
  if (fread(map_data.data(), 1, size, f) != (size_t)size) { perror(argv[1]); return 1; }
  fclose(f);

  FILE* in = fopen(argv[2], "r");
  if (!in) { perror(argv[2]); return 1; }
  char line[512];
  int count = 0;
  while (fgets(line, sizeof(line), in)) {
    // name kind [key=value ...]
    char name[64], kind[16];
    if (line[0] == '#' || sscanf(line, "%63s %15s", name, kind) != 2) continue;
    Harness* h = new Harness();
    if (!h->openMap((const uint8_t*)map_data.data(), (uint32_t)size)) { fprintf(stderr, "not a map pack\n"); return 1; }
    int saver = 0, frames = 0, every = 1, tool = 0, panel = 0, names = 1;
    float dlat = 0, dlon = 0, mpp = 45, ms = 0;
    std::vector<std::pair<int, int>> keys;   // frame, key
    for (char* t = strtok(line, " \t\n"); t; t = strtok(NULL, " \t\n")) {
      char* eq = strchr(t, '=');
      if (!eq) continue;
      *eq = 0;
      const char *k = t, *v = eq + 1;
      if (!strcmp(k, "saver")) saver = atoi(v);
      else if (!strcmp(k, "frames")) frames = atoi(v);
      else if (!strcmp(k, "every")) every = atoi(v);
      else if (!strcmp(k, "tool")) tool = atoi(v);
      else if (!strcmp(k, "panel")) panel = atoi(v);
      else if (!strcmp(k, "names")) names = atoi(v);
      else if (!strcmp(k, "dlat")) dlat = atof(v);
      else if (!strcmp(k, "dlon")) dlon = atof(v);
      else if (!strcmp(k, "mpp")) mpp = atof(v);
      else if (!strcmp(k, "ms")) ms = atof(v);
      else if (!strcmp(k, "miles")) h->miles = atoi(v);
      else if (!strcmp(k, "h12")) h->h12 = atoi(v);
      else if (!strcmp(k, "packets")) h->packets = atoi(v);
      else if (!strcmp(k, "nodes") && !strcmp(v, "none")) h->num_nodes = 0;
      else if (!strcmp(k, "keys")) {   // frame:key,... with key 1 = next, 2 = prev, 3 = enter
        for (const char* p = v; *p;) {
          int fr = atoi(p);
          const char* c = strchr(p, ':');
          if (!c) break;
          keys.push_back({fr, atoi(c + 1)});
          const char* comma = strchr(c, ',');
          if (!comma) break;
          p = comma + 1;
        }
      }
    }
    if (dlat != 0 || dlon != 0) {   // from the middle of the first area
      h->have_pos = true;
      h->lat = h->defaultLat() + dlat;
      h->lon = h->defaultLon() + dlon;
    }
    std::string path = std::string(argv[3]) + "/" + name + ".bin";
    FILE* out = fopen(path.c_str(), "wb");
    if (!out) { perror(path.c_str()); return 1; }
    uint8_t b[1024];
    if (!strcmp(kind, "map")) {
      h->renderMap(h->defaultLat() + dlat, h->defaultLon() + dlon, mpp, panel, names, (uint32_t)ms).copyTo(b);
      fwrite(b, 1, sizeof(b), out);
    } else {
      if (!strcmp(kind, "saver")) h->startSaver(saver, tool, frames);
      else h->startPage();
      size_t next = 0;
      for (int i = 0; i < frames; i++) {
        while (next < keys.size() && keys[next].first == i) h->key(keys[next++].second);
        h->step().copyTo(b);
        if (i % every == every - 1) fwrite(b, 1, sizeof(b), out);
      }
    }
    fclose(out);
    delete h;
    count++;
  }
  fclose(in);
  fprintf(stderr, "native: %d scenarios\n", count);
  return 0;
}
