// cardputer-sim: run a scenario headless and write screen PNGs.
//
//   cardputer-sim <scenario> --out <dir> [--golden <dir>] [--update] [--scale N]
//
// UPDATE_GOLDENS=1 in the environment is the same as --update.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include "scenario.hpp"

int main(int argc, char** argv) {
  sim::RunOptions opts;
  std::string script;
  for (int i = 1; i < argc; ++i) {
    const std::string a = argv[i];
    if (a == "--out" && i + 1 < argc)
      opts.out_dir = argv[++i];
    else if (a == "--golden" && i + 1 < argc)
      opts.golden_dir = argv[++i];
    else if (a == "--update")
      opts.update_goldens = true;
    else if (a == "--scale" && i + 1 < argc)
      opts.scale = std::atoi(argv[++i]);
    else if (script.empty() && a[0] != '-')
      script = a;
    else {
      std::fprintf(stderr, "unknown argument: %s\n", a.c_str());
      return 2;
    }
  }
  const char* env = std::getenv("UPDATE_GOLDENS");
  if (env && std::strcmp(env, "1") == 0) opts.update_goldens = true;
  if (script.empty() || opts.out_dir.empty()) {
    std::fprintf(stderr,
                 "usage: %s <scenario> --out <dir> [--golden <dir>] [--update] [--scale N]\n",
                 argv[0]);
    return 2;
  }
  return sim::run_scenario(script, opts);
}
