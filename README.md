# JC4832W535 USB terminal

A serial terminal for the Guition JC4832W535 (ESPHome's name for the same
board is JC4832W535; the silkscreen says JC3248W535). The terminal engine is
the VT100/xterm emulator from
[edwinm/esp32-terminal](https://github.com/edwinm/esp32-terminal), retargeted
at this board's AXS15231B panel.

The ESP32-S3 USB-C socket enumerates as a CDC-ACM device. Bytes written to
that device are drawn on the 320×480 panel, in landscape, 80×24 cells.
The intended host is an OpenWrt unit: `openwrt/panel-status` is the boot
script that paints that unit's status on the glass.

## See kernel messages

Plug the USB-C cable into the Linux host. The device appears as
`/dev/ttyACM0` (the number changes if another ACM device is already
present).

```bash
sudo dmesg -w | sudo tee /dev/ttyACM0 >/dev/null
```

The shell must not open `/dev/ttyACM0` itself. `sudo dmesg -w > /dev/ttyACM0`
opens the device as the user, before `sudo` runs, and the write fails when
that user cannot open the tty. `tee` opens it as root. Stop `dmesg -w`
before writing anything else: both writers share the same device.

`dmesg -w` follows the kernel ring buffer and writes each new line to the
panel. A login shell on the same device is:

```bash
sudo systemctl enable --now serial-getty@ttyACM0.service
```

Tap the screen for the on-screen keyboard. The keyboard uses the AXS15231B
touch controller. The `1x` key cycles the four faces. Hold BOOT while
resetting to enter the touch crosshair test; tapping the top 40 pixels
cycles the axis correction.

## Glyph size

`t1` is the X11 6×13 bitmap. `t2`, `t3` and `t4` are Spleen, drawn at the
size the font was designed for. They are not a magnified 6×13, so the gap
between letters is the one in the font. The model stays 80 columns. The
window follows the cursor, so a short line stays at the left and a long
line shows its end.

| Command | Face | Window |
| --- | --- | --- |
| `t1` | X11 6×13 | 80×24 |
| `t2` | Spleen 12×24 | 40×13 |
| `t3` | Spleen 16×32 | 30×9 |
| `t4` | Spleen 32×64 | 15×4 |

The command is a device-control string. A shell, a getty, and `dmesg` do
not emit that string, so it is not drawn as text. Bold (`\033[1m`) on
Spleen thickens the stroke by one pixel inside the cell. The status strip
shows the active size, for example `32x64`.

```bash
printf '\033Pt4\033\\' | sudo tee /dev/ttyACM0 >/dev/null
printf '\033Pt1\033\\' | sudo tee /dev/ttyACM0 >/dev/null
```

`t4` is the alarm size. `t1` returns to the normal terminal.

Colour is an SGR sequence on the text that follows. The pen stays set
until `\033[0m`. Send the face command first, then the coloured line, so
the message is drawn large and the following log is not left red or green.

| Sequence | Result |
| --- | --- |
| `\033[1;91m` | bold bright red |
| `\033[1;92m` | bold bright green |
| `\033[31m` / `\033[32m` | darker red / green |
| `\033[41m` / `\033[42m` | red / green background |
| `\033[0m` | default pen |

```bash
printf '\033Pt4\033\\' | sudo tee /dev/ttyACM0 >/dev/null
printf '\033[1;91mALARM\033[0m\n' | sudo tee /dev/ttyACM0 >/dev/null
printf '\033[1;92mOK\033[0m\n' | sudo tee /dev/ttyACM0 >/dev/null
printf '\033Pt1\033\\' | sudo tee /dev/ttyACM0 >/dev/null
```

## OpenWrt status

`openwrt/panel-status` is a `/bin/sh` loop for the router. At boot the
procd service `openwrt/panel-status.init` starts it. The script waits
until a CDC-ACM tty appears whose USB product, manufacturer, or interface
string is this firmware (`ESP32-S3 Serial Terminal`, `JC4832W535`, or
`ESP32-S3 Terminal CDC`). It then selects the Spleen 16×32 face and
repaints every 10 seconds. That face is 30 columns by 9 rows on the
480×312 grid. 32×64 is 15 columns, and `wan 203.0.113.10` is 16
characters, so the address would lose its label. The nine rows are a
framed screen, in the manner of htop and btop. The rules and the meter
bars are box-drawing characters from the Spleen font (`─`, `━`, `│`,
`╭`, `╰`).

- top rule: hostname in bold white, release in cyan, uptime in bright cyan
- CPU, memory, and the root filesystem. The label is white. The bar and
  the percent use the Glances scale, drawn bright: green below 50, blue
  from 50, magenta from 70, red from 90. Memory and disk sizes are cyan.
  Load is `1m`, `5m`, and `15m`, each coloured on that scale at 0.7, 1,
  and 5 times the CPU count
- a horizontal split, then up to two interfaces. The name is green or
  red, the address is white, and the protocol is dim. A spare row shows
  the temperature or the process count
- bottom rule: receive rate in cyan, transmit rate in yellow, and
  `con`, which is the kernel conntrack table (tracked connections
  against its limit, for example `128/16k`)

The process keeps the tty open, so DTR stays asserted. Do not put getty
on that device as well. From this tree, copy the two files to the router
(`openwrt` below is that unit's SSH name):

```sh
scp openwrt/panel-status root@openwrt:/usr/sbin/panel-status
scp openwrt/panel-status.init root@openwrt:/etc/init.d/panel-status
ssh root@openwrt 'chmod 755 /usr/sbin/panel-status /etc/init.d/panel-status
/etc/init.d/panel-status enable
/etc/init.d/panel-status start'
```

`START=99` runs after the network service. `panel-status -n` prints one
frame on stdout. `PANEL_DEV=/dev/ttyACM0` skips the USB string match when
the tty number is already known.

`openwrt/panel-status-demo` prints that 30×9 frame with example values
and needs only `/bin/sh`. Send it to the panel from any Linux host:

```sh
sh openwrt/panel-status-demo | sudo tee /dev/ttyACM0 >/dev/null
```

IDF logs do not go to this USB device. They go out UART0, GPIO 43 (TX) and
GPIO 44 (RX), on header P1.

## Build

ESP-IDF 6.1 is the build this tree is flashed from. ESP-IDF 5.5 still
satisfies `main/idf_component.yml`. From this directory, after `export.sh`:

```bash
idf.py set-target esp32s3
idf.py build
```

The first flash, and every flash after the terminal is running, needs
download mode. Hold BOOT, tap RESET, release BOOT, then:

```bash
idf.py -p /dev/ttyACM0 flash
```

While the terminal firmware is running, that same `/dev/ttyACM0` is the
terminal, not the flasher. Download mode is what hands the USB PHY back to
the ROM.

`platformio.ini` targets `espressif32` 6.13, which is ESP-IDF 5.5. The
panel was flashed with `idf.py` and ESP-IDF 6.1, not with PlatformIO.

## Display

The panel is an AXS15231B on quad SPI.

| Signal | GPIO |
| --- | --- |
| CS | 45 |
| CLK | 47 |
| D0, D1, D2, D3 | 21, 48, 40, 39 |
| Backlight | 1, active high |
| Touch SDA, SCL, INT | 4, 8, 3 |

The QSPI write path does not take a row address. `lcd.cpp` keeps a
320×480 framebuffer in PSRAM. A batch copies landscape rectangles into that
buffer, rotated 90 degrees clockwise, and the flush sends the whole frame.
The panel driver sends one column-window command, then RAMWR for the first
band and RAMWRC for the rest. Each band is 32 native rows, under the
32768-byte SPI DMA limit. A cursor blink therefore transfers the whole
frame. That is what this glass requires.

## Licence

The terminal sources under `main/` keep Edwin Martin's MIT licence. See
`LICENSE`. The AXS15231B panel and touch driver under `components/axs15231b/`
is Espressif code, Apache License 2.0.
