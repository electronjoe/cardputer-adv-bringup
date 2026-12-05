// Device entry point: real HAL implementations + the portable App.
// Everything interesting lives in src/app and is tested on the host first.
#include <M5Unified.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "app/app.hpp"
#include "driver/i2s_std.h"
#include "driver/rmt_tx.h"
#include "drivers/tca8418.hpp"
#include "esp_app_desc.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lwip/ip_addr.h"
#include "nvs_flash.h"
#include "ping/ping_sock.h"

#if __has_include("../wifi_config.local.hpp")
#include "../wifi_config.local.hpp"
#else
namespace wifi_config {
constexpr const char* kSsid = "";
constexpr const char* kPassword = "";
}  // namespace wifi_config
#endif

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
//
// A task on core 1 streams both directions without a break: it writes the
// playback loop and reads the mic in 5 ms chunks, and hands each finished
// frame over to the app. The app (drawing, logging, USB) runs on core 0 and
// can't stall the audio, so playback and recording never drift apart.
class EspDuplex : public hal::AudioDuplex {
 public:
  static constexpr std::size_t kFrameLen = sonar::kFrame;
  static constexpr std::size_t kMaxLoop = 4 * kFrameLen;

  bool start() override {
    stop();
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
    slot_energy_[0] = slot_energy_[1] = 0;
    if (!ok) return false;
    loop_.assign(kFrameLen, 0);
    pending_.clear();
    work_.assign(kFrameLen, 0);
    ready_.assign(kFrameLen, 0);
    fresh_ = false;
    frames_ = 0;
    running_ = true;
    done_ = false;
    if (xTaskCreatePinnedToCore(&EspDuplex::task, "duplex", 4096, this, 20, nullptr, 1) != pdPASS) {
      running_ = false;
      return false;
    }
    return true;
  }

