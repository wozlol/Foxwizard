// Sidecar button test: the Bluetooth side's BOOT button lights its WS2812 white while held, dark when let go.
// Each press and release also prints on its USB serial port. ESP32-S3 SuperMini, WS2812 on GPIO48, BOOT on GPIO0.
// Flashing it replaces the Bluetooth side's firmware: put that back afterward from Firmware/foxwizard-bluetooth-*-full.bin at 0x0.

constexpr uint8_t PIN_BOOT = 0;
constexpr uint8_t PIN_RGB = 48;
constexpr uint8_t WHITE = 60; // of 255, bright enough to see, easy on the eyes

void setup() {
  Serial.begin(115200);
  pinMode(PIN_BOOT, INPUT_PULLUP);
  rgbLedWrite(PIN_RGB, 0, 0, 0);
}

void loop() {
  static bool was = false;
  const bool down = digitalRead(PIN_BOOT) == LOW;
  if (down != was) {
    was = down;
    rgbLedWrite(PIN_RGB, down ? WHITE : 0, down ? WHITE : 0, down ? WHITE : 0);
    Serial.println(down ? "BOOT pressed" : "BOOT let go");
  }
  delay(5);
}
