# camera-view

Live picture of an IMX219 camera (Raspberry Pi Camera Module 2) on the HDMI
display of a BeagleY-AI (TI AM67A). The program draws directly on the display
through DRM/KMS, without a desktop.

- 1640x1232 at 30 frames per second, the whole area of the sensor
- Conversion of the raw frames on the CPU or by the hardware ISP
- With the ISP no frame is copied: the camera, the ISP and the display work in
  the same memory (DMA-BUF)
- Automatic exposure, gain and white balance
- Rotation by 180 degrees in the sensor, at no cost

| Conversion | Time per frame | Picture |
|---|---|---|
| `cpu` | 9.3 ms | converted at half the size |
| `isp` | 5.2 ms | converted at full size, scaled by the display controller |

## Usage

```sh
camera-view -c isp --rotate
```

| Option | Meaning |
|---|---|
| `-c, --conversion cpu\|isp` | who converts the frames (default: `cpu`) |
| `-b, --brightness N` | brightness of the picture, 5-95 (default: 45) |
| `-e, --exposure LINES` | fixed exposure in lines of the sensor |
| `-g, --gain N` | fixed analogue gain, 0-232 |
| `-r, --rotate` | turn the picture by 180 degrees |
| `-v, --verbose` | frame rate and exposure every 5 seconds |

Exposure and gain are automatic unless one of them is given. Ctrl+C stops the
program and brings the console back.

## Requirements on the board

- A device tree with the IMX219 on a CSI connector
- An HDMI display; no other program may be using it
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