  void stop() override {
    if (running_) {
      running_ = false;
      while (!done_) vTaskDelay(1);  // the task finishes its chunk and exits
    }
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

  bool set_tx_loop(const int16_t* samples, std::size_t count) override {
    if (count == 0 || count % kFrameLen != 0 || count > kMaxLoop) return false;
    taskENTER_CRITICAL(&lock_);
    pending_.assign(samples, samples + count);  // the task swaps it in at a frame start
    taskEXIT_CRITICAL(&lock_);
    return true;
  }

  bool read_frame(int16_t* rx, std::size_t count) override {
    if (count != kFrameLen) return false;
    taskENTER_CRITICAL(&lock_);
    const bool fresh = fresh_;
    if (fresh) std::memcpy(rx, ready_.data(), count * sizeof(int16_t));
    if (fresh) last_read_seq_ = ready_seq_;
    fresh_ = false;
    taskEXIT_CRITICAL(&lock_);
    return fresh;
  }

  // Frames recorded since start (diagnostics).
  uint32_t frames() const { return frames_; }
  // Which recorded frame (counting from 0 at start) the last read_frame()
  // returned: a gap means the app missed frames.
  uint32_t last_read_seq() const { return last_read_seq_; }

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

  static void task(void* arg) {
    static_cast<EspDuplex*>(arg)->run();
    vTaskDelete(nullptr);
  }

  void run() {
    std::size_t loop_pos = 0, work_pos = 0;
    while (running_) {
      if (loop_pos == 0) {  // a frame boundary: take a new loop if one is waiting
        taskENTER_CRITICAL(&lock_);
        if (!pending_.empty()) loop_.swap(pending_), pending_.clear();
        taskEXIT_CRITICAL(&lock_);
      }
      for (std::size_t i = 0; i < kChunk; ++i) {
        tx_buf_[2 * i] = tx_buf_[2 * i + 1] = loop_[loop_pos + i];
      }
      std::size_t done = 0;
      if (i2s_channel_write(tx_, tx_buf_, sizeof tx_buf_, &done, 100) != ESP_OK ||
          i2s_channel_read(rx_, rx_buf_, sizeof rx_buf_, &done, 100) != ESP_OK) {
        continue;  // a timeout: try again (stop() may be waiting)
      }
      loop_pos = (loop_pos + kChunk) % loop_.size();
      // Which slot carries the mic: the one with more sample-to-sample change
      // (ignores DC). On this board both slots carry it.
      for (std::size_t i = 1; i < kChunk; ++i) {
        slot_energy_[0] += std::abs(rx_buf_[2 * i] - rx_buf_[2 * i - 2]);
        slot_energy_[1] += std::abs(rx_buf_[2 * i + 1] - rx_buf_[2 * i - 1]);
      }
      const int ch = slot_energy_[1] > slot_energy_[0] ? 1 : 0;
      for (std::size_t i = 0; i < kChunk; ++i) work_[work_pos + i] = rx_buf_[2 * i + ch];
      work_pos += kChunk;
      if (work_pos == kFrameLen) {
        taskENTER_CRITICAL(&lock_);
        ready_.swap(work_);
        ready_seq_ = frames_;
        fresh_ = true;
        taskEXIT_CRITICAL(&lock_);
        work_pos = 0;
        ++frames_;
      }
    }
    done_ = true;
  }

  static_assert(sonar::kFrame % 240 == 0, "frames are whole chunks");

  i2s_chan_handle_t tx_ = nullptr;
  i2s_chan_handle_t rx_ = nullptr;
  int16_t tx_buf_[kChunk * 2] = {};
  int16_t rx_buf_[kChunk * 2] = {};
  int gain_step_ = 0;
  portMUX_TYPE lock_ = portMUX_INITIALIZER_UNLOCKED;
  std::vector<int16_t> loop_, pending_, work_, ready_;
  bool fresh_ = false;
  uint32_t ready_seq_ = 0;      // guarded by lock_
  uint32_t last_read_seq_ = 0;  // the app's side only
  std::atomic<bool> running_{false};
  std::atomic<bool> done_{true};
  std::atomic<uint32_t> frames_{0};

 public:
  // Accumulated sample-to-sample change per I2S slot (left, right) since start.
  long long slot_energy_[2] = {0, 0};
};

// WiFi STA + continuous ICMP ping via ESP-IDF's esp_wifi and esp_ping.
// Credentials come from firmware/wifi_config.local.hpp (gitignored; copied
// from firmware/wifi_config.hpp.example). The WiFi stack initializes lazily on
// first start() so other apps boot with zero network overhead.
class EspWifiPing : public hal::WifiPing {
 public:
  bool start(const char* target_ip) override {
    stop();
    const char* ssid = wifi_config::kSsid != nullptr ? wifi_config::kSsid : "";
    const char* pass = wifi_config::kPassword != nullptr ? wifi_config::kPassword : "";
    if (ssid[0] == '\0') {
      taskENTER_CRITICAL(&lock_);
      status_ = {};
      status_.state = hal::WifiState::kUnconfigured;
      taskEXIT_CRITICAL(&lock_);
      ESP_LOGW(kWifiTag,
               "WiFi SSID not configured; copy firmware/wifi_config.hpp.example to "
               "firmware/wifi_config.local.hpp");
      return true;
    }
    if (target_ip == nullptr || !ipaddr_aton(target_ip, &target_addr_)) {
      set_failed("bad target IP");
      return false;
    }
    if (!ensure_init()) {
      set_failed("wifi init failed");
      return false;
    }

    taskENTER_CRITICAL(&lock_);
    status_ = {};
    status_.state = hal::WifiState::kConnecting;
    std::snprintf(status_.ssid, sizeof status_.ssid, "%s", ssid);
    q_head_ = 0;
    q_tail_ = 0;
    retries_ = 0;
    active_ = true;
    taskEXIT_CRITICAL(&lock_);

    wifi_config_t cfg = {};
    const std::size_t ssid_len = std::min(std::strlen(ssid), sizeof cfg.sta.ssid);
    std::memcpy(cfg.sta.ssid, ssid, ssid_len);
    const std::size_t pass_len = std::min(std::strlen(pass), sizeof cfg.sta.password);
    std::memcpy(cfg.sta.password, pass, pass_len);
    cfg.sta.threshold.authmode = pass_len == 0 ? WIFI_AUTH_OPEN : WIFI_AUTH_WPA2_PSK;
    cfg.sta.pmf_cfg.capable = true;
    cfg.sta.pmf_cfg.required = false;

    if (esp_wifi_set_mode(WIFI_MODE_STA) != ESP_OK ||
        esp_wifi_set_config(WIFI_IF_STA, &cfg) != ESP_OK || esp_wifi_start() != ESP_OK) {
      active_ = false;
      set_failed("wifi start failed");
      return false;
    }
    // Disable modem sleep while pinging so RTT reflects the network, not DTIM.
    esp_wifi_set_ps(WIFI_PS_NONE);
    ESP_LOGI(kWifiTag, "joining \"%s\" -> ping %s", ssid, target_ip);
    return true;
  }

