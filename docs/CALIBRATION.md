# Calibration

Do these in order. Everything except `invert` and `limits` can be done from the
console; nothing is persisted until `save`.

---

## 0. Before you start

* The mechanism must be able to reach both soft limits without hitting a hard
  stop, and the home switch must be at the **low** end (`PAN_HOME_REF_DEG`).
* The fan should be off (`fan 0`) and the blades clear.
* `status` must show `homed: yes`. If not, fix homing first (`home`).

---

## 1. Steps per degree (`cal steps`)

The shipped value is a calculation, not a measurement:

```
steps_per_deg = motor_steps_per_rev × microsteps × gear_ratio / 360
              = 200 × 16 × 2 / 360
              = 17.78
```

It is wrong if the microstep DIP switches do not match, the belt slips, or the
reduction is not exactly 2:1.

**Procedure**

1. Put a pointer on the head and a protractor (or a printed paper arc) under it.
2. `aim -40`, wait for the head to settle.
3. Mark the pointer position.
4. `aim +40`, wait, and measure the actual swept angle with the protractor.
5. Correct:

```
new_steps_per_deg = old_steps_per_deg × (commanded_angle / measured_angle)
```

Example: commanded 80°, measured 76° → `17.78 × 80 / 76 = 18.72`.

6. `cal steps 18.72`, then repeat steps 2–4 to verify. Two iterations is
   usually enough.
7. `save`.

> Changing `steps/deg` reinterprets the current step count, so the reported
> angle changes if the head is not at the home position. Re-home after
> calibrating (`home`) to start from a clean reference.

If the measured angle is *negative* (the head moves the wrong way), use
`invert pan 1` instead of negating the calibration. That keeps the home
reference and the limits meaningful.

---

## 2. Hard limits (`limits`)

The firmware clamps every move to `[limitMin, limitMax]` and stops the pulse
generator at the same boundary.

1. `fan 0`.
2. `aim <candidate max>` in 5° steps until the head is ~5° short of the
   mechanical stop. Note that value.
3. Repeat towards the low end.
4. `limits <low> <high>` — e.g. `limits -72 68`.
5. `status` should show the same numbers, and `aim 90` must stop at `high`.
6. `save`.

Rules:

* `limitMin` can never be below `PAN_HOME_REF_DEG` (−80 by default); the home
  point is the low reference.
* If your switch is physically at +80°, set `PAN_HOME_REF_DEG = 80.0f` and
  `HOME_SEEK_DIR = +1` in `config.h` and rebuild, then mirror the limits.
* The sweep window is automatically clamped inside the hard limits.

---

## 3. Radar mounting offset (`offset`)

The firmware computes `bearing = atan2(x, y) + offset`. `offset` absorbs the
small rotation between the radar boresight and the fan's zero angle.

1. `mode auto`, `fan 0` (silent tracking).
2. Stand still **on the fan's centre line**, 2–3 m away.
3. Read `status`. The `target` line shows `a=` (raw bearing) and the target
   line of `status` also shows the applied offset.
4. Set `offset` to the negative of the reported angle:
   `offset -<reported a>`.
5. Re-check: with the person on the centre line, the head should point straight
   ahead and `a` should be ~0.
6. Walk left and right; the head should follow smoothly and stop at the limits
   rather than straining against them.
7. `save`.

Typical values are within ±10°. A large offset (e.g. ±90°) means the radar is
mounted sideways — fix the mount first, because the LD2450's field of view is
not symmetric.

---

## 4. Target selection and deadband

| Setting | Start | If… |
| --- | --- | --- |
| `target` | `nearest` | Two people keep swapping → `locked` |
| `target` | `centered` | You want the person most in front, regardless of distance |
| `deadband` | `2.5` | Head twitches while the person is still → raise to 4–5 |
| `deadband` | `2.5` | Head lags visibly behind a walking person → lower to 1.5 |
| `trackspeed` | `60` | Head overshoots and comes back → lower to 30–40 |
| `trackspeed` | `60` | Head cannot keep up across the room → raise (max 120) |

The low-pass filter (`AUTO_FILTER_ALPHA`, `config.h`) and the 120 ms minimum
command interval are deliberately conservative. Change them only after the
mechanical calibration is solid.

---

## 5. Manual sweep tuning

```
mode manual
sweep -55 55 35 800     # window, deg/s, dwell at each end
pattern linear
```

* **Speed** is the head's cruising speed; the axis still accelerates and
  decelerates at `PAN_ACC_DPS2`, so short sweeps feel slower than the number
  suggests. Increase the window or the speed if a short sweep feels sluggish.
* **Dwell** is measured from the moment the head is within 1.5° of the target,
  so a long dwell plus a short window produces a "step and stare" effect.
* **Stepped** mode uses `step` as the increment and `dwell` as the pause. A
  common setting is `step 15`, `dwell 1200`, `sweep -60 60 60 1200`.
* **Fixed** ignores the window and parks at `aim`.

`save` when the behaviour is right; it becomes the boot default.

---

## 6. Verifying homing repeatability

1. `home`, then `aim 0`. Note the physical pointer position.
2. `home` five times, commanding `aim 0` each time.
3. The pointer should return to the same spot within ±0.5°. If not:
   * the home cam is too short (switch releases before the slow approach),
   * the switch bounces (add a 100 nF capacitor across it),
   * the belt is loose or the motor current is too low (lost steps).

Repeatability better than 1° is plenty for a fan; the airflow cone is much
wider than that.
