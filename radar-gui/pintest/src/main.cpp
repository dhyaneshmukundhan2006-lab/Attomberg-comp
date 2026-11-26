// -----------------------------------------------------------------------------
// All-pin test - 50 % duty square wave on every usable ESP32 GPIO
//
// Probe any pin with an LED + 330 ohm to GND (flashes 2 Hz) or a meter (reads
// about 1.65 V DC). The three stepper pins are in the list too, so a wired-up
// box ticks twice a second - that is the end-to-end proof.
//
// Left out on purpose:
//   GPIO1 / GPIO3    UART0 TX/RX - toggling them kills the serial log
//   GPIO6 - GPIO11   internal SPI flash - driving them crashes the board
//   GPIO34 - GPIO39  INPUT ONLY on the ESP32, they cannot be driven at all
//
// Flash with:  pio run -d pintest -t upload --upload-port COM8
// Back to the real firmware afterwards:
//              pio run -t upload --upload-port COM8
// -----------------------------------------------------------------------------

#include <Arduino.h>

// Stepper pins first, then every other output-capable GPIO.
static const int8_t PINS[] = {14, 27, 26,                            // PUL, DIR, ENA
                              0, 2, 4, 5, 12, 15, 16, 17, 18, 19,
                              21, 22, 23, 25, 32, 33};
static constexpr uint8_t PIN_COUNT = sizeof(PINS) / sizeof(PINS[0]);

static constexpr uint32_t HALF_PERIOD_MS = 250;   // 250 ms high + 250 ms low = 2 Hz

void setup() {
  Serial.begin(115200);
  delay(300);
  Serial.println();
  Serial.println("=== all-pin test: 50% duty at 2 Hz ===");
  Serial.print("[pintest] toggling:");
  for (uint8_t i = 0; i < PIN_COUNT; i++) {
    pinMode(PINS[i], OUTPUT);
    digitalWrite(PINS[i], LOW);
    Serial.printf(" %d", (int)PINS[i]);
  }
  Serial.println();
  Serial.println("[pintest] idle: 34-39 (input only), 1/3 (UART), 6-11 (flash)");

  pinMode(2, OUTPUT);
}

void loop() {
  static bool     level = false;
  static uint32_t lastBeat = 0;
  static uint32_t edges = 0;

  level = !level;
  for (uint8_t i = 0; i < PIN_COUNT; i++) {
    digitalWrite(PINS[i], level ? HIGH : LOW);
  }
  delay(HALF_PERIOD_MS);

  if (level) edges++;

  const uint32_t now = millis();
  if (now - lastBeat >= 5000) {
    lastBeat = now;
    Serial.printf("[pintest] level=%d edges=%lu pins=%u\n",
                  level ? 1 : 0, (unsigned long)edges, (unsigned)PIN_COUNT);
  }
}
