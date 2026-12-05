#include "scenario.hpp"

#include <M5GFX.h>

#include <cstdio>
#include <fstream>
#include <sstream>

#include "app/app.hpp"
#include "app/keymap.hpp"
#include "fake_duplex.hpp"
#include "png.hpp"
#include "sim_hal.hpp"

namespace sim {
namespace {

constexpr uint32_t kFrameMs = 16;

struct Sim {
  VirtualClock clock;
  ScriptedKeyboard keyboard;
  FakePower power;
  FakeIr ir;
  FakeMic mic{clock};
  FakeDuplex duplex;
  FakeWifiPing wifi;
  App app{clock, keyboard, power, ir, mic, duplex, wifi};
  M5Canvas canvas;

  Sim() {
    canvas.setColorDepth(16);  // same as the device panel
    canvas.createSprite(App::kWidth, App::kHeight);
  }

  void frame() {
    clock.advance(kFrameMs);
    app.update();
  }

  void tap(uint8_t row, uint8_t col) {
    keyboard.push({row, col, true});
    keyboard.push({row, col, false});
  }

  bool key(char ch) {
    uint8_t row, col, srow, scol;
    bool shift;
    if (!keymap::find(ch, row, col, shift)) return false;
    if (shift) {
      keymap::find_code(keymap::kShift, srow, scol);
      keyboard.push({srow, scol, true});
      tap(row, col);
      keyboard.push({srow, scol, false});
    } else {
      tap(row, col);
    }
    frame();
    return true;
  }

