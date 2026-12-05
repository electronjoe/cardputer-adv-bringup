# Cardputer ADV hardware facts

The single source of truth for pins, addresses and parts. Code that hard-codes
a hardware fact (`src/drivers/`, `firmware/main/`) should match this page.

Every row cites where it came from. **Status** means:
- **doc**: stated in official M5Stack documentation or a vendor datasheet
- **src**: stated in pinned M5 library source (`third_party/`, M5Cardputer 1.2.0)
- **hw**: confirmed on a real device (record the date and how)

Short source names used below:
- `docs`: `resources/vendor/cardputer-adv-docs-page.txt` (M5 docs PDF, updated 2026-12-04)
- `sch`: `resources/vendor/cardputer-adv-schematic.txt` (Sch_M5CardputerAdv v1.0)
- `m5gfx`: `third_party/M5GFX/src/board_detect/m5/generated/esp32s3_board_data.hpp` (0.3.1)
- `m5u`: `third_party/M5Unified/src/M5Unified.inl` (0.3.1)
- `m5c`: m5stack/M5Cardputer 1.2.0, `src/utility/Keyboard/KeyboardReader/TCA8418.cpp`

Run `scripts/fetch-resources.sh` to download the `resources/vendor/` files.

## Core

| Fact | Value | Status | Source |
|---|---|---|---|
| Module | Stamp-S3A, ESP32-S3FN8 | doc | docs |
| Flash | 8 MB | doc | docs |
| PSRAM | none (FN8 = 8 MB in-package flash, no PSRAM) | doc | esp32-s3-datasheet |
| Battery | 1500 mAh, read through an ADC on G10 (divider ratio 2.0) | doc + src | docs, M5Unified `Power_Class.inl` |
| Battery note | Docs changelog 2026-07-13: capacity changed from 1750 mAh to 1500 mAh. Earlier units may have 1750 mAh. | doc | docs |
| Download mode | Power switch OFF, hold G0, connect USB-C, release after power-on | doc + hw | docs; hw 2026-12-05 |
| Leaving download mode | A USB reset (`idf.py flash`, `monitor`) can leave the chip in download mode (`boot:0x3 ... waiting for download`, blank screen). Unplug USB with the power switch OFF, then replug without G0. | hw | hw 2026-12-05 |
| macOS first connect | macOS asks to "Allow accessory to connect"; until allowed, no `/dev/cu.usbmodem*` appears | hw | hw 2026-12-05 |
| USB | ESP32-S3 built-in USB Serial/JTAG (no driver on macOS; `/dev/cu.usbmodem*`) | doc | esp32-s3-datasheet |

## Display: ST7789V2, 1.14", 240 x 135

| Signal | GPIO | Status | Source |
|---|---|---|---|
| Backlight (DISP_BL; doc also lists RGB LED PWR_EN) | G38 | doc + src | docs, m5gfx `cardputer_adv::backlight_gpio` |
| RST | G33 | doc + src | docs, m5gfx |
| RS / DC | G34 | doc + src | docs, m5gfx |
| DAT / MOSI | G35 | doc + src | docs, m5gfx |
| SCK | G36 | doc + src | docs, m5gfx |
| CS | G37 | doc + src | docs, m5gfx |
| Panel memory offset | x 52, y 40 (native 135x240, landscape via rotation 1) | src + hw | m5gfx `specs::cardputer::panel_st7789v2`; hw 2026-12-05 (border visible on all four edges) |

## Internal I2C bus: SDA G8, SCL G9 (I2C port 1)

| Device | Address | Status | Source |
|---|---|---|---|
| TCA8418RTWR keyboard controller (INT on G11) | 0x34 | doc + src | docs (pins), m5c (address, INT pin) |
| ES8311 audio codec | 0x18 | src | espp m5stack-cardputer driver readme |
| BMI270 IMU | 0x68 | src | espp m5stack-cardputer driver readme |

The first self-test on hardware should scan this bus and confirm all three addresses. Record the result here as **hw**.

## Keyboard (TCA8418)

