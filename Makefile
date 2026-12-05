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
OUT := out

IDF_VERSION := $(shell tr -d '[:space:]' < .idf-version)
IDF_DIR ?= $(HOME)/esp/esp-idf-$(IDF_VERSION)
# ESP-IDF 6 expects cmake/ninja on PATH; the Nix dev shell provides them.
idf = $(NIX) bash -c 'source "$(IDF_DIR)/export.sh" >/dev/null && \
      idf.py -C firmware -B $(FW_BUILD) -D SDKCONFIG=$(CURDIR)/$(FW_BUILD)/sdkconfig $(1)'
PORT ?= $(firstword $(wildcard /dev/cu.usbmodem*) $(wildcard /dev/ttyACM*))

FORMAT_FILES := $(shell find src test firmware/main -name '*.cpp' -o -name '*.hpp')

.PHONY: help check check-fast host e2e snapshot goldens boundaries \
        format format-check fw fw-size flash monitor idf-setup idf-check clean

help:
	@echo "make check-fast  bazel test //...: boundaries, format, host build, unit & e2e tests"
	@echo "make check       check-fast + firmware build"
	@echo "make snapshot    render e2e scenarios to $(OUT)/ (1x and 4x PNGs)"
	@echo "make goldens     accept current renders as the new golden images"
	@echo "make format      clang-format our sources"
	@echo "make idf-setup   install the pinned ESP-IDF (once per machine, or after a Python change)"
	@echo "make fw          build firmware"
	@echo "make flash       flash firmware to PORT=$(or $(PORT),<none found>)"
	@echo "make monitor     serial monitor on PORT"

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

fw: idf-check
	$(call idf,build)
	@$(MAKE) --no-print-directory fw-size

fw-size: idf-check
	@$(call idf,size) | tail -n 12

flash: idf-check
	@test -n "$(PORT)" || { echo "No device found; plug in the Cardputer or pass PORT=..."; exit 1; }
	$(call idf,-p $(PORT) flash)

monitor: idf-check
	@test -n "$(PORT)" || { echo "No device found; plug in the Cardputer or pass PORT=..."; exit 1; }
	$(call idf,-p $(PORT) monitor)

clean:
	rm -rf build $(OUT)
	-$(BAZEL) clean
