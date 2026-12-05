# One entry point for people and agents. `make help` lists targets.
#
# Host targets (simulator, tests, lint) are Bazel (MODULE.bazel). They run
# inside the Nix dev shell (flake.nix) automatically unless you are already in
# it (direnv) or Nix is not installed.
# Firmware targets use the pinned ESP-IDF installed by `make idf-setup`, and also
# run inside the dev shell (ESP-IDF 6 expects cmake/ninja on PATH).

SHELL := /bin/bash
.DEFAULT_GOAL := help

NIX := $(if $(IN_NIX_SHELL),,$(if $(shell command -v nix 2>/dev/null),nix develop --command,))
BAZEL = $(NIX) bazel
FW_BUILD := build/firmware
FW_ELF := $(FW_BUILD)/cardputer_adv_bringup.elf
SHA256 := $(if $(shell command -v sha256sum 2>/dev/null),sha256sum,shasum -a 256)
OUT := out

IDF_VERSION := $(shell tr -d '[:space:]' < .idf-version)
IDF_DIR ?= $(HOME)/esp/esp-idf-$(IDF_VERSION)
# ESP-IDF 6 expects cmake/ninja on PATH; the Nix dev shell provides them.
# ESP-IDF runs `git describe` only when CMake configures, so after an
# incremental build the version on screen could lag the tree (e.g. no -dirty).
# Passing it on every call makes idf.py reconfigure whenever it changes.
FW_VERSION := $(or $(shell git describe --always --tags --dirty 2>/dev/null),unknown)
WIFI_CONFIG_PRESENT := $(if $(wildcard firmware/wifi_config.local.hpp),1,0)
idf = $(NIX) bash -c 'source "$(IDF_DIR)/export.sh" >/dev/null && \
      idf.py -C firmware -B $(FW_BUILD) -D SDKCONFIG=$(CURDIR)/$(FW_BUILD)/sdkconfig \
      -D PROJECT_VER=$(FW_VERSION) -D WIFI_CONFIG_PRESENT=$(WIFI_CONFIG_PRESENT) $(1)'
PORT ?= $(firstword $(wildcard /dev/cu.usbmodem*) $(wildcard /dev/ttyACM*))

FORMAT_FILES := $(shell find src test firmware/main -name '*.cpp' -o -name '*.hpp')

.PHONY: help check check-fast host e2e snapshot goldens boundaries \
        format format-check fw fw-clean fw-size fw-hash flash flash-clean monitor \
        sdkconfig-sync idf-setup idf-check sonar-record sonar-analyze clean

help:
	@echo "make check-fast  bazel test //...: boundaries, format, host build, unit & e2e tests"
	@echo "make check       check-fast + firmware build"
	@echo "make snapshot    render e2e scenarios to $(OUT)/ (1x and 4x PNGs)"
	@echo "make goldens     accept current renders as the new golden images"
	@echo "make format      clang-format our sources"
	@echo "make idf-setup   install the pinned ESP-IDF (once per machine, or after a Python change)"
	@echo "make fw          build firmware (incremental)"
	@echo "make fw-clean    build firmware from an empty build dir: nothing stale"
	@echo "make flash       flash firmware to PORT=$(or $(PORT),<none found>)"
	@echo "make flash-clean fw-clean, then flash"
	@echo "make monitor     serial monitor on PORT"
	@echo "make sonar-record NAME=x   record sonar frames over USB (guided); sonar-analyze NAME=x"

# `bazel test //...` includes the boundary and format checks (//scripts:*).
check-fast:
	$(BAZEL) test //...
check: check-fast fw

host:
	$(BAZEL) build //...

e2e:
	$(BAZEL) test //test/e2e/...

snapshot:
	$(BAZEL) run //test/e2e:snapshot

goldens:
	$(BAZEL) run //test/e2e:update_goldens

boundaries:
	@scripts/check-boundaries.sh

format:
	$(NIX) clang-format -i $(FORMAT_FILES)

format-check:
	@$(NIX) scripts/check-format.sh

idf-setup:
	$(NIX) scripts/setup-idf.sh

idf-check:
	@test -f "$(IDF_DIR)/export.sh" || { echo "ESP-IDF $(IDF_VERSION) not found at $(IDF_DIR); run make idf-setup"; exit 1; }

# ESP-IDF only applies sdkconfig.defaults when it creates the sdkconfig, so
# an edit to the defaults is silently ignored by an existing build dir. Drop
# the generated sdkconfig whenever the defaults are newer, so it is rebuilt.
sdkconfig-sync:
	@if [ -f $(FW_BUILD)/sdkconfig ] && [ firmware/sdkconfig.defaults -nt $(FW_BUILD)/sdkconfig ]; then \
	  echo "firmware/sdkconfig.defaults changed: regenerating $(FW_BUILD)/sdkconfig"; \
	  rm -f $(FW_BUILD)/sdkconfig; \
	fi

fw: idf-check sdkconfig-sync
	$(call idf,build)
	@$(MAKE) --no-print-directory fw-size fw-hash

fw-size: idf-check
	@$(call idf,size) | tail -n 12

# The device shows the same digits as "img ..." on screen and logs them at boot.
fw-hash:
	@echo "image hash: $$($(SHA256) $(FW_ELF) | cut -c1-8)  (the device shows \"img <hash>\")"

flash: idf-check sdkconfig-sync
	@test -n "$(PORT)" || { echo "No device found; plug in the Cardputer or pass PORT=..."; exit 1; }
	$(call idf,-p $(PORT) flash)
	@$(MAKE) --no-print-directory fw-hash

# Clean variants: delete the firmware build dir first, so no state from an
# earlier build (CMake cache, sdkconfig, objects) can leak into the image.
# About a minute, versus seconds for an incremental build.
fw-clean:
	rm -rf $(FW_BUILD)
	@$(MAKE) --no-print-directory fw

flash-clean:
	@test -n "$(PORT)" || { echo "No device found; plug in the Cardputer or pass PORT=..."; exit 1; }
	rm -rf $(FW_BUILD)
	@$(MAKE) --no-print-directory flash

monitor: idf-check
	@test -n "$(PORT)" || { echo "No device found; plug in the Cardputer or pass PORT=..."; exit 1; }
	$(call idf,-p $(PORT) monitor)

# Sonar recordings (docs/SONAR.md): record raw frames over USB with guided
# movements, then analyse them. NAME names the recording (out/sonar/NAME.npz).
NAME ?= room
SONAR_PY := $(if $(shell command -v nix 2>/dev/null),nix develop .\#sonar --command,) python3
sonar-record:
	$(SONAR_PY) scripts/sonar_record.py $(NAME) $(if $(PORT),--port $(PORT),) $(ARGS)
sonar-analyze:
	$(SONAR_PY) scripts/sonar_analyze.py $(NAME) $(ARGS)

clean:
	rm -rf build $(OUT)
	-$(BAZEL) clean
