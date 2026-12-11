# ComputerHog

Open source firmware for a road cycling GPS bike computer. It targets the Geoid CC700 Pro, an inexpensive
ESP32-S3 head unit with a 2.8" color touchscreen, and aims to match the core features of a Garmin Edge or
Wahoo ROAM: route navigation, Bluetooth heart rate, power and speed/cadence sensors, live ride metrics and
FIT recording, with a clean, readable interface.

Everything above the hardware layer also builds as a desktop simulator, so ride logic and the UI can be
developed and tested without the device.

Design: [docs/superpowers/specs/2026-12-11-computerhog-design.md](docs/superpowers/specs/2026-12-11-computerhog-design.md)

## Build and test (host)

Requires CMake 3.24+, Ninja and a C++20 compiler. The simulator also needs SDL2 (`libsdl2-dev`).

```bash
cmake -S . -B build -G Ninja
cmake --build build
ctest --test-dir build --output-on-failure
```