  void stop() override {
    active_ = false;
    stop_ping();
    if (inited_) {
      esp_wifi_disconnect();
      esp_wifi_stop();
    }
    taskENTER_CRITICAL(&lock_);
    status_ = {};
    q_head_ = 0;
    q_tail_ = 0;
    taskEXIT_CRITICAL(&lock_);
  }

  hal::WifiStatus status() const override {
    taskENTER_CRITICAL(&lock_);
    const hal::WifiStatus copy = status_;
    taskEXIT_CRITICAL(&lock_);
    return copy;
  }

  bool poll_ping(hal::PingSample& out) override {
    taskENTER_CRITICAL(&lock_);
    const bool has = q_head_ != q_tail_;
    if (has) {
      out = queue_[q_tail_];
      q_tail_ = (q_tail_ + 1) % kQueueCap;
    }
    taskEXIT_CRITICAL(&lock_);
    return has;
  }

 private:
  static constexpr const char* kWifiTag = "wifi";
  static constexpr int kMaxRetries = 5;
  static constexpr std::size_t kQueueCap = 32;

  bool ensure_init() {
    if (inited_) return true;
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
      if (nvs_flash_erase() != ESP_OK) return false;
      err = nvs_flash_init();
    }
    if (err != ESP_OK) return false;
    if (esp_netif_init() != ESP_OK) return false;
    err = esp_event_loop_create_default();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) return false;
    if (netif_ == nullptr) netif_ = esp_netif_create_default_wifi_sta();
    if (netif_ == nullptr) return false;
    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    if (esp_wifi_init(&cfg) != ESP_OK) return false;
    if (esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID,
                                            &EspWifiPing::on_wifi_event, this, nullptr) != ESP_OK) {
      return false;
    }
    if (esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP,
                                            &EspWifiPing::on_ip_event, this, nullptr) != ESP_OK) {
      return false;
    }
    inited_ = true;
    return true;
  }

  void set_failed(const char* detail) {
    taskENTER_CRITICAL(&lock_);
    status_.state = hal::WifiState::kFailed;
    status_.ip[0] = '\0';
    status_.rssi_dbm = 0;
    std::snprintf(status_.detail, sizeof status_.detail, "%s", detail);
    taskEXIT_CRITICAL(&lock_);
  }

  void push_sample(const hal::PingSample& s, int rssi) {
    taskENTER_CRITICAL(&lock_);
    if (rssi != 0) status_.rssi_dbm = rssi;
    const std::size_t next = (q_head_ + 1) % kQueueCap;
    if (next == q_tail_) q_tail_ = (q_tail_ + 1) % kQueueCap;  // drop oldest if full
    queue_[q_head_] = s;
    q_head_ = next;
    taskEXIT_CRITICAL(&lock_);
  }

  void start_ping() {
    stop_ping();
    esp_ping_config_t cfg = ESP_PING_DEFAULT_CONFIG();
    cfg.target_addr = target_addr_;
    cfg.count = ESP_PING_COUNT_INFINITE;
    cfg.interval_ms = 1000;
    cfg.timeout_ms = 1000;
    cfg.data_size = 32;

    esp_ping_callbacks_t cbs = {};
    cbs.cb_args = this;
    cbs.on_ping_success = &EspWifiPing::on_ping_success;
    cbs.on_ping_timeout = &EspWifiPing::on_ping_timeout;

    esp_ping_handle_t hdl = nullptr;
    if (esp_ping_new_session(&cfg, &cbs, &hdl) != ESP_OK) {
      ESP_LOGE(kWifiTag, "esp_ping_new_session failed");
      return;
    }
    taskENTER_CRITICAL(&lock_);
    ping_hdl_ = hdl;
    taskEXIT_CRITICAL(&lock_);
    if (esp_ping_start(hdl) != ESP_OK) {
      ESP_LOGE(kWifiTag, "esp_ping_start failed");
      stop_ping();
    }
  }

  void stop_ping() {
    esp_ping_handle_t hdl = nullptr;
    taskENTER_CRITICAL(&lock_);
    hdl = ping_hdl_;
    ping_hdl_ = nullptr;
    taskEXIT_CRITICAL(&lock_);
    if (hdl != nullptr) {
      esp_ping_stop(hdl);
      esp_ping_delete_session(hdl);
    }
  }

  static void format_reason(uint8_t reason, char* out, std::size_t cap) {
    switch (reason) {
      case WIFI_REASON_NO_AP_FOUND:
        std::snprintf(out, cap, "AP not found");
        return;
      case WIFI_REASON_AUTH_FAIL:
      case WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT:
      case WIFI_REASON_HANDSHAKE_TIMEOUT:
        std::snprintf(out, cap, "auth failed");
        return;
      case WIFI_REASON_ASSOC_FAIL:
        std::snprintf(out, cap, "assoc failed");
        return;
      default:
        std::snprintf(out, cap, "reason %u", static_cast<unsigned>(reason));
        return;
    }
  }

  static void on_wifi_event(void* arg, esp_event_base_t, int32_t event_id, void* event_data) {
    auto* self = static_cast<EspWifiPing*>(arg);
    if (!self->active_) return;
    if (event_id == WIFI_EVENT_STA_START) {
      esp_wifi_connect();
    } else if (event_id == WIFI_EVENT_STA_CONNECTED) {
      taskENTER_CRITICAL(&self->lock_);
      std::snprintf(self->status_.detail, sizeof self->status_.detail, "DHCP...");
      taskEXIT_CRITICAL(&self->lock_);
    } else if (event_id == WIFI_EVENT_STA_DISCONNECTED) {
      self->stop_ping();
      const auto* ev = static_cast<const wifi_event_sta_disconnected_t*>(event_data);
      const uint8_t reason = ev != nullptr ? ev->reason : 0;
      char reason_str[32];
      format_reason(reason, reason_str, sizeof reason_str);
      ESP_LOGW(kWifiTag, "disconnected (%s)", reason_str);
      if (self->retries_ < kMaxRetries) {
        ++self->retries_;
        taskENTER_CRITICAL(&self->lock_);
        self->status_.state = hal::WifiState::kConnecting;
        self->status_.ip[0] = '\0';
        self->status_.rssi_dbm = 0;
        std::snprintf(self->status_.detail, sizeof self->status_.detail, "retry %d/%d",
                      self->retries_, kMaxRetries);
        taskEXIT_CRITICAL(&self->lock_);
        esp_wifi_connect();
      } else {
        self->set_failed(reason_str);
      }
    }
  }

  static void on_ip_event(void* arg, esp_event_base_t, int32_t event_id, void* event_data) {
    auto* self = static_cast<EspWifiPing*>(arg);
    if (!self->active_ || event_id != IP_EVENT_STA_GOT_IP) return;
    const auto* ev = static_cast<const ip_event_got_ip_t*>(event_data);
    char ip_str[16];
    std::snprintf(ip_str, sizeof ip_str, IPSTR, IP2STR(&ev->ip_info.ip));
    wifi_ap_record_t ap = {};
    const int rssi = esp_wifi_sta_get_ap_info(&ap) == ESP_OK ? ap.rssi : 0;
    self->retries_ = 0;
    taskENTER_CRITICAL(&self->lock_);
    self->status_.state = hal::WifiState::kConnected;
    std::snprintf(self->status_.ip, sizeof self->status_.ip, "%s", ip_str);
    self->status_.rssi_dbm = rssi;
    self->status_.detail[0] = '\0';
    taskEXIT_CRITICAL(&self->lock_);
    ESP_LOGI(kWifiTag, "connected ip=%s rssi=%d dBm", ip_str, rssi);
    self->start_ping();
  }

  bool is_active_ping(esp_ping_handle_t hdl) const {
    taskENTER_CRITICAL(&lock_);
    const bool match = active_ && hdl == ping_hdl_;
    taskEXIT_CRITICAL(&lock_);
    return match;
  }

  static void on_ping_success(esp_ping_handle_t hdl, void* args) {
    auto* self = static_cast<EspWifiPing*>(args);
    if (!self->is_active_ping(hdl)) return;
    uint16_t seq = 0;
    uint8_t ttl = 0;
    uint32_t rtt_ms = 0;
    esp_ping_get_profile(hdl, ESP_PING_PROF_SEQNO, &seq, sizeof seq);
    esp_ping_get_profile(hdl, ESP_PING_PROF_TTL, &ttl, sizeof ttl);
    esp_ping_get_profile(hdl, ESP_PING_PROF_TIMEGAP, &rtt_ms, sizeof rtt_ms);
    wifi_ap_record_t ap = {};
    const int rssi = esp_wifi_sta_get_ap_info(&ap) == ESP_OK ? ap.rssi : 0;
    self->push_sample({seq, true, rtt_ms, ttl}, rssi);
    ESP_LOGI(kWifiTag, "ping seq=%u rtt=%lums ttl=%u rssi=%ddBm", static_cast<unsigned>(seq),
             static_cast<unsigned long>(rtt_ms), static_cast<unsigned>(ttl), rssi);
  }

  static void on_ping_timeout(esp_ping_handle_t hdl, void* args) {
    auto* self = static_cast<EspWifiPing*>(args);
    if (!self->is_active_ping(hdl)) return;
    uint16_t seq = 0;
    esp_ping_get_profile(hdl, ESP_PING_PROF_SEQNO, &seq, sizeof seq);
    wifi_ap_record_t ap = {};
    const int rssi = esp_wifi_sta_get_ap_info(&ap) == ESP_OK ? ap.rssi : 0;
    self->push_sample({seq, false, 0, 0}, rssi);
    ESP_LOGW(kWifiTag, "ping seq=%u TIMEOUT rssi=%ddBm", static_cast<unsigned>(seq), rssi);
  }

  mutable portMUX_TYPE lock_ = portMUX_INITIALIZER_UNLOCKED;
  bool inited_ = false;
  esp_netif_t* netif_ = nullptr;
  ip_addr_t target_addr_ = {};
  std::atomic<bool> active_{false};
  int retries_ = 0;
  esp_ping_handle_t ping_hdl_ = nullptr;
  hal::WifiStatus status_{};
  hal::PingSample queue_[kQueueCap] = {};
  std::size_t q_head_ = 0;
  std::size_t q_tail_ = 0;
};

