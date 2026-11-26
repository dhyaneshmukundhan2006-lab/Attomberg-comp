# Wiring and mechanical integration

## 1. Pin map

All pin assignments live in `include/config.h`. The defaults target an ESP32
DevKit (ESP32-WROOM-32, 38 pins).

| ESP32 pin | Direction | Connects to | Notes |
| --- | --- | --- | --- |
| GPIO26 | out | Stepper driver `STEP` | 3.3 V logic, ~10 µs pulse |
| GPIO27 | out | Stepper driver `DIR` | 3.3 V logic |
| GPIO14 | out | Stepper driver `EN` | Active low; LOW = enabled (holding torque) |
| GPIO33 | in | Home switch → GND | Internal pull-up, debounced in firmware |
| GPIO13 | out | ESC signal | 50 Hz, 1000–2000 µs |
| GPIO2 | out | Onboard LED | Status indication |
| GPIO16 | in | LD2450 `TX` | UART2 RX, 256000 baud |
| GPIO17 | out | LD2450 `RX` | UART2 TX (only used for module config) |

Deliberately avoided: GPIO0, 2, 5, 12, 15 are strapping pins (GPIO2 is only
used for the LED, which cannot disturb boot); GPIO34–39 have no internal
pull-ups, so the home switch is on GPIO33.

**Do not** put the home switch on GPIO34–39 unless you add an external 10 kΩ
pull-up — `INPUT_PULLUP` silently does nothing there.

## 2. Power

```
        24 V PSU ──┬── stepper driver VMOT (with 100 µF electrolytic close by)
                   │
                   └── 12 V step-down ── ESC / fan
                                        │
                                        └── 5 V buck ── ESP32 VIN, LD2450 5 V
```

* Stepper and ESC share **one ground** with the ESP32. A missing common ground
  is the most common cause of "random steps" and "ESC will not arm".
* Add a fuse on the 24 V feed sized for the stepper driver (typically 2–3 A
  for a NEMA17 at 1 A/phase).
* The LD2450 draws ~100 mA peaks at 5 V. Power it from the 5 V rail, not from
  the ESP32's 3.3 V regulator.
* Keep the radar's UART wires short (< 30 cm) or twisted with a ground return.
* If the ESC has a BEC, do **not** parallel it with the 5 V buck. Either use
  the BEC alone (check it can supply the ESP32 + radar) or cut the red wire.

## 3. Stepper driver

| Driver setting | Value |
| --- | --- |
| Microsteps | 16 (must match `MOTOR_MICROSTEPS` in `config.h`) |
| Current | Start at 60–70 % of the motor rating; the head only needs torque for panning |
| Decay / interpolation | Defaults are fine |

The firmware keeps `EN` low, so the motor is always energised and the head
cannot be blown around by its own airflow. If the driver gets hot in a static
position, that is normal holding current — lower the current limit rather than
disabling the driver (a de-energised head drifts and loses its reference).

**Mechanical reduction matters.** With 16 microsteps and a 2:1 belt, one head
degree is 17.8 microsteps. Direct drive would be half that, and the stepper's
detent torque alone may not hold a large head. 2:1 to 3:1 with a GT2 belt is a
good starting point.

## 4. ESC / BLDC fan

The ESC expects a standard RC servo signal:

| Throttle | Pulse |
| --- | --- |
| Off | 1000 µs |
| Just spinning | ~1060 µs |
| Full | 1940 µs |

Firmware behaviour:

1. On boot the signal is held at 1000 µs for 3 s (`ESC_ARM_MS`) so the ESC arms.
2. Throttle is slew limited: 80 %/s up, 250 %/s down (`config.h`).
3. `fan 0` produces exactly 1000 µs, not "minimum throttle".

Most ESCs beep during arming. If it keeps beeping, the ESP32 is not outputting
a valid signal (check the pin, the common ground, and that the ESC is powered
before or together with the ESP32).

> If your ESC is opto-isolated, it has no BEC and needs its own 5 V supply for
> the logic side. Read its datasheet before connecting anything.

## 5. HLK-LD2450 mounting

* Mount the radar on the **top of the fan head**, rigidly, with its boresight
  parallel to the airflow and at roughly chest height (1.0–1.4 m).
* The module's own frame: `+y` points away from the antenna, `+x` to the
  right when looking in the `+y` direction. If you mount it rotated 180°, use
  `invert radar 1`.
* The LD2450 needs ~1 s after power-up before it produces stable frames. The
  firmware tolerates this; `status` shows `ok=0` until the first good frame.
* Keep the radar away from the fan motor and metal blades: 24 GHz reflections
  from spinning blades create phantom micro-targets. Plastic standoffs and a
  few centimetres of clearance are usually enough.

## 6. Home switch

* Mount a microswitch or optical endstop so it closes when the head is at the
  **low-angle end** of travel (default −80°).
* A cam on the rotating part should actuate it. Make the cam long enough that
  the switch stays closed for a few degrees — the firmware debounces for 8 ms
  and re-approaches at 4 °/s.
* Wire `COM` to GND, `NO` to GPIO33.
* The switch must release before the mechanical hard stop, with at least 2–3°
  of margin. The firmware's soft limits are the primary protection; the switch
  is a reference, not a limit.

## 7. Mechanical safety

A motorised fan head is a pinch hazard and a tipping hazard.

* **Balance the head.** A stepper holding a nose-heavy head will buzz and lose
  steps. Add a counterweight or move the pivot to the centre of mass.
* **Strain-relieve every cable** that crosses the rotating joint. A cable that
  tightens at ±80° will eventually unplug the radar or short the motor supply.
* **Leave mechanical end stops** a few degrees beyond the software limits.
* **Fuse the motor supply** and use a keyed or latching connector so the fan
  cannot be powered with the ESP32 unpowered (an unpowered ESP32 leaves the
  driver inputs floating).
* Do not run the fan with the head cover removed during development; the
  stepper can move suddenly as soon as tracking acquires a target.

## 8. First power-up checklist

1. Power the ESP32 alone (USB). Confirm the LED blinks and the console appears.
2. Power the stepper driver. Confirm the head does not move until the console
   prints `homing pan axis...`, then verify it moves **towards** the switch.
   If it moves away, set `HOME_SEEK_DIR` in `config.h` to `+1` and rebuild, or
   swap one motor coil pair (never swap `DIR` in firmware for this — the
   reference point is physical).
3. Let homing finish; `status` must show `homed: yes`.
4. Test `aim 0`, `aim -30`, `aim 30` and watch the soft limits.
5. Power the ESC with the fan blades clear. Confirm the 3 s arming pause, then
   `fan 20` and check that the fan spins slowly and stops on `fan 0`.
6. Only then connect the radar and try `mode auto`.

## 9. Bill of materials (reference)

| Qty | Part |
| --- | --- |
| 1 | ESP32 DevKit V1 / WROOM-32 |
| 1 | HLK-LD2450 |
| 1 | NEMA17 stepper (1.8°, 0.9–1.7 A) |
| 1 | A4988 / DRV8825 / TMC2209 carrier |
| 1 | GT2 belt + 20T/40T pulleys (or 2:1 gear set) |
| 1 | Microswitch / optical endstop |
| 1 | BLDC pedestal fan + matching ESC |
| 1 | 24 V / 3 A supply, 12 V buck, 5 V buck |
| 1 | 100 µF electrolytic (motor supply), 470 µF (ESC supply) |
| — | 20 AWG motor wire, 22 AWG signal wire, ferrules, fuse holder |
