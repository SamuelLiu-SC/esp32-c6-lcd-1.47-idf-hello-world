# GNU Make wrapper for ESP-IDF 6.0 (CMake + idf.py)
# Usage examples:
#   make build
#   make flash PORT=/dev/ttyACM0
#   make monitor PORT=/dev/ttyACM0
#   make flash-monitor PORT=/dev/ttyACM0

IDF_PY ?= idf.py
TARGET ?= esp32c6
PORT ?= ttyACM0
BAUD ?= 460800

PORT_ARG := $(if $(PORT),-p $(PORT),)
BAUD_ARG := $(if $(BAUD),-b $(BAUD),)

.PHONY: help all build flash monitor flash-monitor menuconfig clean fullclean reconfigure size set-target erase-flash

help:
	@echo "ESP-IDF 6.0 Makefile wrapper"
	@echo ""
	@echo "Targets:"
	@echo "  make build"
	@echo "  make flash PORT=/dev/ttyACM0"
	@echo "  make monitor PORT=/dev/ttyACM0"
	@echo "  make flash-monitor PORT=/dev/ttyACM0"
	@echo "  make menuconfig"
	@echo "  make clean | fullclean | reconfigure | size | erase-flash"
	@echo "  make set-target TARGET=esp32c6"

all: build

build:
	$(IDF_PY) build

flash:
	$(IDF_PY) $(PORT_ARG) $(BAUD_ARG) flash

monitor:
	$(IDF_PY) $(PORT_ARG) monitor

flash-monitor:
	$(IDF_PY) $(PORT_ARG) $(BAUD_ARG) flash monitor

menuconfig:
	$(IDF_PY) menuconfig

clean:
	$(IDF_PY) clean

fullclean:
	$(IDF_PY) fullclean

reconfigure:
	$(IDF_PY) reconfigure

size:
	$(IDF_PY) size

set-target:
	$(IDF_PY) set-target $(TARGET)

erase-flash:
	$(IDF_PY) $(PORT_ARG) erase-flash