// Device entry point: real HAL implementations + the portable App.
// Everything interesting lives in src/app and is tested on the host first.
#include <M5Unified.h>

#include <atomic>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "app/app.hpp"
#include "driver/i2s_std.h"
#include "driver/rmt_tx.h"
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

// IR LED on G44 (resources/HARDWARE.md), driven by the RMT peripheral, which
// adds the carrier and times each pulse in hardware.
class RmtIrTransmitter : public hal::IrTransmitter {
 public:
  static constexpr gpio_num_t kPin = GPIO_NUM_44;

  bool begin() {
    rmt_tx_channel_config_t cfg = {};
    cfg.gpio_num = kPin;
    cfg.clk_src = RMT_CLK_SRC_DEFAULT;
    cfg.resolution_hz = kTickHz;
    cfg.mem_block_symbols = 64;
    cfg.trans_queue_depth = 4;
    if (rmt_new_tx_channel(&cfg, &channel_) != ESP_OK) return false;
    rmt_copy_encoder_config_t enc_cfg = {};
    if (rmt_new_copy_encoder(&enc_cfg, &encoder_) != ESP_OK) return false;
    return rmt_enable(channel_) == ESP_OK;
  }

  bool send(const hal::IrPulse* pulses, std::size_t count, uint32_t carrier_hz,
            int repeats) override {
    if (channel_ == nullptr) return false;
    if (carrier_hz != carrier_hz_) {
      rmt_carrier_config_t carrier = {};
      carrier.frequency_hz = carrier_hz;
      carrier.duty_cycle = 0.33f;
      if (rmt_apply_carrier(channel_, &carrier) != ESP_OK) return false;
      carrier_hz_ = carrier_hz;
    }
    // Each RMT half-symbol holds at most 32767 ticks (1 tick = 1 us), so long
    // spaces are split. A zero duration would end the transmission early.
    halves_.clear();
    for (std::size_t i = 0; i < count; ++i) {
      add(1, pulses[i].mark_us);
      add(0, pulses[i].space_us);
    }
    if (halves_.size() % 2) halves_.push_back({0, 1});
    symbols_.resize(halves_.size() / 2);
    for (std::size_t i = 0; i < symbols_.size(); ++i) {
      symbols_[i].level0 = halves_[2 * i].level;
      symbols_[i].duration0 = halves_[2 * i].ticks;
      symbols_[i].level1 = halves_[2 * i + 1].level;
      symbols_[i].duration1 = halves_[2 * i + 1].ticks;
    }
    rmt_transmit_config_t tx = {};
    tx.loop_count = 0;
    for (int r = 0; r < repeats; ++r) {
      if (rmt_transmit(channel_, encoder_, symbols_.data(),
                       symbols_.size() * sizeof(rmt_symbol_word_t), &tx) != ESP_OK) {
        return false;
      }
    }
    return rmt_tx_wait_all_done(channel_, 1000) == ESP_OK;
  }

 private:
  static constexpr uint32_t kTickHz = 1000000;  // 1 us per tick
  static constexpr uint16_t kMaxTicks = 32767;

  struct Half {
    uint16_t level;
    uint16_t ticks;
  };

  void add(uint16_t level, uint32_t us) {
    while (us > 0) {
      const uint16_t ticks = us > kMaxTicks ? kMaxTicks : static_cast<uint16_t>(us);
      halves_.push_back({level, ticks});
      us -= ticks;
    }
  }

  rmt_channel_handle_t channel_ = nullptr;
  rmt_encoder_handle_t encoder_ = nullptr;
  uint32_t carrier_hz_ = 0;
  std::vector<Half> halves_;
  std::vector<rmt_symbol_word_t> symbols_;
};

// The ES8311 microphone through M5Unified (I2S on G41/G43/G46, see
// resources/HARDWARE.md). Two buffers alternate: while the app reads one, the
// capture task fills the other. It shares the I2S bus with the speaker, so the
// speaker is stopped first.
class M5Microphone : public hal::Microphone {
 public:
  bool start() override {
    M5.Speaker.end();
    for (auto& r : ready_) r.store(false);
    M5.Mic.setBufferReleaseCallback(this, &M5Microphone::on_filled);
    if (!M5.Mic.begin()) return false;
    next_ = 0;
    running_ = M5.Mic.record(buf_[0], kChunk, hal::kMicSampleRateHz) &&
               M5.Mic.record(buf_[1], kChunk, hal::kMicSampleRateHz);
    return running_;
  }

  void stop() override {
    M5.Mic.end();
    running_ = false;
  }

  std::size_t read(int16_t* out, std::size_t max) override {
    std::size_t n = 0;
    while (running_ && n + kChunk <= max && ready_[next_].load(std::memory_order_acquire)) {
      ready_[next_].store(false);
      std::memcpy(out + n, buf_[next_], sizeof buf_[next_]);
      n += kChunk;
      M5.Mic.record(buf_[next_], kChunk, hal::kMicSampleRateHz);
      next_ ^= 1;
    }
    return n;
  }

 private:
  static constexpr std::size_t kChunk = 256;  // 16 ms at 16 kHz

  // Runs on M5Unified's capture task when a buffer is full.
  static void on_filled(void* self, void* data, size_t) {
    auto* mic = static_cast<M5Microphone*>(self);
    for (int i = 0; i < 2; ++i) {
      if (data == mic->buf_[i]) mic->ready_[i].store(true, std::memory_order_release);
    }
  }

  int16_t buf_[2][kChunk] = {};
  std::atomic<bool> ready_[2] = {};
  int next_ = 0;
  bool running_ = false;
};