  png::Image capture() {
    app.render(canvas);
    png::Image img;
    img.width = App::kWidth;
    img.height = App::kHeight;
    img.rgb.resize(static_cast<std::size_t>(img.width) * img.height * 3);
    canvas.readRectRGB(0, 0, img.width, img.height, img.rgb.data());  // R,G,B byte order
    return img;
  }
};

bool parse_key_name(const std::string& s, char& out) {
  if (s.size() == 1) {
    out = s[0];
    return true;
  }
  if (s == "space")
    out = ' ';
  else if (s == "enter")
    out = keymap::kEnter;
  else if (s == "backspace")
    out = keymap::kBackspace;
  else if (s == "tab")
    out = keymap::kTab;
  else
    return false;
  return true;
}

png::Image diff_image(const png::Image& actual, const png::Image& golden) {
  png::Image d = actual;
  const bool same_size = actual.width == golden.width && actual.height == golden.height;
  for (std::size_t i = 0; i + 2 < d.rgb.size(); i += 3) {
    const bool differs = !same_size || actual.rgb[i] != golden.rgb[i] ||
                         actual.rgb[i + 1] != golden.rgb[i + 1] ||
                         actual.rgb[i + 2] != golden.rgb[i + 2];
    if (differs) {
      d.rgb[i] = 255, d.rgb[i + 1] = 0, d.rgb[i + 2] = 255;
    } else {
      const uint8_t g =
          static_cast<uint8_t>((actual.rgb[i] + actual.rgb[i + 1] + actual.rgb[i + 2]) / 12);
      d.rgb[i] = d.rgb[i + 1] = d.rgb[i + 2] = g;
    }
  }
  return d;
}

int snapshot(Sim& sim, const std::string& name, const RunOptions& opts) {
  const png::Image img = sim.capture();
  const std::vector<uint8_t> bytes = png::encode(img);
  const std::string out_path = opts.out_dir + "/" + name + ".png";
  if (!png::write_file(out_path, bytes)) {
    std::fprintf(stderr, "cannot write %s\n", out_path.c_str());
    return 1;
  }
  if (opts.scale > 1) {
    png::write_file(opts.out_dir + "/" + name + "@" + std::to_string(opts.scale) + "x.png",
                    png::encode(png::scale(img, opts.scale)));
  }
  if (opts.golden_dir.empty()) return 0;

  const std::string golden_path = opts.golden_dir + "/" + name + ".png";
  if (opts.update_goldens) {
    if (!png::write_file(golden_path, bytes)) return 1;
    std::printf("updated golden %s\n", golden_path.c_str());
    return 0;
  }
  std::vector<uint8_t> golden;
  if (!png::read_file(golden_path, golden)) {
    std::fprintf(stderr, "FAIL %s: missing golden %s (run `make goldens`)\n", name.c_str(),
                 golden_path.c_str());
    return 1;
  }
  if (golden == bytes) return 0;

  png::Image gimg;
  const std::string diff_path = opts.out_dir + "/" + name + ".diff.png";
  if (png::decode(golden, gimg)) png::write_file(diff_path, png::encode(diff_image(img, gimg)));
  std::fprintf(stderr, "FAIL %s: differs from golden\n  actual: %s\n  golden: %s\n  diff:   %s\n",
               name.c_str(), out_path.c_str(), golden_path.c_str(), diff_path.c_str());
  return 1;
}

}  // namespace

int run_scenario(const std::string& script_path, const RunOptions& opts) {
  std::ifstream in(script_path);
  if (!in) {
    std::fprintf(stderr, "cannot open %s\n", script_path.c_str());
    return 2;
  }
  Sim sim;
  sim.frame();  // boot frame

  int failures = 0;
  std::string line;
  int lineno = 0;
  while (std::getline(in, line)) {
    ++lineno;
    const auto hash = line.find('#');
    if (hash != std::string::npos) line.erase(hash);
    std::istringstream ss(line);
    std::string cmd;
    if (!(ss >> cmd)) continue;

    auto error = [&](const char* msg) {
      std::fprintf(stderr, "%s:%d: %s\n", script_path.c_str(), lineno, msg);
      return 2;
    };

    if (cmd == "wait") {
      uint32_t ms = 0;
      if (!(ss >> ms)) return error("wait needs milliseconds");
      for (uint32_t t = 0; t < ms; t += kFrameMs) sim.frame();
    } else if (cmd == "key") {
      std::string k;
      char ch;
      if (!(ss >> k) || !parse_key_name(k, ch) || !sim.key(ch)) return error("unknown key");
    } else if (cmd == "type") {
      std::string text;
      std::getline(ss >> std::ws, text);
      for (char ch : text)
        if (!sim.key(ch)) return error("untypeable character");
    } else if (cmd == "battery") {
      int pct;
      if (!(ss >> pct)) return error("battery needs a percentage");
      sim.power.set(pct);
    } else if (cmd == "build") {
      std::string version, hash;
      if (!(ss >> version >> hash)) return error("build needs a version and a hash");
      sim.app.set_build_info(version, hash);
    } else if (cmd == "tone") {
      uint32_t hz = 0;
      int amplitude = 0;
      if (!(ss >> hz >> amplitude)) return error("tone needs a frequency and an amplitude");
      sim.mic.add_tone(hz, amplitude);
    } else if (cmd == "person") {
      int mm = 0;
      if (!(ss >> mm)) return error("person needs a distance in mm (0 removes them)");
      sim.duplex.set_person_mm(mm);
    } else if (cmd == "silence") {
      sim.mic.silence();
    } else if (cmd == "wifi_ssid") {
      std::string ssid;
      std::getline(ss >> std::ws, ssid);
      if (ssid.empty()) return error("wifi_ssid needs an SSID");
      sim.wifi.set_ssid(ssid);
    } else if (cmd == "wifi_unconfigured") {
      sim.wifi.set_ssid("");
    } else if (cmd == "wifi_connect") {
      std::string ip;
      int rssi = 0;
      if (!(ss >> ip >> rssi)) return error("wifi_connect needs an IP and RSSI dBm");
      sim.wifi.set_connected(ip, rssi);
      sim.frame();
    } else if (cmd == "wifi_fail") {
      std::string reason;
      std::getline(ss >> std::ws, reason);
      sim.wifi.set_failed(reason.empty() ? "no AP" : reason);
      sim.frame();
    } else if (cmd == "ping") {
      uint32_t rtt_ms = 0;
      uint32_t ttl = 116;
      if (!(ss >> rtt_ms)) return error("ping needs RTT in ms (and optional TTL)");
      ss >> ttl;
      sim.wifi.push_reply(rtt_ms, static_cast<uint8_t>(ttl));
      sim.frame();
    } else if (cmd == "ping_timeout") {
      sim.wifi.push_timeout();
      sim.frame();
    } else if (cmd == "snapshot") {
      std::string name;
      if (!(ss >> name)) return error("snapshot needs a name");
      failures += snapshot(sim, name, opts);
    } else {
      return error("unknown command");
    }
  }
  return failures == 0 ? 0 : 1;
}

}  // namespace sim
