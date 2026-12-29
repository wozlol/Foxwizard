#pragma once

// Checks the Arduino Tools settings for the USB host module (the RP2040-Zero in the Hella), so a first flash with a wrong one stops with the
// setting to change. The settings are listed at the top of the sketch.

#ifndef ARDUINO_ARCH_RP2040
#error Tools -> Board must be "Waveshare RP2040 Zero" (the Raspberry Pi Pico/RP2040 board package by Earle Philhower).
#endif

#ifndef ARDUINO_WAVESHARE_RP2040_ZERO
#error Tools -> Board must be "Waveshare RP2040 Zero". Another RP2040 board compiles but is set up for different hardware.
#endif

#ifndef USE_TINYUSB_HOST
#error Tools -> USB Stack must be "Adafruit TinyUSB Host (native)".
#endif

#if PICO_FLASH_SIZE_BYTES != 2097152
#error Tools -> Flash Size must be a 2MB option. This chip has 2 MB of flash.
#endif

#if (FS_END - FS_START) != 1048576
#error Tools -> Flash Size must be "2MB (Sketch: 1MB, FS: 1MB)". An update from the main brain waits in that 1 MB filesystem, with no filesystem every update is refused.
#endif

#if F_CPU != 200000000L
#error Tools -> CPU Speed should be the default, 200 MHz. The link and the DIN ports were measured there.
#endif
