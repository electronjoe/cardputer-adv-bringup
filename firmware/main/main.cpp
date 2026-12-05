// Device entry point: real HAL implementations + the portable App.
// Everything interesting lives in src/app and is tested on the host first.
#include <M5Unified.h>

#include "app/app.hpp"
#include "drivers/tca8418.hpp"
#include "esp_app_desc.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

namespace {

constexpr const char* kTag = "main";
constexpr uint32_t kI2cHz = 400000;

class EspClock : public hal::Clock {
 public:
  uint32_t millis() const override { return static_cast<uint32_t>(esp_timer_get_time() / 1000); }
};

class M5Power : public hal::Power {
 public:
  int battery_percent() const override { return M5.Power.getBatteryLevel(); }
};

// Polls the TCA8418 FIFO over the internal I2C bus once per call to poll().
class Tca8418Keyboard : public hal::Keyboard {
 public:
  bool begin() {
    if (!M5.In_I2C.scanID(tca8418::kAddress, kI2cHz)) return false;
    write(tca8418::reg::kKpGpio1, (1 << tca8418::kMatrixRows) - 1);  // rows 0-6
    write(tca8418::reg::kKpGpio2, 0xFF);                             // cols 0-7
    write(tca8418::reg::kKpGpio3, 0x00);
    for (int i = 0; i < 16 && read(tca8418::reg::kKeyEventA) != 0; ++i) {
    }
    write(tca8418::reg::kIntStat, 0x03);
    return true;
  }

  bool poll(hal::KeyEvent& out) override {
    for (int guard = 0; guard < 16; ++guard) {
      if (pending_ == 0) {
        pending_ = read(tca8418::reg::kKeyLckEc) & 0x0F;
        if (pending_ == 0) return false;
      }
      --pending_;
      const uint8_t raw = read(tca8418::reg::kKeyEventA);
      if (pending_ == 0) write(tca8418::reg::kIntStat, 0x01);
      if (tca8418::decode_event(raw, out)) return true;
    }
    return false;
  }

 private:
  static uint8_t read(uint8_t reg) {
    return M5.In_I2C.readRegister8(tca8418::kAddress, reg, kI2cHz);
  }
  static void write(uint8_t reg, uint8_t value) {
    M5.In_I2C.writeRegister8(tca8418::kAddress, reg, value, kI2cHz);
  }

  uint8_t pending_ = 0;
};

}  // namespace

extern "C" void app_main() {
  auto cfg = M5.config();
  M5.begin(cfg);
  if (M5.Display.width() < M5.Display.height()) M5.Display.setRotation(1);

  const bool is_adv = M5.getBoard() == m5::board_t::board_M5CardputerADV;
  ESP_LOGI(kTag, "board=%d (CardputerADV=%s) display=%dx%d", static_cast<int>(M5.getBoard()),
           is_adv ? "yes" : "NO", M5.Display.width(), M5.Display.height());

  static EspClock clock;
  static M5Power power;
  static Tca8418Keyboard keyboard;
  if (!keyboard.begin()) ESP_LOGE(kTag, "TCA8418 keyboard not found at 0x%02x", tca8418::kAddress);

  static App app(clock, keyboard, power);

  // What is running: the git version (`make` passes `git describe --dirty`) and
  // the first digits of the ELF's SHA-256, which `make fw` / `make flash` print too.
  char image_hash[9];
  esp_app_get_elf_sha256(image_hash, sizeof image_hash);
  const char* version = esp_app_get_description()->version;
  ESP_LOGI(kTag, "firmware %s, image %s", version, image_hash);
  app.set_build_info(version, image_hash);
  static M5Canvas canvas(&M5.Display);
  canvas.setColorDepth(16);
  if (!canvas.createSprite(App::kWidth, App::kHeight)) {
    ESP_LOGE(kTag, "cannot allocate %dx%d canvas", App::kWidth, App::kHeight);
    return;
  }

  for (;;) {
    M5.update();
    app.update();
    app.render(canvas);
    canvas.pushSprite(0, 0);
    vTaskDelay(pdMS_TO_TICKS(16));
  }
}
