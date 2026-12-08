# Metasshole

### Meta === asshole

_So you wanna know when a metasshole wearing Meta AI glasses is nearby ..._

A compact ESP32-based alert device that scans for a specific Bluetooth Low Energy (BLE) target and notifies you with an OLED display and haptic feedback.

![metassholeVsFlipperZero](./media/metassholeVsFlipperZero.jpg)

### 📺 &nbsp; <a href="https://odysee.com/@geist:1/metasshole:8" style="text-decoration:underline;">Video on Odysee</a> &nbsp; 📺

## What It Does

- Continuously scans for Meta and HeyCyan devices using BLE advertisement signatures.
- Displays the target's name, MAC address, and RSSI signal strength on a small OLED.
- Triggers haptic feedback when the target is detected.
- Provides button controls for OLED power, scanning pause/resume, and deep sleep/wake.

> [!WARNING]
> This firmware is a passive BLE scanner and alert device only. It does not transmit or jam signals.
> The original project was inspired by wireless jamming hardware, which is illegal in many jurisdictions.
> 
> Old jammer source files remain in the `archive/` directory for reference but are **not compiled** into the active build.
---

## Hardware

- **ESP32** (tested on **[Adafruit HUZZAH32](https://www.adafruit.com/product/3405)** / `featheresp32`)
- **[Adafruit FeatherWing OLED](https://www.adafruit.com/product/4650)** (128x64, I2C)
- **[DRV2605L](https://www.adafruit.com/product/2305)** haptic motor controller
- **[Vybronics VC1234B016F](https://www.vybronics.com/coin-vibration-motors/with-brushes/v-c1234b016f)** ERM vibration motor

### Wiring

| Device      | SDA    | SCL    | Notes            |
| ----------- | ------ | ------ | ---------------- |
| OLED SH1107 | GPIO23 | GPIO22 | I2C              |
| DRV2605L    | GPIO23 | GPIO22 | shared I2C bus   |
| Button A    | —      | GPIO15 | momentary to GND |
| Button B    | —      | GPIO32 | momentary to GND |
| Button C    | —      | GPIO14 | momentary to GND |

### Button Controls

All buttons are active-low and debounced. Press and release a button once per action.

| Button | Behavior |
| ------ | -------- |
| **A** | Toggles the OLED on or off without stopping BLE scanning or haptic alerts. An active target automatically turns the display back on. |
| **B** | Pauses or resumes scanning ("hunting"). While paused, the OLED shows `Waiting for Input...` when the display is on. |
| **C** | Stops scanning and haptic feedback, shows a centered `Hibernating` message for about 1.1 seconds, turns off the OLED, and enters deep sleep. Press **C** again to wake and restart the device. A centered `Waking` message appears for about 1.1 seconds, then the OLED turns off until Button **A** is pressed or a target is detected. |

---

## Configuration

Edit `src/main.cpp` to configure the public MAC prefixes (OUIs) and case-insensitive device-name hints. Edit `src/glasses_detect.cpp` to configure advertisement-payload signatures:

- Meta Platforms (`0x01AB`), Meta Platforms Technologies (`0x058E`), and Luxottica (`0x0D53`) company IDs.
- Meta member service UUIDs `0xFEB7` and `0xFEB8`, plus the Quest-associated `0xFD5F`.
- HeyCyan SDK service UUID `7905FFF0-B5CE-4E99-A40F-4B1E122D00D0`, matched in full in 128-bit UUID lists and service data.

The highest-confidence signature in each advertisement determines the alert. Payload signatures work without a fixed MAC address, and UUID-only advertisements do not need manufacturer data. Bare `0x058E` company IDs and `0xFD5F` service UUIDs remain gated because they can match other Meta hardware. Other company IDs, service UUIDs, names, and public OUIs can still produce weak matches. Confidence reflects signature specificity, not device activity.

The experimental `META_RB_GLASS` token detector is enabled by default in `src/main.cpp`:

```cpp
bool enableExperimentalGlassesToken = true;
```

When present alongside a Meta company ID, the token un-gates the company record and produces a higher-confidence device detection. Its framing still requires field validation; set the flag to `false` to disable token matching.

Scanning is passive: the firmware does not transmit scan requests. Devices that only put identifying fields in scan responses can therefore be missed. Advertisement contents also vary by device model and state.

Enable `discoveryMode` to print every unmatched BLE device and its raw payload to Serial:

```cpp
bool discoveryMode = true;
```

---

## Haptic Profiles

The scanner supports multiple haptic alert profiles via `HAPTIC_PROFILE`:

| Profile | Behavior                                                                   |
| ------- | -------------------------------------------------------------------------- |
| `0`     | Original single Buzz 1 (effect 47), 1500 ms cooldown                       |
| `1`     | Stronger single Buzz 4 (effect 50), 1500 ms cooldown                       |
| `2`     | Triple burst of effect 50, 1500 ms cooldown                                |
| `3`     | Triple burst of effect 50, cooldown shortens as target gets closer         |
| `4`     | RTP mode: fixed intensity, simple on/off intervals while target is present |

Set the active profile:

```cpp
#define HAPTIC_PROFILE 4
```

### Profile 4 (RTP interval buzzer) tuning

```cpp
const uint8_t HAPTIC_RTP_INTENSITY = 0x40;     // 0x00-0x7F useful range
const unsigned long HAPTIC_RTP_PULSE_MS = 250; // on-time per buzz
const unsigned long HAPTIC_COOLDOWN_MS = 1500; // off-time between buzzes
```

Useful intensity values (from the [Adafruit DRV2605 example](https://raw.githubusercontent.com/adafruit/Adafruit_DRV2605_Library/master/examples/realtime/realtime.ino)):

- `0x00` = off
- `0x20` = gentle
- `0x40` = strong (default)
- `0x60`+ = likely maximum useful drive

Values above `0x7F` generally do not increase perceived strength and may saturate the motor/driver.

---

## Building and Uploading

This project uses [PlatformIO](https://platformio.org/):

```bash
pio run
pio run --target upload
```

Monitor Serial output:

```bash
pio device monitor
```

---

## Demo

When the configured BLE target is detected, the OLED shows:

```
!!TARGET IDENTIFIED!!
<target name>
<MAC address>
RSSI: <signal bar> <value>dBm
```

The haptic motor buzzes according to the active profile, and details are printed to Serial.

---

## Credits

- Original Blue Noise project: [Delivers/bluenoise](https://github.com/Delivers/bluenoise)
- Haptic driver: [Adafruit DRV2605 Library](https://github.com/adafruit/Adafruit_DRV2605_Library)
- OLED driver: [Adafruit SH110X Library](https://github.com/adafruit/Adafruit_SH110X)

## Follow up on

- https://github.com/soyboitech/beacons
- Can the board can be tracked? Does it advertise a fixed factory Bluetooth address?

## License

This project is licensed under the Apache License, Version 2.0. See [LICENSE](LICENSE) for the full text.

The archived jammer source files in `archive/` are derived from [Delivers/bluenoise](https://github.com/Delivers/bluenoise), also licensed under Apache-2.0.
