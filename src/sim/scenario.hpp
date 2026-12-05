// Scenario runner: drives the app with a small script and captures the screen.
//
// Script format, one command per line ('#' starts a comment):
//   wait <ms>          advance virtual time in 16 ms frames
//   key <k>            press and release one key; <k> is a character or one of
//                      space, enter, backspace, tab
//   type <text>        press each character of <text> (rest of the line)
//   battery <0-100>    set the fake battery level
//   build <ver> <hash> set the firmware version and image hash shown top-right
//   tone <hz> <amp>    add a sine tone (amplitude 0-32767) to the fake mic
//   silence            remove all tones
//   person <mm>        move the sonar room's "person" (0 removes them)
//   snapshot <name>    render and write <name>.png
//
// With a golden directory, each snapshot is compared byte-for-byte against
// <golden>/<name>.png. On mismatch the runner writes <name>.diff.png (changed
// pixels in magenta) next to the output and reports failure. With update=true,
// goldens are overwritten instead.
#pragma once

#include <string>

namespace sim {

struct RunOptions {
  std::string out_dir;     // where snapshots are written (must exist)
  std::string golden_dir;  // empty = no comparison
  bool update_goldens = false;
  int scale = 1;  // also write <name>@<scale>x.png when > 1
};

// Returns 0 on success, non-zero on script error or golden mismatch.
int run_scenario(const std::string& script_path, const RunOptions& opts);

}  // namespace sim
