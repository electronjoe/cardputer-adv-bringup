# Reference material

Start with **[HARDWARE.md](HARDWARE.md)**. It lists every pin, address and part, and each fact cites its source.

## Downloaded documents (`resources/vendor/`, gitignored)

`scripts/fetch-resources.sh` downloads the PDFs listed in [manifest.tsv](manifest.tsv). It also writes a `.txt` copy of each PDF, so you can grep it.
- Checksums are pinned in the manifest. If upstream changes a document, the script warns you.
- After reviewing the change, re-pin with `--pin`.
- The PDFs are copyrighted, so they are not committed to the repo.

| Name | What | Use it for |
|---|---|---|
| `cardputer-adv-docs-page` | M5 docs page as a PDF (specs, pin map, changelog) | pins, download mode, revisions |
| `cardputer-adv-schematic` | Cardputer ADV schematic v1.0 | anything electrical |
| `stamps3-schematic` | Stamp-S3 module schematic v0.3.3 | module-level pins, boot strapping |
| `cardputer-adv-product-sheet` | Short product sheet | quick specs |
| `esp32-s3-datasheet` | Espressif ESP32-S3 datasheet | electrical limits, strapping pins, memory |
| `esp32-s3-trm` | ESP32-S3 Technical Reference Manual (large) | peripheral registers (grep the .txt) |
| `tca8418-datasheet` | TI TCA8418 keypad scanner | keyboard registers and the event FIFO |
| `bmi270-datasheet` | Bosch BMI270 IMU | IMU configuration |

**Still to source:** ES8311 (codec), NS4150B (amplifier) and ST7789V2 (display). There is no stable official URL for these yet. M5GFX and M5Unified already drive these chips, so their source is the practical reference.

## Library source (pinned git submodules)

| Path | Version | Use it for |
|---|---|---|
| `third_party/M5GFX` | 0.3.1 | drawing API (`LGFXBase.hpp`), fonts, board detection and panel setup (`src/board_detect/m5/`) |
| `third_party/M5Unified` | 0.3.1 | power, speaker, mic, IMU, buttons, internal I2C (`M5.In_I2C`) |

## Online references (not mirrored)

- ESP-IDF docs, for the version in `.idf-version`: https://docs.espressif.com/projects/esp-idf/en/v6.1.1/esp32s3/
- M5 Cardputer ADV docs: https://docs.m5stack.com/en/core/Cardputer-Adv
- M5Cardputer library, which has the reference keyboard driver: https://github.com/m5stack/M5Cardputer
