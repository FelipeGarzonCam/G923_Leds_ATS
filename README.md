# G923 LEDs for American Truck Simulator

English · **[Español](README.es.md)**

A telemetry plugin for **American Truck Simulator** that turns the 10 rev LEDs of the **Logitech G923** wheel into warning lights.

The bar stays dark while you drive. It only lights up when something is worth your attention.

## What it does

| Situation | LEDs |
|---|---|
| Hazard lights on (**F** key) | The whole bar blinks in time with the dashboard lights |
| Throttle with the parking brake on | The whole bar blinks |
| The game's low-fuel warning | Double flash for 3 s (not repeated for 45 s) |
| Cruise control engaged | Two short flashes |
| Ignition, engine start and engine stop | Animations: the bar fills, fills and empties, or drains |
| Configurable wheel button | Turns all LEDs off or back on |

Each warning can be turned off in `g923_leds.ini`.

## Compatibility

| | Status |
|---|---|
| Logitech **G923 Xbox / PC** (USB `046d:c26e`) | Tested |
| Logitech G923 PlayStation / PC (`046d:c266`, `046d:c267`) | Not tested |
| American Truck Simulator 64-bit | Tested |
| Euro Truck Simulator 2 64-bit | Should work (same SDK), not tested |

Logitech G HUB can stay open. No other software is needed.

## Installation

1. Download `g923_leds.dll` and `g923_leds.ini` from the *Releases* section.
2. Copy both files into the game's `plugins` folder. Create it if it doesn't exist:
   ```
   ...\steamapps\common\American Truck Simulator\bin\win_x64\plugins\
   ```
3. Start the game. It warns that a telemetry plugin is installed: accept.

If you have another Logitech LED plugin installed (for example one for the G27/G29), remove it from that folder so the two don't fight over the wheel.

## Configuration

Everything is in `g923_leds.ini`. Changes apply when you restart the game. The comments in the file are in Spanish; the table below explains every key.

### Choosing the button that toggles the LEDs

1. Leave `boton_leds=-1` (discovery mode) and start the game.
2. Press the wheel button you want to use.
3. Open `plugins\g923_leds.log` and look for the line `Boton pulsado: N`.
4. Set `boton_leds=N` and restart the game.

### Options

| Key | What it does |
|---|---|
| `boton_leds` | Wheel button that toggles all LEDs (`-1` = discovery mode) |
| `aviso_freno_mano` | Warning when you accelerate with the parking brake on (1/0) |
| `aviso_combustible` | Low-fuel warning (1/0) |
| `aviso_combustible_duracion_s`, `aviso_combustible_pausa_s` | How long the fuel warning lasts, and the minimum time before it repeats |
| `direccionales` | 0 = nothing, 1 = hazard lights, 2 = hazard lights and turn signals (1 LED) |
| `aviso_crucero` | Flash when cruise control is engaged (1/0) |
| `animaciones` | Ignition, start and stop animations (1/0) |
| `anim_frame_ms` | Duration of each animation frame |
| `anim_contacto`, `anim_arranque`, `anim_apagado` | Animation frames for ignition, start and stop: fill level of each frame (0-5, each step lights one more pair of LEDs) |
| `intervalo_min_ms` | Minimum time between messages to the wheel |
| `reenvio_ms` | Resend the state even when nothing changes (0 = never, recommended) |
| `log`, `log_nivel`, `log_max_kb` | Log on/off, level (`error`, `info`, `debug`) and maximum size |

## Force feedback

On the G923, LED messages travel over the same channel as force feedback. That's why the plugin only writes when a LED actually changes, and never more than once every 150 ms. When there's no warning, it sends nothing at all. When you close the game, the log records how many messages were sent during the session.

If you notice force feedback dropouts, check whether they line up with a warning. Also try without the plugin to rule out another cause.

## Troubleshooting

The plugin writes a log to `plugins\g923_leds.log`. Set `log_nivel=debug` for more detail.

- **`No se encontro un volante Logitech con LEDs HID++`** ("no Logitech wheel with HID++ LEDs found"): the wheel isn't connected, or it's a model that doesn't use this LED protocol.
- **The LEDs don't light up:** open G HUB and check that the wheel shows up, then restart the game.

## Building from source

You need [MinGW-w64](https://www.mingw-w64.org/) (`gcc` on the PATH, for example from Strawberry Perl or MSYS2).

```
build.bat
```

This produces `build\g923_leds.dll` and `build\test_host.exe`.

### Testing without the game

`test_host.exe` loads the plugin the same way the game does and simulates a drive: ignition, engine start, hazard lights, parking brake, fuel warning, cruise control and engine stop. This lets you watch the sequence on the wheel without starting ATS:

```
build\test_host.exe "C:\full\path\build\g923_leds.dll" [extra_seconds]
```

`extra_seconds` keeps the plugin loaded at the end so you can test the button.

## How it works (technical notes)

The G923 Xbox/PC doesn't accept the classic G27/G29 LED command (`F8 12 mask`). Its LED bar is driven through **HID++ 2.0**, feature **`0x807A`** (*rev strip*):

- HID interface: usage page `0xFF43`, usage `0x0604` (report `0x12`, 64 bytes), device index `0xFF`.
- The plugin asks the root feature for the index of `0x807A` (18 on this wheel).
- `fn2` reads the bar state: `0` means off. `fn3` with parameter `2` turns it on.
- `fn6` with parameters `[0,1, 0,N, 0,level]` (16-bit big endian: minimum, maximum, value) fills the bar to `level`: each step lights one more pair of LEDs, from the outer ends toward the centre. A value below the minimum (`0`) turns the whole bar off.
- The 10 LEDs work as 5 mirrored pairs, and the bar can only be filled, so individual LEDs can't be lit on their own.

The game interface uses the SCS telemetry SDK (version 1.x). The declarations it needs are written inside `src/g923_leds.c`, so you don't need to download the SDK to build.

The documentation of the [logitech-trueforce-linux-driver](https://github.com/mescon/logitech-trueforce-linux-driver) project on feature `0x807A` was the starting point for the protocol.

## License

[MIT](LICENSE) © 2026 FelipeGarzonCam. You can use, modify and redistribute the code as long as you keep the copyright and license notice.
