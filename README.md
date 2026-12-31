# ESP32-C6-LCD-1.47 (ESP-IDF 6.0) Hello World

Minimal ESP-IDF project for the Waveshare `ESP32-C6-LCD-1.47` board that initializes the onboard ST7789 display and renders two-line text:

- `Hello`
- `World`


![Logo](images/9802cac7-b43f-4252-8037-f632462de7f7.jpeg)

3D clock version: 
![Logo](images/b379909d-610e-4665-80d7-3622098bad63.jpeg)


## Hardware

- Board: Waveshare `ESP32-C6-LCD-1.47` (non-touch)
- Display: `172x320` ST7789 (SPI)
- USB: `/dev/ttyACM0` (example)

## ESP-IDF Version

- Target framework: `ESP-IDF 6.0`
- Target chip: `esp32c6`

## Project Layout

- `main/main.c`: LCD initialization + text rendering
- `Makefile`: convenience wrapper around `idf.py`
- `CMakeLists.txt`: ESP-IDF project entry

## Onboard LCD Pin Mapping (Waveshare)

Configured in `main/main.c`:

- `SCLK = GPIO7`
- `MOSI = GPIO6`
- `MISO = GPIO5`
- `CS   = GPIO14`
- `DC   = GPIO15`
- `RST  = GPIO21`
- `BL   = GPIO22`

## Build / Flash / Monitor

You can use either `idf.py` directly or the included Makefile.

### With Makefile

```bash
make set-target TARGET=esp32c6
make build
make flash PORT=/dev/ttyACM0
make monitor PORT=/dev/ttyACM0
```

### With idf.py

```bash
idf.py set-target esp32c6
idf.py build
idf.py -p /dev/ttyACM0 flash
idf.py -p /dev/ttyACM0 monitor
```

## Notes

- `sdkconfig` is included to keep known-good board settings.
- If your board variant differs (for example touch model), display driver/init sequence may need adjustment.
