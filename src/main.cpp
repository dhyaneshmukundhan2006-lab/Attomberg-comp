#include <Arduino.h>

#include "config.h"
#include "console.h"
#include "target_sweep.h"

TargetSweep app;
Console     console(app);

void setup() {
  Serial.begin(115200);
  delay(300);   // let the USB bridge settle so the banner is not lost
  Serial.println();
  Serial.printf("=== TargetSweep %s ===\n", TS_FW_VERSION);
  Serial.println("ESP32 + HLK-LD2450 + stepper pan + BLDC/ESC fan\n");

  app.begin();
  console.begin();
}

void loop() {
  app.update();     // 5 ms scheduler: radar, pan, fan, mode logic
  console.poll();   // serial console + optional telemetry
  delay(1);
}