// Standard base64 of `n` bytes into `out` (4 * ceil(n / 3) chars + NUL).
void base64(const uint8_t* in, std::size_t n, char* out) {
  static constexpr char kAlphabet[] =
      "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  std::size_t o = 0;
  for (std::size_t i = 0; i < n; i += 3) {
    const uint32_t v = (uint32_t{in[i]} << 16) | (i + 1 < n ? uint32_t{in[i + 1]} << 8 : 0) |
                       (i + 2 < n ? uint32_t{in[i + 2]} : 0);
    out[o++] = kAlphabet[(v >> 18) & 63];
    out[o++] = kAlphabet[(v >> 12) & 63];
    out[o++] = i + 1 < n ? kAlphabet[(v >> 6) & 63] : '=';
    out[o++] = i + 2 < n ? kAlphabet[v & 63] : '=';
  }
  out[o] = '\0';
}

// While the sonar screen records ("r"), every received frame goes out over
// USB as one line, for scripts/sonar_record.py:
//   SR <seq> <lag> <band> <volume%> <gain step> <base64 of 2400 little-endian int16>
// <seq> counts recorded frames, so a gap means frames were missed.
void stream_sonar(App& app, const EspDuplex& duplex) {
  static bool was_recording = false;
  static uint32_t last_frames = 0;
  static char line[4 * (sonar::kFrame * 2 + 2) / 3 + 64];
  static char b64[4 * (sonar::kFrame * 2 + 2) / 3 + 1];
  const bool recording = app.sonar_mode() && app.sonar_recording();
  if (recording != was_recording) {
    if (recording) {
      printf("SONAR_REC_BEGIN rate=%lu frame=%d chirp=%d\n",
             static_cast<unsigned long>(sonar::kSampleRateHz), sonar::kFrame, sonar::kChirpLen);
    } else {
      printf("SONAR_REC_END\n");
    }
    was_recording = recording;
    last_frames = app.sonar_frames();
    return;
  }
  if (!recording || app.sonar_frames() == last_frames) return;
  last_frames = app.sonar_frames();
  // int16 is little-endian on the ESP32-S3: send the samples' bytes as they are.
  base64(reinterpret_cast<const uint8_t*>(app.sonar_rx()), sonar::kFrame * sizeof(int16_t), b64);
  const int len =
      std::snprintf(line, sizeof line, "SR %lu %d %d %d %d %s\n",
                    static_cast<unsigned long>(duplex.last_read_seq()), app.sonar().lag(),
                    app.sonar().band(), app.sonar_volume(), app.sonar_gain(), b64);
  fwrite(line, 1, static_cast<std::size_t>(len), stdout);
  fflush(stdout);
}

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
  static EspWifiPing wifi;
  static App app(clock, keyboard, power, ir, mic, duplex, wifi);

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

  int64_t last_log_us = 0;
  int64_t worst_frame_us = 0;
  float peak_score = 0.0f;  // highest motion score since the last log line
  int peak_bin = -1;
  for (;;) {
    const int64_t t0 = esp_timer_get_time();
    M5.update();
    app.update();
    app.render(canvas);
    canvas.pushSprite(0, 0);
    if (app.sonar_mode() || app.alarm_mode()) {
      const int64_t t1 = esp_timer_get_time();
      if (t1 - t0 > worst_frame_us) worst_frame_us = t1 - t0;
      const auto& motion = app.alarm_mode() ? app.alarm_motion() : app.sonar_motion();
      if (motion.score() > peak_score) {
        peak_score = motion.score();
        peak_bin = motion.nearest_bin(App::kSonarMarkAbove);
      }
      if (t1 - last_log_us > 1000000) {
        const auto& s = app.sonar();
        ESP_LOGI("sonar",
                 "%s locked=%d lag=%d in_peak=%d direct=%.1f score=%.2f peak=%.2f near=%.2fm "
                 "worst_loop=%lldms frames=%lu vol=%d gain=%d band=%d state=%d sens=%d alarms=%d",
                 app.alarm_mode() ? "alarm" : "sonar", s.locked(), s.lag(), s.rx_peak(),
                 static_cast<double>(s.cir()[0]), static_cast<double>(motion.score()),
                 static_cast<double>(peak_score),
                 peak_bin >= 0 ? static_cast<double>(sonar::bin_to_m(static_cast<float>(peak_bin)))
                               : -1.0,
                 worst_frame_us / 1000, static_cast<unsigned long>(duplex.frames()),
                 app.sonar_volume(), app.sonar_gain(), s.band(),
                 static_cast<int>(app.alarm_state()), app.alarm_sensitivity(), app.alarm_count());
        last_log_us = t1;
        worst_frame_us = 0;
        peak_score = 0.0f;
        peak_bin = -1;
      }
      if (app.take_sonar_dump()) {
        // One frame as hex int16, 24 per line, between markers.
        printf("SONAR_DUMP_BEGIN lag=%d\n", app.sonar().lag());
        const int16_t* rx = app.sonar_rx();
        for (int i = 0; i < sonar::kFrame; ++i) {
          printf("%d%c", rx[i], (i % 24 == 23) ? '\n' : ' ');
        }
        printf("SONAR_DUMP_END\n");
      }
    }
    stream_sonar(app, duplex);
    // Recording sends ~130 kB/s: don't idle as long, or frames get missed.
    vTaskDelay(pdMS_TO_TICKS(app.sonar_recording() ? 2 : 16));
  }
}