// Speaker and mic together on one I2S port, so both share a clock (see
// hal::AudioDuplex). M5Unified drives them on separate ports that can't run at
// the same time, so its Speaker and Mic are stopped first and the ES8311 is set
// up here for both directions. Pins and the codec address are from
// resources/HARDWARE.md; the register values are M5Unified's speaker and mic
// settings for this board, merged.
class EspDuplex : public hal::AudioDuplex {
 public:
  bool start() override {
    M5.Speaker.end();
    M5.Mic.end();
    i2s_chan_config_t chan = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    chan.dma_desc_num = 8;
    chan.dma_frame_num = 480;  // 8 x 10 ms of buffering each way
    chan.auto_clear = true;    // play silence, not stale audio, if we fall behind
    if (i2s_new_channel(&chan, &tx_, &rx_) != ESP_OK) return false;
    i2s_std_config_t std = {};
    std.clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(hal::kDuplexSampleRateHz);
    std.slot_cfg =
        I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO);
    std.gpio_cfg.mclk = I2S_GPIO_UNUSED;  // the ES8311 makes its MCLK from BCLK
    std.gpio_cfg.bclk = GPIO_NUM_41;
    std.gpio_cfg.ws = GPIO_NUM_43;
    std.gpio_cfg.dout = GPIO_NUM_42;
    std.gpio_cfg.din = GPIO_NUM_46;
    if (i2s_channel_init_std_mode(tx_, &std) != ESP_OK ||
        i2s_channel_init_std_mode(rx_, &std) != ESP_OK || i2s_channel_enable(tx_) != ESP_OK ||
        i2s_channel_enable(rx_) != ESP_OK) {
      stop();
      return false;
    }
    // The codec is configured with BCLK running: it only arms its capture
    // path from a SYSTEM (0x0D) write made while the clock runs (M5Unified).
    static constexpr uint8_t kInit[][2] = {
        {0x00, 0x80},  // reset / power on the state machine
        {0x01, 0xBF},  // clocks: MCLK from BCLK; ADC and DAC clocks on
        {0x02, 0x18},  // MCLK = BCLK x 8 (= 256 fs with 32-bit stereo frames)
        {0x0D, 0x01},  // power up analog
        {0x0E, 0x02},  // enable the PGA and ADC modulator
        {0x12, 0x00},  // power up the DAC
        {0x13, 0x10},  // enable the output driver
        {0x17, 0xBF},  // ADC volume 0 dB
        {0x1C, 0x6A},  // ADC: bypass EQ, remove DC
        {0x32, 0xBF},  // DAC volume 0 dB
        {0x37, 0x08},  // DAC: bypass EQ
    };
    bool ok = true;
    for (const auto& r : kInit) ok &= write(r[0], r[1]);
    set_mic_gain(gain_step_);
    for (int i = 0; i < 3; ++i) {  // arm capture, as M5Unified does (+30/60/90 ms)
      vTaskDelay(pdMS_TO_TICKS(30));
      ok &= write(0x0D, 0x01);
    }
    channel_ = -1;
    return ok;
  }

  void stop() override {
    if (tx_) {
      i2s_channel_disable(tx_);
      i2s_del_channel(tx_);
      tx_ = nullptr;
    }
    if (rx_) {
      i2s_channel_disable(rx_);
      i2s_del_channel(rx_);
      rx_ = nullptr;
    }
    write(0x0D, 0xFC);  // power down analog
    write(0x00, 0x00);
  }

  bool exchange(const int16_t* tx, int16_t* rx, std::size_t count) override {
    if (!tx_ || !rx_) return false;
    for (std::size_t off = 0; off < count; off += kChunk) {
      const std::size_t n = count - off < kChunk ? count - off : kChunk;
      for (std::size_t i = 0; i < n; ++i) tx_buf_[2 * i] = tx_buf_[2 * i + 1] = tx[off + i];
      std::size_t done = 0;
      if (i2s_channel_write(tx_, tx_buf_, n * 4, &done, 1000) != ESP_OK) return false;
      if (i2s_channel_read(rx_, rx_buf_, n * 4, &done, 1000) != ESP_OK) return false;
      if (channel_ < 0) {  // which slot carries the mic: decided once, by energy
        long left = 0, right = 0;
        for (std::size_t i = 0; i < n; ++i) {
          left += std::abs(rx_buf_[2 * i]);
          right += std::abs(rx_buf_[2 * i + 1]);
        }
        if (left + right > 0) channel_ = right > left ? 1 : 0;
      }
      const int ch = channel_ < 0 ? 0 : channel_;
      for (std::size_t i = 0; i < n; ++i) rx[off + i] = rx_buf_[2 * i + ch];
    }
    return true;
  }

  void set_mic_gain(int step) override {
    gain_step_ = step;
    write(0x14, static_cast<uint8_t>(0x10 | (step & 0x0F)));  // Mic1p/n input, PGA gain
  }

 private:
  static constexpr uint8_t kEs8311 = 0x18;
  static constexpr std::size_t kChunk = 240;  // 5 ms

  static bool write(uint8_t reg, uint8_t value) {
    return M5.In_I2C.writeRegister8(kEs8311, reg, value, kI2cHz);
  }

  i2s_chan_handle_t tx_ = nullptr;
  i2s_chan_handle_t rx_ = nullptr;
  int16_t tx_buf_[kChunk * 2] = {};
  int16_t rx_buf_[kChunk * 2] = {};
  int channel_ = -1;
  int gain_step_ = 0;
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

  static RmtIrTransmitter ir;
  if (!ir.begin()) ESP_LOGE(kTag, "IR transmitter on G%d failed to start", RmtIrTransmitter::kPin);

  static M5Microphone mic;
  static EspDuplex duplex;
  static App app(clock, keyboard, power, ir, mic, duplex);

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
