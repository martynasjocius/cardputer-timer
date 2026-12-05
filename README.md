# Cardputer Timer

A simple countdown timer and stopwatch for the
[M5Stack Cardputer](https://docs.m5stack.com/en/core/Cardputer).

![Cardputer Timer in stopwatch mode on a Cardputer-ADV](docs/cardputer-timer.jpg)

- Countdown and stopwatch modes
- Optional soft chime every minute
- Adjustable volume and brightness
- Battery indicator
- Remembers your settings

Developed on the Cardputer-ADV.

## Keys

| Key | Action |
|---|---|
| Enter | Start / pause |
| Del | Reset |
| M | Switch mode |
| 0–9, arrows | Set countdown minutes |
| C | Minute chime on / off |
| `-` `=` | Volume |
| `[` `]` | Brightness |
| R | Rotate screen |

## Build and flash

With [PlatformIO](https://platformio.org/) installed and the Cardputer
connected over USB:

```sh
pio run -t upload
```

On Linux, you may need to add yourself to the `dialout` (or `uucp`) group to
access the serial port.

## License

[MIT](LICENSE) © 2026 Martynas Jocius
