// Sidecar button test: the Bluetooth side's BOOT button lights its WS2812 white while held, dark when let go.
// ESP32-S3 SuperMini, WS2812 on GPIO48, BOOT on GPIO0. It prints nothing: Serial would be UART0 on the link's pins.
// Build with the Bluetooth side's own Tools settings (HARDWARE.md): ESP32S3 Dev Module, USB Mode USB-OTG (TinyUSB),
// USB CDC On Boot Disabled, Flash Size 4MB, PSRAM Disabled, Partition Scheme Default 4MB with spiffs. With USB CDC On Boot
// Enabled a print waits up to 2 s whenever the computer is not reading the port, which holds the light late.
// Flashing it replaces the Bluetooth side's firmware: put that back afterward from Firmware/foxwizard-bluetooth-*-full.bin at 0x0.

constexpr uint8_t PIN_BOOT = 0;
constexpr uint8_t PIN_RGB = 48;
constexpr uint8_t WHITE = 60; // of 255, bright enough to see, easy on the eyes

void setup() {
  pinMode(PIN_BOOT, INPUT_PULLUP);
  rgbLedWrite(PIN_RGB, 0, 0, 0);
}

void loop() {
  static bool was = false;
  const bool down = digitalRead(PIN_BOOT) == LOW;
  if (down != was) {
    was = down;
    const uint8_t v = down ? WHITE : 0;
    rgbLedWrite(PIN_RGB, v, v, v);
  }
  delay(5);
}
