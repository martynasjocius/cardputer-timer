# Cardputer Timer

A simple countdown timer and stopwatch for the
[M5Stack Cardputer](https://docs.m5stack.com/en/core/Cardputer), built with
PlatformIO and the Arduino framework.

- **Countdown**: set 1–99 minutes (default 2:00), plays a short chime at 0:00
- **Stopwatch**: counts up, with pause and reset
- **Minute chime** (optional): a short tone each full minute of running time
- Adjustable volume and screen brightness
- Battery indicator (shows **USB** while connected to a computer; see below)
- Settings persist across reboots

Developed and tested on the Cardputer-ADV. The original Cardputer uses the
same display and should work too; if the screen comes up rotated, press **R**.

## Keys

| Key | Action |
|---|---|
| Enter / Space | Start / pause / resume |
| Del | Reset |
| M | Switch mode (countdown / stopwatch) while not running |
| 0–9 | Countdown: type the minutes while stopped (`1`, `5` → 15:00) |
| ↑ / ↓ (`;` / `.`) | Countdown: +1 / −1 minute |
| → / ← (`/` / `,`) | Countdown: +5 / −5 minutes |
| C | Minute chime on / off |
| `-` / `=` | Volume down / up |
| `[` / `]` | Brightness down / up |
| B | Preview the alarm sound |
| R | Rotate the screen 90° |

The arrow keys work without holding Fn.

## Display

- Countdown digits are slate blue; stopwatch digits are gold.
- Paused shows grey; a finished countdown shows coral.
- In countdown mode, a small **total** readout at the top shows the time since
  the timer was started. It keeps running through pauses and after the
  countdown ends, and resets on the next start.

## Battery indicator

The Cardputer has no battery-management chip, so the charge level is estimated
from the battery voltage. While charging, the charger holds the battery at its
charging voltage, which would always read as 100%. The real charge level
cannot be measured while charging, and charging itself cannot be detected.

What can be detected is a connection to a computer: while connected, the
indicator shows a lightning bolt and **USB** instead of a percentage. Wall
chargers and power banks can't be detected this way, so with those the
indicator shows the voltage estimate (usually 100%).

## Building and flashing

Install [PlatformIO Core](https://docs.platformio.org/en/latest/core/installation/index.html),
for example with `pipx install platformio` or `uv tool install platformio`. Then
connect the Cardputer over USB and run:

```sh
pio run -t upload
```

The first build downloads the ESP32-S3 toolchain and framework (about 1–2 GB).
Later builds take seconds.

On Linux, your user needs access to the serial port. Add yourself to the
`uucp` group (Arch) or the `dialout` group (Debian/Ubuntu), then log out and
back in:

```sh
sudo usermod -aG uucp $USER     # or: dialout
```

PlatformIO also recommends installing its
[udev rules](https://docs.platformio.org/en/latest/core/installation/udev-rules.html).

## Customizing

Everything is in `src/main.cpp`:

- `kAlarm` and `kChime`: the alarm melody and the minute chime, as
  `{frequency Hz, duration ms}` pairs
- `kSlate`, `kYellow`, `kCoral`: digit colours (RGB565)
- `kVolumeLevels`, `kBrightLevels`: the volume and brightness steps
- `kDefaultMinutes`: the default countdown length

## License

[MIT](LICENSE) © 2026 Martynas Jocius