- 56 keys wired as a **7-row x 8-column** matrix. Source: m5c `matrix(7, 8)`.
- KEY_EVENT_A byte: bit 7 = pressed, bits 6..0 = key number = row * 10 + col + 1. Source: TI datasheet, m5c.
- Remap to the logical 4 x 14 layout: logical row = col % 4, logical col = row * 2 + (col > 3). Source: m5c `remap()`. Implemented and unit-tested in `src/drivers/tca8418.hpp`.
- Logical layout (keycaps): `src/app/keymap.cpp`. Same keycaps as the original Cardputer.

## Audio: ES8311 codec + NS4150B amplifier

| Signal | GPIO | Status | Source |
|---|---|---|---|
| I2C SDA / SCL | G8 / G9 | doc | docs |
| SCLK (I2S BCK) | G41 | doc + src | docs, m5u speaker config |
| ASDOUT (mic data to the ESP32) | G46 | doc + src | docs, m5u mic config |
| LRCK (I2S WS) | G43 | doc + src | docs, m5u |
| DSDIN (speaker data from the ESP32) | G42 | doc + src | docs, m5u |

## Other peripherals

| Peripheral | Pins | Status | Source |
|---|---|---|---|
| microSD (SPI) | CS G12, MOSI G14, CLK G40, MISO G39 | doc + src | docs, m5u `_pin_table_sd` |
| IR transmitter | G44 (also the S3's UART0 RX, `U0RXD`; free because the console uses USB). Active-high: a Samsung TV responded, so the signal isn't inverted. | doc + sch + hw | docs, stamps3 schematic (`G44/Rx`, `U0RXD`); hw 2026-12-05 |
| Grove HY2.0-4P (PORT.CUSTOM) | G2 (yellow), G1 (white), 5V, GND | doc + src | docs, m5u `_pin_table_i2c_ex_in` |
| RGB LED data | G21 (unconfirmed) | src | m5u `_pin_table_other0`; not in the docs pin map |

## Open questions (resolve on hardware, then update the table)

- [ ] I2C scan finds 0x18, 0x34, 0x68 on G8/G9.
- [ ] The TCA8418 remap gives the right key for every keycap (type every key in the hello app). **Partial, hw 2026-12-05:** letters, numbers, Shift, Backspace, Enter and most symbols (plain and shifted) correct. Still to check: Tab, Fn, Ctrl, Opt, Alt. The hello app ignores these keys without showing them, so it needs a key indicator before they can be tested.
- [x] Display offset and rotation: the hello app's 1-pixel orange border shows on all four edges. **hw 2026-12-05.**
- [x] IR LED on G44 is active-high and a Samsung TV (cruise cabin, remote AA59-00817A) responds to the `src/drivers/samsung_ir.hpp` codes. **hw 2026-12-05.** Where the LED sits on the case is still unknown (a phone camera shows it flashing).
- [x] Microphone (ES8311 through M5Unified `M5.Mic`, 16 kHz): the `mic` spectrum screen responds to sound, and levels fit its -90 to -10 dBFS range at M5Unified's default gain. **hw 2026-12-05.**
- [x] Full-duplex audio (`sonar`): one I2S port at 48 kHz, BCLK G41, WS G43, DOUT G42, DIN G46, ES8311 set up for both directions (firmware `EspDuplex`). **hw 2026-12-05:** locks and holds the same lag for minutes (once the audio ran on its own task), both I2S slots carry the mic, and the speaker is ~12 dB stronger at 11-16 kHz than 16-19.5 kHz. At 0 dB mic gain the direct path returns ~0.7% of the played amplitude, so the sonar defaults to +24 dB gain and 50% volume (~30% input, no clipping). A waving hand lights orange at its distance and also further out (shadowing, bounce paths); see docs/SONAR.md. Still to confirm: the averaged, windowed score and the `alarm` app on the device.
- [x] WiFi STA + ICMP ping (`ping`): joins an open network via `esp_wifi`, gets DHCP, and streams live ICMP echo replies to `8.8.8.8` via `esp_ping` (`WIFI_PS_NONE`). **hw 2026-12-06.**
- [ ] RGB LED on G21.
- [ ] Battery reading is plausible at full charge, and whether this unit is 1500 or 1750 mAh.
