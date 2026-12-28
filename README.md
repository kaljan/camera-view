# camera-view

Live picture of an IMX219 camera (Raspberry Pi Camera Module 2) on the HDMI
display of a BeagleY-AI (TI AM67A). The program draws directly on the display
through DRM/KMS, without a desktop.

- 1640x1232 at 30 frames per second, the whole area of the sensor
- Conversion of the raw frames on the CPU or by the hardware ISP
- With the ISP no frame is copied: the camera, the ISP and the display work in
  the same memory (DMA-BUF)
- The picture fills the screen without distortion and is never enlarged; what
  does not fit is cut off
- Automatic exposure, gain and white balance
- Statistics on the picture, drawn on a layer of the display controller
- Rotation by 180 degrees in the sensor, at no cost

| Conversion | Time per frame | Picture |
|---|---|---|
| `cpu` | 9.3 ms | converted to 820x616, shown in this size |
| `isp` | 5.2 ms | converted at full size, scaled by the display controller |

## Usage

```sh
camera-view -c isp --rotate
```

| Option | Meaning |
|---|---|
| `-c, --conversion cpu\|isp` | who converts the frames (default: `cpu`) |
| `-f, --fit` | the whole frame with black bars, only with `-c isp` |
| `-b, --brightness N` | brightness of the picture, 5-95 (default: 45) |
| `-e, --exposure US` | fixed exposure in microseconds |
| `-g, --gain FACTOR` | fixed analogue gain, 1.0-10.67 |
| `-r, --rotate` | turn the picture by 180 degrees |
| `-s, --save-raw FILE` | save a raw frame of the camera, see below |
| `-x, --convert INPUT OUTPUT` | convert a raw frame in the ISP, see below |
| `-t, --stats` | statistics on the picture, see below |
| `-n, --passes N` | passes of `--convert` through the ISP (default: 10) |
| `-v, --verbose` | frame rate and exposure every 5 seconds |

Exposure and gain are automatic unless one of them is given. Ctrl+C stops the
program and brings the console back.

### Statistics

`--stats` shows a panel in the corner, new every second: the time, the frame
rate, the frames dropped since the start, the time of the ISP and of the whole
conversion for a frame, exposure and gain, the load of all processor cores, the
hottest temperature sensor and the speed of the fan.

### Single frames

`--save-raw` waits until the automatic exposure has settled, writes one raw
frame (1640x1232, 10 bits in 16-bit words) and prints how it was taken.
`--convert` sends such a file through the ISP and writes an NV12 picture. Both
work without a display, `--convert` also without a camera:

```sh
camera-view --save-raw frame.raw
camera-view --convert frame.raw picture.nv12 -e 30000 -g 4.57
```

Give `--convert` the options that `--save-raw` printed. `-r` is necessary for a
frame of a turned camera, otherwise red and blue are exchanged. By `-e` and `-g`
the ISP chooses among its settings; those of TI for the IMX219 are the same for
all values, so they change nothing yet. The same frame always gives the same
bytes, so `--convert` is also a test of the ISP and its firmware.

## Requirements on the board

- A device tree with the IMX219 on a CSI connector
- For the live picture an HDMI display; no other program may be using it
- The TI vision_apps library, `libtivision_apps` 11.00.00.06, also for the
  conversion on the CPU
- Only for `isp`: the vision_apps firmware of the same version, running on the
  main R5F and on both C7x cores, with its reserved memory in the device tree,
  and the IMX219 settings of TI in `/usr/share/ti-vision-apps/dcc/imx219/`

Tested with Linux 6.12.57-ti only.

## Build

The program is built with a Yocto SDK that has `libdrm`. The headers and the
library of TI come from the packages `ti-vision-apps`, `ti-vision-apps-dev` and
`libti-rpmsg-char0` of the same Yocto build:

```sh
./fetch-deps.sh <build directory>/tmp/deploy/ipk
export YOCTO_SDK_DIR=<directory with the SDK in beagley-ai/>
cmake --preset beagley-ai-release
cmake --build --preset beagley-ai-release
```

The result is `build/beagley-ai-release/camera-view`.

## License

GNU General Public License, version 2 only, see [LICENSE](LICENSE), with an
exception that allows linking with the vision_apps library of TI, see
[LICENSE.exception](LICENSE.exception). That library has its own license, which
allows its use only with devices of Texas Instruments.

The font in `src/font.c` is [Spleen](https://github.com/fcambus/spleen) 12x24 by
Frederic Cambus, BSD-2-Clause; its license is in that file.
