# JC4832W535 USB terminal

Serial terminal. Writes to the host serial device are drawn on a 320×480 panel, landscape. `openwrt/panel-status` paints an OpenWrt status screen.

The other board is the [LCDWiki 3.5 inch ESP32-32E](https://www.lcdwiki.com/3.5inch_ESP32-32E_Display) (E32R35T).

| | JC4832W535 | E32R35T |
| --- | --- | --- |
| Host device | `/dev/ttyACM0` | `/dev/ttyUSB0` |
| Build | `build/`, target `esp32s3` | `build-e32r35t/`, target `esp32` |
| Demo | redirect to the tty | `panel-status-demo -d` |
| OpenWrt tty | matched by USB name | `PANEL_DEV=/dev/ttyUSB0` |

E32R35T, from the repository root after the tools below are installed. If flash does not connect, hold BOOT, tap RESET, release BOOT, and run the flash command again. A normal close of `/dev/ttyUSB0` resets the chip.

```bash
idf.py -B build-e32r35t -DSDKCONFIG=build-e32r35t/sdkconfig set-target esp32
idf.py -B build-e32r35t -DSDKCONFIG=build-e32r35t/sdkconfig build
idf.py -B build-e32r35t -DSDKCONFIG=build-e32r35t/sdkconfig -p /dev/ttyUSB0 flash
sh openwrt/panel-status-demo -d /dev/ttyUSB0
podman run --rm -v "$PWD":/work esp32-terminal esp32
podman run --rm --device /dev/ttyUSB0 --group-add keep-groups \
  -v "$PWD":/work esp32-terminal \
  idf.py -B build-e32r35t -DSDKCONFIG=build-e32r35t/sdkconfig -p /dev/ttyUSB0 flash
```

Open `/dev/ttyUSB0` once, clear HUPCL, wait two seconds, then write. One writer at a time. `t4` is the alarm size. `t1` is the normal terminal. The four faces are listed below.

```bash
(
  stty 115200 raw -echo -hupcl
  sleep 2
  printf 'hello\n'
  printf '\033Pt4\033\\'
  printf '\033[1;91mALARM\033[0m\n'
  printf '\033[0m'
  printf '\033Pt1\033\\'
) <>/dev/ttyUSB0 >&0
```

```bash
(
  stty 115200 raw -echo -hupcl
  sleep 2
  sudo dmesg -w
) <>/dev/ttyUSB0 >&0
```

A login that is not in `dialout` lets `sudo` open the port:

```bash
sudo sh -c 'exec <>/dev/ttyUSB0 >&0
stty 115200 raw -echo -hupcl
sleep 2
printf "hello\n"
printf "\033Pt4\033\\\\"
printf "\033[1;91mALARM\033[0m\n"
printf "\033[0m"
printf "\033Pt1\033\\\\"'
```

Stop `dmesg -w` before another write. A login shell holds the port; do not run it together with another writer. Stopping the service resets the chip.

```bash
sudo systemctl enable --now serial-getty@ttyUSB0.service
```

Further examples assume the JC4832W535 and `/dev/ttyACM0`.

## 1. Requirements

Debian or Ubuntu. Python 3.10 or newer. CMake 3.22 or newer.

1. Install the ESP-IDF host packages:

```bash
sudo apt-get install git wget flex bison gperf python3 python3-pip python3-venv cmake ninja-build ccache libffi-dev libssl-dev dfu-util libusb-1.0-0
```

2. Install ESP-IDF 6.1.1 (`main/idf_component.yml` also accepts 5.5):

```bash
mkdir -p ~/esp
git clone -b v6.1.1 --recursive https://github.com/espressif/esp-idf.git ~/esp/esp-idf
cd ~/esp/esp-idf
./install.sh esp32,esp32s3
```

3. In each new shell, from the repository root:

```bash
. ~/esp/esp-idf/export.sh
```

4. Add the login to `dialout`, then log in again. This covers `/dev/ttyACM*` and `/dev/ttyUSB*`.

```bash
sudo usermod -aG dialout "$USER"
```

## 2. Build and flash

Working directory: the repository root.

```bash
idf.py set-target esp32s3
idf.py build
```

Hold BOOT, tap RESET, release BOOT, then:

```bash
idf.py -p /dev/ttyACM0 flash
```

## 3. Build with Podman

`Dockerfile` uses `espressif/idf:v6.1.1`. Run the image as its default user. The E32R35T run lines are at the top of this file.

1. Install Podman and build the image:

```bash
sudo apt-get install podman
podman build -t esp32-terminal .
```

2. Build and flash:

```bash
podman run --rm -v "$PWD":/work esp32-terminal
podman run --rm --device /dev/ttyACM0 --group-add keep-groups \
  -v "$PWD":/work esp32-terminal idf.py -p /dev/ttyACM0 flash
```

Delete `build/` before a clean configure.

## 4. Write to the panel

One writer at a time. Do not run getty and `panel-status` on the same device.

```bash
sudo dmesg -w > /dev/ttyACM0
sudo dmesg -w | sudo tee /dev/ttyACM0 >/dev/null
sudo systemctl enable --now serial-getty@ttyACM0.service
```

The first command is for a member of `dialout`. The second is for any other login. Stop `dmesg -w` before another write.

### Face

| Command | Face | Window |
| --- | --- | --- |
| `t1` | X11 6×13 | 80×24 |
| `t2` | Spleen 12×24 | 40×13 |
| `t3` | Spleen 16×32 | 30×9 |
| `t4` | Spleen 32×64 | 15×4 |

```bash
printf '\033Pt3\033\\' > /dev/ttyACM0
printf '\033[1;91mALARM\033[0m\n' > /dev/ttyACM0
printf '\033[0m' > /dev/ttyACM0
```

`t4` is the alarm size. `t1` is the normal terminal. Tap the glass for the keyboard. `1x` cycles the faces. Hold BOOT during reset for the touch crosshair, then tap the top 40 pixels to cycle the axis correction.

### OpenWrt status

`openwrt/panel-status` selects `t3` and repaints every 10 seconds. Example frame:

```
╭─gateway 24.10.0───── 3d 4h─╮
│CPU ██────────────────── 12%│
│MEM ████─────── 96/256M  38%│
│DSK ████──────── 12/32G  41%│
│ 1m 0.08  5m 0.12  15m 0.09 │
├────────────────────────────┤
│wan  203.0.113.10       dhcp│
│lan  192.0.2.1        static│
╰rx 1.2M tx 80k   con 128/16k╯
```

1. Install on the router (`openwrt` is that unit's SSH name):

```sh
scp openwrt/panel-status openwrt/panel-frame.sh root@openwrt:/usr/sbin/
scp openwrt/panel-status.init root@openwrt:/etc/init.d/panel-status
ssh root@openwrt 'chmod 755 /usr/sbin/panel-status /etc/init.d/panel-status
/etc/init.d/panel-status enable
/etc/init.d/panel-status start'
```

2. One frame on the router: `panel-status -n`.
3. Send the example:

```sh
sh openwrt/panel-status-demo > /dev/ttyACM0
```

## 5. Hardware

JC4832W535 (silkscreen JC3248W535). ESP32-S3, 16 MB flash, 8 MB PSRAM, AXS15231B on quad SPI, capacitive touch, native USB CDC. Console log is UART0 on header P1, GPIO 43 (TX) and GPIO 44 (RX).

| Signal | GPIO |
| --- | --- |
| CS | 45 |
| CLK | 47 |
| D0, D1, D2, D3 | 21, 48, 40, 39 |
| Backlight | 1, active high |
| Touch SDA, SCL, INT | 4, 8, 3 |

E32R35T. ESP32-D0WD-V3, 4 MB flash, no PSRAM, ST7796 on 4-line SPI, XPT2046 resistive touch, CH340 on UART0. Reset is EN. The driver sends a software reset. Landscape X is the touch Y sample, mirrored. Starting ends are `TOUCH_X_MIN` and the three matching names in `board_pins.h`.

| Signal | GPIO |
| --- | --- |
| CS, D/C, SCLK, MOSI, MISO | 15, 2, 14, 13, 12 |
| Backlight | 27, active high |
| Touch CS, IRQ | 33, 36 |
| UART0 TX, RX (CH340) | 1, 3 |

## 6. Licence

- `main/` and `tools/`: [edwinm/esp32-terminal](https://github.com/edwinm/esp32-terminal), Copyright (c) 2026 Edwin Martin, MIT. See `LICENSE`.
- X11 misc-fixed 6×13 and 5×8 (`main/term/font6x13.c`, `main/term/font5x8.c`): public domain.
- Spleen 2.3.0, Copyright (c) 2018-2026 Frederic Cambus, BSD 2-Clause. `tools/fonts/spleen/`, generated into `main/term/font_spleen.c`.
- `components/axs15231b/`: Espressif, Apache License 2.0.
- `components/st7796/`: project code.
- ESP-IDF and esp_tinyusb: Apache License 2.0.
